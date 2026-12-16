#include "Mixer/AudioMixer.h"

#include <algorithm>
#include <cstring>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace wavebridge {

namespace {
constexpr size_t kSourceRingSamples = 65536; // ~680 ms stereo at 48 kHz
} // namespace

MixSource::MixSource(uint32_t sourceId, uint32_t engineSampleRate, uint32_t initialInputRate)
    : sourceId_(sourceId)
    , incomingSampleRate_(std::max<uint32_t>(initialInputRate, 1))
    , ringBuffer_(kSourceRingSamples)
    , resampler_(std::max<uint32_t>(initialInputRate, 1), std::max<uint32_t>(engineSampleRate, 1)) {
    pullInputScratch_.reserve(4096);
    resampledQueue_.reserve(4096);
}

void MixSource::setControls(float volume, bool muted) noexcept {
    targetVolume_.store(std::clamp(volume, 0.0f, 2.0f), std::memory_order_relaxed);
    targetMuted_.store(muted, std::memory_order_relaxed);
}

void MixSource::setEngineSampleRate(uint32_t engineSampleRate) noexcept {
    resampler_.configure(incomingSampleRate_.load(std::memory_order_relaxed),
                         std::max<uint32_t>(engineSampleRate, 1));
}

void MixSource::setPrebufferMs(uint32_t ms) noexcept {
    prebufferMs_ = std::min<uint32_t>(ms, 100);
    primed_ = (prebufferMs_ == 0);
    emptyTicks_ = 0;
}

void MixSource::pushAudio(const float* samples, uint32_t frames, uint32_t inputRate, uint16_t channels) {
    if (!samples || frames == 0 || channels == 0) {
        return;
    }
    if (inputRate > 0) {
        incomingSampleRate_.store(inputRate, std::memory_order_relaxed);
    }
    mapChannelsToStereo(samples, frames, channels, producerStereoScratch_);
    ringBuffer_.write(producerStereoScratch_.data(), static_cast<size_t>(frames) * 2);
}

MeterLevels MixSource::pullAndMix(float* mixAccum, size_t outFrames, uint32_t engineSampleRate) {
    const uint32_t inRate = incomingSampleRate_.load(std::memory_order_relaxed);
    if (inRate != resampler_.inputRate() || engineSampleRate != resampler_.outputRate()) {
        resampler_.configure(inRate, engineSampleRate);
        resampledQueue_.clear();
        resampledReadOffset_ = 0;
    }

    // Compact consumed prefix in resampledQueue_ to keep vector size bounded without reallocations.
    if (resampledReadOffset_ > 0) {
        const size_t remaining = resampledQueue_.size() - resampledReadOffset_;
        if (remaining > 0) {
            std::memmove(resampledQueue_.data(),
                         resampledQueue_.data() + resampledReadOffset_,
                         remaining * sizeof(float));
        }
        resampledQueue_.resize(remaining);
        resampledReadOffset_ = 0;
    }

    // Jitter pre-buffer: accumulate target margin before starting playback so minor OS timer
    // jitter never causes periodic silence dropouts.
    const size_t availSamplesNow = ringBuffer_.availableRead();
    if (!primed_) {
        const size_t primeSamples = (static_cast<size_t>(inRate) * prebufferMs_ / 1000) * 2;
        if (availSamplesNow < primeSamples) {
            return meter_.update(sourceId_, nullptr, 0, false);
        }
        primed_ = true;
        emptyTicks_ = 0;
    }

    // Drift & latency bounding: discard stale buildup (>120 ms) and gently nudge rate outside deadband.
    const double targetMs = std::max(static_cast<double>(prebufferMs_), 10.0);
    const size_t maxAllowedSamples = (static_cast<size_t>(inRate) * 120 / 1000) * 2;
    const size_t targetSamples = (static_cast<size_t>(inRate) * static_cast<size_t>(targetMs) / 1000) * 2;
    if (availSamplesNow > maxAllowedSamples) {
        ringBuffer_.discard(availSamplesNow - targetSamples);
    }

    const size_t currentAvail = ringBuffer_.availableRead();
    const double availMs = (static_cast<double>(currentAvail) / 2.0) * 1000.0 / static_cast<double>(inRate);
    const double errMs = availMs - targetMs;
    if (prebufferMs_ > 0 && std::abs(errMs) > 8.0) {
        const double comp = 1.0 + std::clamp(errMs * 0.0001, -0.002, 0.002);
        resampler_.setDriftCompensation(comp);
    } else {
        resampler_.setDriftCompensation(1.0);
    }

    // Pull & resample enough stereo frames to cover `outFrames`.
    while ((resampledQueue_.size() / 2) < outFrames && ringBuffer_.availableRead() >= 2) {
        const size_t neededOut = outFrames - (resampledQueue_.size() / 2);
        const size_t inFramesWanted = std::max<size_t>(resampler_.estimateInputFramesNeeded(neededOut), 64);
        const size_t samplesWanted = std::min<size_t>(inFramesWanted * 2, ringBuffer_.availableRead() & ~size_t(1));
        if (samplesWanted < 2) {
            break;
        }
        pullInputScratch_.resize(samplesWanted);
        const size_t readSamples = ringBuffer_.read(pullInputScratch_.data(), samplesWanted);
        if (readSamples < 2) {
            break;
        }
        resampler_.process(pullInputScratch_.data(), readSamples / 2, resampledQueue_);
    }

    const size_t readyFrames = std::min(outFrames, resampledQueue_.size() / 2);
    const float targetGain = targetMuted_.load(std::memory_order_relaxed)
                                 ? 0.0f
                                 : targetVolume_.load(std::memory_order_relaxed);
    const float gainStep = (outFrames > 0) ? ((targetGain - currentGain_) / static_cast<float>(outFrames)) : 0.0f;

    // Apply gain ramp in-place on pullInputScratch_ so we can meter post-fader level cleanly.
    pullInputScratch_.resize(outFrames * 2);
    float gain = currentGain_;
    for (size_t i = 0; i < readyFrames; ++i) {
        gain += gainStep;
        const float l = resampledQueue_[i * 2] * gain;
        const float r = resampledQueue_[i * 2 + 1] * gain;
        pullInputScratch_[i * 2] = l;
        pullInputScratch_[i * 2 + 1] = r;
        mixAccum[i * 2] += l;
        mixAccum[i * 2 + 1] += r;
        lastSampleL_ = l;
        lastSampleR_ = r;
    }

    // Smooth micro-fade on partial underrun instead of snapping to zero.
    const size_t missing = outFrames - readyFrames;
    if (missing > 0) {
        const size_t fadeLen = std::min<size_t>(missing, 32);
        for (size_t k = 0; k < fadeLen; ++k) {
            const float fade = 1.0f - static_cast<float>(k + 1) / static_cast<float>(fadeLen);
            const float l = lastSampleL_ * fade;
            const float r = lastSampleR_ * fade;
            const size_t idx = readyFrames + k;
            pullInputScratch_[idx * 2] = l;
            pullInputScratch_[idx * 2 + 1] = r;
            mixAccum[idx * 2] += l;
            mixAccum[idx * 2 + 1] += r;
        }
        for (size_t i = readyFrames + fadeLen; i < outFrames; ++i) {
            pullInputScratch_[i * 2] = 0.0f;
            pullInputScratch_[i * 2 + 1] = 0.0f;
        }
        lastSampleL_ = 0.0f;
        lastSampleR_ = 0.0f;
        if (readyFrames == 0 && prebufferMs_ > 0) {
            if (++emptyTicks_ > 10) {
                primed_ = false;
            }
        }
    } else {
        emptyTicks_ = 0;
    }

    currentGain_ = targetGain;
    resampledReadOffset_ = readyFrames * 2;

    return meter_.update(sourceId_, pullInputScratch_.data(), outFrames, false);
}

void MixSource::reset() {
    ringBuffer_.clear();
    resampler_.reset();
    meter_.reset();
    resampledQueue_.clear();
    resampledReadOffset_ = 0;
    primed_ = (prebufferMs_ == 0);
    emptyTicks_ = 0;
    lastSampleL_ = 0.0f;
    lastSampleR_ = 0.0f;
    currentGain_ = targetMuted_.load(std::memory_order_relaxed)
                       ? 0.0f
                       : targetVolume_.load(std::memory_order_relaxed);
}

AudioMixer::~AudioMixer() {
    stop();
}

std::shared_ptr<MixSource> AudioMixer::addOrGetSource(uint32_t sourceId, uint32_t initialInputRate) {
    std::lock_guard<std::mutex> lock(sourcesMutex_);
    for (auto& src : sources_) {
        if (src->sourceId() == sourceId) {
            return src;
        }
    }
    auto created = std::make_shared<MixSource>(sourceId, sampleRate_.load(), initialInputRate);
    if (running_.load()) {
        created->setPrebufferMs(20);
    }
    sources_.push_back(created);
    return created;
}

void AudioMixer::removeSource(uint32_t sourceId) {
    std::lock_guard<std::mutex> lock(sourcesMutex_);
    sources_.erase(std::remove_if(sources_.begin(), sources_.end(),
                                  [sourceId](const auto& s) { return s->sourceId() == sourceId; }),
                   sources_.end());
}

void AudioMixer::clearSources() {
    std::lock_guard<std::mutex> lock(sourcesMutex_);
    sources_.clear();
}

void AudioMixer::setSourceControls(uint32_t sourceId, float volume, bool muted) {
    std::lock_guard<std::mutex> lock(sourcesMutex_);
    for (auto& src : sources_) {
        if (src->sourceId() == sourceId) {
            src->setControls(volume, muted);
            break;
        }
    }
}

void AudioMixer::setMasterControls(float volume, bool muted) noexcept {
    masterVolume_.store(std::clamp(volume, 0.0f, 2.0f), std::memory_order_relaxed);
    masterMuted_.store(muted, std::memory_order_relaxed);
}

bool AudioMixer::start(uint32_t sampleRate, OutputCallback onOutput, MeterCallback onMeters) {
    if (running_.load()) {
        return true;
    }
    sampleRate_.store(isSupportedSampleRate(sampleRate) ? sampleRate : 48000);
    onOutput_ = std::move(onOutput);
    onMeters_ = std::move(onMeters);
    currentMasterGain_ = masterMuted_.load() ? 0.0f : masterVolume_.load();
    masterMeter_.reset();

    {
        std::lock_guard<std::mutex> lock(sourcesMutex_);
        for (auto& src : sources_) {
            src->setEngineSampleRate(sampleRate_.load());
            src->setPrebufferMs(20);
            src->reset();
        }
    }

    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!stopEvent_) {
        return false;
    }

    running_.store(true);
    thread_ = std::thread(&AudioMixer::mixThreadMain, this);
    return true;
}

void AudioMixer::stop() {
    if (!running_.exchange(false)) {
        if (thread_.joinable()) {
            thread_.join();
        }
        return;
    }
    if (stopEvent_) {
        SetEvent(stopEvent_.get());
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    stopEvent_.reset();
}

void AudioMixer::processSingleBlock(size_t frames,
                                    std::vector<float>& outStereo,
                                    std::vector<MeterLevels>* outMeters) {
    const uint32_t rate = sampleRate_.load();
    outStereo.assign(frames * 2, 0.0f);

    std::vector<std::shared_ptr<MixSource>> activeSources;
    {
        std::lock_guard<std::mutex> lock(sourcesMutex_);
        activeSources = sources_;
    }

    if (outMeters) {
        outMeters->clear();
        outMeters->reserve(activeSources.size() + 1);
    }

    for (auto& src : activeSources) {
        MeterLevels lvl = src->pullAndMix(outStereo.data(), frames, rate);
        if (outMeters) {
            outMeters->push_back(lvl);
        }
    }

    // Apply smoothed master volume & mute.
    const float targetMaster = masterMuted_.load(std::memory_order_relaxed)
                                   ? 0.0f
                                   : masterVolume_.load(std::memory_order_relaxed);
    const float gainStep = (frames > 0) ? ((targetMaster - currentMasterGain_) / static_cast<float>(frames)) : 0.0f;
    float gain = currentMasterGain_;
    for (size_t i = 0; i < frames; ++i) {
        gain += gainStep;
        outStereo[i * 2] *= gain;
        outStereo[i * 2 + 1] *= gain;
    }
    currentMasterGain_ = targetMaster;

    float prePeak = 0.0f;
    const bool clipped = limiter_.processInPlace(outStereo.data(), frames * 2, &prePeak);
    MeterLevels masterLevel = masterMeter_.update(kMasterMeterId, outStereo.data(), frames, clipped);
    if (outMeters) {
        outMeters->push_back(masterLevel);
    }
}

void AudioMixer::mixThreadMain() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    MmcssThreadGuard mmcss(L"Pro Audio");

    // 10 ms periodic high-resolution wakeups + QPC sample-accurate frame pacing
    constexpr int kQuantumMs = 10;
    const uint32_t rate = sampleRate_.load();
    const size_t maxBlockFrames = std::max<size_t>(rate / 20, 256); // cap 50 ms per wake

    UniqueHandle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    if (!timer) {
        timer.reset(CreateWaitableTimerW(nullptr, FALSE, nullptr));
    }

    if (timer) {
        LARGE_INTEGER dueTime{};
        dueTime.QuadPart = -10000LL * kQuantumMs;
        SetWaitableTimer(timer.get(), &dueTime, kQuantumMs, nullptr, nullptr, FALSE);
    }

    LARGE_INTEGER qpcFreq{};
    LARGE_INTEGER qpcStart{};
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);
    uint64_t totalFramesGenerated = 0;

    std::vector<float> mixBuffer;
    std::vector<MeterLevels> meters;
    uint32_t meterTick = 0;

    HANDLE waitHandles[2] = {stopEvent_.get(), timer.get()};
    while (running_.load()) {
        if (timer) {
            DWORD res = WaitForMultipleObjects(2, waitHandles, FALSE, 50);
            if (res == WAIT_OBJECT_0) {
                break;
            }
        } else {
            if (WaitForSingleObject(stopEvent_.get(), kQuantumMs) == WAIT_OBJECT_0) {
                break;
            }
        }

        LARGE_INTEGER qpcNow{};
        QueryPerformanceCounter(&qpcNow);
        const double elapsedSec = static_cast<double>(qpcNow.QuadPart - qpcStart.QuadPart) /
                                  static_cast<double>(qpcFreq.QuadPart);
        const uint64_t targetTotalFrames = static_cast<uint64_t>(elapsedSec * static_cast<double>(rate));
        if (targetTotalFrames <= totalFramesGenerated) {
            continue;
        }

        size_t framesToGen = static_cast<size_t>(targetTotalFrames - totalFramesGenerated);
        if (framesToGen > maxBlockFrames) {
            // Re-sync after sleep/debugger pause instead of bursting stale blocks.
            totalFramesGenerated = targetTotalFrames - (rate / 100);
            framesToGen = rate / 100;
        }
        totalFramesGenerated += framesToGen;

        const bool wantMeters = (onMeters_ != nullptr) && ((meterTick++ % 3) == 0);
        processSingleBlock(framesToGen, mixBuffer, wantMeters ? &meters : nullptr);

        if (onOutput_) {
            onOutput_(mixBuffer.data(), framesToGen, rate);
        }
        if (wantMeters && onMeters_) {
            onMeters_(meters);
        }
    }
}

} // namespace wavebridge
