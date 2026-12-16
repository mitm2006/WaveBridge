#pragma once

#include <cstddef>

namespace wavebridge {

/**
 * @brief Soft-knee asymptotic limiter protecting output from digital clipping.
 *
 * Linear below `threshold` (default 0.90f ≈ -0.9 dBFS); smoothly compresses peaks
 * above threshold toward [-ceiling, +ceiling] and guarantees hard clamp [-1.0, 1.0].
 */
class SoftLimiter {
public:
    explicit SoftLimiter(float threshold = 0.90f, float ceiling = 0.995f) noexcept;

    /**
     * @brief Processes interleaved samples in-place. Returns true if pre-limiter peak exceeded 1.0f.
     */
    bool processInPlace(float* samples, size_t totalSamples, float* outPrePeak = nullptr) const noexcept;

private:
    float threshold_;
    float ceiling_;
};

} // namespace wavebridge
