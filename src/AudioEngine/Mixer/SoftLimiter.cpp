#include "Mixer/SoftLimiter.h"

#include <algorithm>
#include <cmath>

namespace wavebridge {

SoftLimiter::SoftLimiter(float threshold, float ceiling) noexcept
    : threshold_(std::clamp(threshold, 0.1f, 0.99f))
    , ceiling_(std::clamp(ceiling, threshold_ + 0.005f, 1.0f)) {}

bool SoftLimiter::processInPlace(float* samples, size_t totalSamples, float* outPrePeak) const noexcept {
    if (!samples || totalSamples == 0) {
        if (outPrePeak) *outPrePeak = 0.0f;
        return false;
    }

    float maxPre = 0.0f;
    const float headroom = ceiling_ - threshold_;

    for (size_t i = 0; i < totalSamples; ++i) {
        const float x = samples[i];
        const float absX = std::fabs(x);
        if (absX > maxPre) {
            maxPre = absX;
        }

        if (absX > threshold_) {
            const float excess = absX - threshold_;
            const float compressed = threshold_ + headroom * std::tanh(excess / headroom);
            const float limited = std::min(compressed, ceiling_);
            samples[i] = (x >= 0.0f) ? limited : -limited;
        }
    }

    if (outPrePeak) {
        *outPrePeak = maxPre;
    }
    return maxPre > 1.0f;
}

} // namespace wavebridge
