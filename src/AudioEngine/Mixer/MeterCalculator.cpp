#include "Mixer/MeterCalculator.h"

#include <algorithm>
#include <cmath>

namespace wavebridge {

MeterCalculator::MeterCalculator(float releaseCoeff) noexcept
    : releaseCoeff_(std::clamp(releaseCoeff, 0.0f, 0.99f)) {}

MeterLevels MeterCalculator::update(uint32_t sourceId,
                                    const float* stereoSamples,
                                    size_t frameCount,
                                    bool clipped) noexcept {
    float sumSqL = 0.0f;
    float sumSqR = 0.0f;
    float peakL = 0.0f;
    float peakR = 0.0f;

    if (stereoSamples && frameCount > 0) {
        for (size_t i = 0; i < frameCount; ++i) {
            const float l = std::fabs(stereoSamples[i * 2]);
            const float r = std::fabs(stereoSamples[i * 2 + 1]);
            sumSqL += l * l;
            sumSqR += r * r;
            if (l > peakL) peakL = l;
            if (r > peakR) peakR = r;
        }
    }

    const float invFrames = frameCount > 0 ? (1.0f / static_cast<float>(frameCount)) : 0.0f;
    const float rmsL = std::sqrt(sumSqL * invFrames);
    const float rmsR = std::sqrt(sumSqR * invFrames);

    auto smooth = [this](float current, float target) {
        return (target >= current) ? target : (current * releaseCoeff_ + target * (1.0f - releaseCoeff_));
    };

    smoothedRmsL_ = smooth(smoothedRmsL_, rmsL);
    smoothedRmsR_ = smooth(smoothedRmsR_, rmsR);
    smoothedPeakL_ = smooth(smoothedPeakL_, peakL);
    smoothedPeakR_ = smooth(smoothedPeakR_, peakR);

    MeterLevels levels;
    levels.sourceId = sourceId;
    levels.rmsL = std::clamp(smoothedRmsL_, 0.0f, 1.5f);
    levels.rmsR = std::clamp(smoothedRmsR_, 0.0f, 1.5f);
    levels.peakL = std::clamp(smoothedPeakL_, 0.0f, 1.5f);
    levels.peakR = std::clamp(smoothedPeakR_, 0.0f, 1.5f);
    levels.clipped = clipped;
    return levels;
}

void MeterCalculator::reset() noexcept {
    smoothedRmsL_ = 0.0f;
    smoothedRmsR_ = 0.0f;
    smoothedPeakL_ = 0.0f;
    smoothedPeakR_ = 0.0f;
}

} // namespace wavebridge
