#pragma once

#include "Core/AudioTypes.h"

#include <cstddef>
#include <cstdint>

namespace wavebridge {

/**
 * @brief Computes per-channel RMS and peak levels with smooth exponential release ballistics.
 */
class MeterCalculator {
public:
    explicit MeterCalculator(float releaseCoeff = 0.80f) noexcept;

    MeterLevels update(uint32_t sourceId,
                       const float* stereoSamples,
                       size_t frameCount,
                       bool clipped = false) noexcept;

    void reset() noexcept;

private:
    float releaseCoeff_;
    float smoothedRmsL_ = 0.0f;
    float smoothedRmsR_ = 0.0f;
    float smoothedPeakL_ = 0.0f;
    float smoothedPeakR_ = 0.0f;
};

} // namespace wavebridge
