#include "Mixer/Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wavebridge {

namespace {
constexpr double kPi = 3.14159265358979323846;
} // namespace

void mapChannelsToStereo(const float* input,
                         size_t frameCount,
                         uint16_t inputChannels,
                         std::vector<float>& outStereo) {
    outStereo.resize(frameCount * 2);
    if (input == nullptr || frameCount == 0 || inputChannels == 0) {
        std::fill(outStereo.begin(), outStereo.end(), 0.0f);
        return;
    }

    if (inputChannels == 2) {
        std::memcpy(outStereo.data(), input, frameCount * 2 * sizeof(float));
        return;
    }

    if (inputChannels == 1) {
        for (size_t i = 0; i < frameCount; ++i) {
            const float s = input[i];
            outStereo[i * 2] = s;
            outStereo[i * 2 + 1] = s;
        }
        return;
    }

    // Multi-channel (>2): standard L/R + weighted center + surround downmix.
    for (size_t i = 0; i < frameCount; ++i) {
        const float* frame = input + i * inputChannels;
        float left = frame[0];
        float right = frame[1];
        if (inputChannels >= 3) {
            // Center channel (index 2) split -3 dB to L and R.
            const float c = frame[2] * 0.70710678f;
            left += c;
            right += c;
        }
        // Skip LFE (index 3 in 5.1/7.1); blend remaining surround pairs evenly.
        for (uint16_t ch = 4; ch + 1 < inputChannels; ch += 2) {
            left += frame[ch] * 0.5f;
            right += frame[ch + 1] * 0.5f;
        }
        outStereo[i * 2] = left;
        outStereo[i * 2 + 1] = right;
    }
}

PolyphaseResampler::PolyphaseResampler(uint32_t inputRate, uint32_t outputRate) {
    buildKernelTable();
    configure(inputRate, outputRate);
}

void PolyphaseResampler::configure(uint32_t inputRate, uint32_t outputRate) {
    inputRate_ = std::max<uint32_t>(inputRate, 1);
    outputRate_ = std::max<uint32_t>(outputRate, 1);
    baseStep_ = static_cast<double>(inputRate_) / static_cast<double>(outputRate_);
    reset();
}

void PolyphaseResampler::reset() {
    phase_ = static_cast<double>(kHalfTaps);
    history_.assign(static_cast<size_t>(kTaps) * 2, 0.0f);
}

void PolyphaseResampler::setDriftCompensation(double factor) noexcept {
    driftFactor_ = std::clamp(factor, 0.98, 1.02);
}

size_t PolyphaseResampler::estimateInputFramesNeeded(size_t targetOutFrames) const noexcept {
    const double step = baseStep_ * driftFactor_;
    return static_cast<size_t>(std::ceil(static_cast<double>(targetOutFrames) * step)) + 2;
}

size_t PolyphaseResampler::process(const float* inStereo, size_t inFrames, std::vector<float>& outStereo) {
    if (inFrames > 0 && inStereo != nullptr) {
        const size_t oldSize = history_.size();
        history_.resize(oldSize + inFrames * 2);
        std::memcpy(history_.data() + oldSize, inStereo, inFrames * 2 * sizeof(float));
    }

    const size_t totalFrames = history_.size() / 2;
    if (totalFrames < static_cast<size_t>(kTaps)) {
        return 0;
    }

    // Fast path when rates match 1:1 and no drift adjustment is active.
    const double step = baseStep_ * driftFactor_;
    if (inputRate_ == outputRate_ && std::abs(driftFactor_ - 1.0) < 1e-7 &&
        std::abs(phase_ - static_cast<double>(kHalfTaps)) < 1e-7) {
        const size_t available = totalFrames - static_cast<size_t>(kTaps);
        if (available == 0) {
            return 0;
        }
        const size_t outStart = outStereo.size();
        outStereo.resize(outStart + available * 2);
        std::memcpy(outStereo.data() + outStart,
                    history_.data() + static_cast<size_t>(kHalfTaps) * 2,
                    available * 2 * sizeof(float));

        const size_t tailSamples = static_cast<size_t>(kTaps) * 2;
        std::memmove(history_.data(),
                     history_.data() + available * 2,
                     tailSamples * sizeof(float));
        history_.resize(tailSamples);
        return available;
    }

    const double maxValidPhase = static_cast<double>(totalFrames - kHalfTaps - 1);
    size_t produced = 0;

    while (phase_ <= maxValidPhase) {
        const size_t baseFrame = static_cast<size_t>(phase_);
        const double frac = phase_ - static_cast<double>(baseFrame);

        const float l = interpolateChannel(baseFrame, 0, frac);
        const float r = interpolateChannel(baseFrame, 1, frac);
        outStereo.push_back(l);
        outStereo.push_back(r);

        phase_ += step;
        ++produced;
    }

    // Retain only the last kTaps frames before current phase_ for continuity.
    const size_t integerPos = static_cast<size_t>(phase_);
    const size_t keepStart = (integerPos > static_cast<size_t>(kHalfTaps))
                                 ? (integerPos - static_cast<size_t>(kHalfTaps))
                                 : 0;
    if (keepStart > 0) {
        const size_t remainingFrames = totalFrames - keepStart;
        std::memmove(history_.data(),
                     history_.data() + keepStart * 2,
                     remainingFrames * 2 * sizeof(float));
        history_.resize(remainingFrames * 2);
        phase_ -= static_cast<double>(keepStart);
    }

    return produced;
}

void PolyphaseResampler::buildKernelTable() {
    kernelTable_.resize(static_cast<size_t>(kPhases + 1) * kTaps);
    // Slight cutoff scale (< 1.0) improves stopband rejection on downsampling.
    constexpr double kCutoff = 0.90;

    for (int p = 0; p <= kPhases; ++p) {
        const double frac = static_cast<double>(p) / static_cast<double>(kPhases);
        double sum = 0.0;
        float* row = kernelTable_.data() + static_cast<size_t>(p) * kTaps;

        for (int t = 0; t < kTaps; ++t) {
            const double x = static_cast<double>(t - kHalfTaps) - frac;
            double sincVal = 1.0;
            if (std::abs(x) > 1e-9) {
                const double arg = kPi * kCutoff * x;
                sincVal = std::sin(arg) / arg;
            }

            // Blackman window over [-kHalfTaps, kHalfTaps - 1]
            const double wPos = (static_cast<double>(t) - frac) / static_cast<double>(kTaps - 1);
            double win = 0.0;
            if (wPos >= 0.0 && wPos <= 1.0) {
                win = 0.42 - 0.5 * std::cos(2.0 * kPi * wPos) + 0.08 * std::cos(4.0 * kPi * wPos);
            }

            const double coeff = sincVal * win;
            row[t] = static_cast<float>(coeff);
            sum += coeff;
        }

        if (std::abs(sum) > 1e-9) {
            const float invSum = static_cast<float>(1.0 / sum);
            for (int t = 0; t < kTaps; ++t) {
                row[t] *= invSum;
            }
        }
    }
}

float PolyphaseResampler::interpolateChannel(size_t baseFrame, int channel, double frac) const noexcept {
    const double scaled = frac * static_cast<double>(kPhases);
    const int p0 = std::clamp(static_cast<int>(scaled), 0, kPhases - 1);
    const float alpha = static_cast<float>(scaled - static_cast<double>(p0));

    const float* k0 = kernelTable_.data() + static_cast<size_t>(p0) * kTaps;
    const float* k1 = kernelTable_.data() + static_cast<size_t>(p0 + 1) * kTaps;

    const size_t startFrame = baseFrame - static_cast<size_t>(kHalfTaps);
    float acc = 0.0f;
    for (int t = 0; t < kTaps; ++t) {
        const float w = k0[t] + alpha * (k1[t] - k0[t]);
        const float s = history_[(startFrame + static_cast<size_t>(t)) * 2 + static_cast<size_t>(channel)];
        acc += s * w;
    }
    return acc;
}

} // namespace wavebridge
