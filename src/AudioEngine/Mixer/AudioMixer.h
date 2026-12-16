#pragma once

#include "Core/AudioTypes.h"
#include "Core/ComPtr.h"
#include "Core/LockFreeRingBuffer.h"
#include "Mixer/MeterCalculator.h"
#include "Mixer/Resampler.h"
#include "Mixer/SoftLimiter.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace wavebridge {

/**
 * @brief Represents one audio input source (an application or microphone) feeding the mixer.
 *
 * Producer (capture thread) calls `pushAudio()` wait-free.
 * Consumer (mixer thread) calls `pullAndMix()` on the mixing cadence.
 */
class MixSource {
public:
    MixSource(uint32_t sourceId, uint32_t engineSampleRate, uint32_t initialInputRate = 48000);

    uint32_t sourceId() const noexcept { return sourceId_; }

    void setControls(float volume, bool muted) noexcept;
    void setEngineSampleRate(uint32_t engineSampleRate) noexcept;
    void setPrebufferMs(uint32_t ms) noexcept;

    /**
     * @brief Called by the capture thread (wait-free) to push captured audio.
     */
    void pushAudio(const float* samples, uint32_t frames, uint32_t inputRate, uint16_t channels);

    /**
     * @brief Called solely by the mixer thread to pull `outFrames` stereo frames,
     *        apply smoothed gain/mute, update meters, and add into `mixAccum`.
     */
    MeterLevels pullAndMix(float* mixAccum, size_t outFrames, uint32_t engineSampleRate);

    void reset();

private:
    const uint32_t sourceId_;

    std::atomic<float> targetVolume_{1.0f};
    std::atomic<bool> targetMuted_{false};
    std::atomic<uint32_t> incomingSampleRate_{48000};

    // Producer-only scratch (never touched by mixer thread)
    std::vector<float> producerStereoScratch_;

    // Wait-free SPSC ring buffer storing interleaved stereo floats at `incomingSampleRate_`
    LockFreeRingBuffer<float> ringBuffer_;

    // Consumer-only state (mixer thread)
    PolyphaseResampler resampler_;
    MeterCalculator meter_;
    std::vector<float> pullInputScratch_;
    std::vector<float> resampledQueue_;
    size_t resampledReadOffset_ = 0;
    float currentGain_ = 1.0f;
    uint32_t prebufferMs_ = 0;
    bool primed_ = false;
    uint32_t emptyTicks_ = 0;
    float lastSampleL_ = 0.0f;
    float lastSampleR_ = 0.0f;
};

/**
 * @brief Real-time 32-bit float audio mixing engine.
 */
class AudioMixer {
public:
    using OutputCallback = std::function<void(const float* stereoSamples, size_t frameCount, uint32_t sampleRate)>;
    using MeterCallback = std::function<void(const std::vector<MeterLevels>& meters)>;

    AudioMixer() = default;
    ~AudioMixer();

    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;

    std::shared_ptr<MixSource> addOrGetSource(uint32_t sourceId, uint32_t initialInputRate = 48000);
    void removeSource(uint32_t sourceId);
    void clearSources();

    void setSourceControls(uint32_t sourceId, float volume, bool muted);
    void setMasterControls(float volume, bool muted) noexcept;

    bool start(uint32_t sampleRate, OutputCallback onOutput, MeterCallback onMeters = nullptr);
    void stop();

    bool isRunning() const noexcept { return running_.load(); }
    uint32_t sampleRate() const noexcept { return sampleRate_.load(); }

    /**
     * @brief Synchronous single-block mix helper (used by deterministic unit tests).
     */
    void processSingleBlock(size_t frames,
                            std::vector<float>& outStereo,
                            std::vector<MeterLevels>* outMeters = nullptr);

private:
    void mixThreadMain();

    mutable std::mutex sourcesMutex_;
    std::vector<std::shared_ptr<MixSource>> sources_;

    std::atomic<uint32_t> sampleRate_{48000};
    std::atomic<float> masterVolume_{1.0f};
    std::atomic<bool> masterMuted_{false};
    float currentMasterGain_ = 1.0f;

    SoftLimiter limiter_;
    MeterCalculator masterMeter_;

    OutputCallback onOutput_;
    MeterCallback onMeters_;

    UniqueHandle stopEvent_;
    std::thread thread_;
    std::atomic<bool> running_{false};
};

} // namespace wavebridge
