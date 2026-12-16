#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wavebridge {

/**
 * @brief Converts an arbitrary input channel layout (1, 2, or >2 channels) into interleaved stereo.
 *        `outStereo` is resized to `frameCount * 2` without shrinking capacity.
 */
void mapChannelsToStereo(const float* input,
                         size_t frameCount,
                         uint16_t inputChannels,
                         std::vector<float>& outStereo);

/**
 * @brief Streaming stereo 16-tap Blackman-windowed sinc polyphase resampler.
 *
 * Supports arbitrary input/output sample rates (e.g., 44100 <-> 48000 <-> 96000)
 * and slight dynamic ratio adjustments for clock-drift compensation without allocations.
 */
class PolyphaseResampler {
public:
    PolyphaseResampler(uint32_t inputRate = 48000, uint32_t outputRate = 48000);

    void configure(uint32_t inputRate, uint32_t outputRate);
    void reset();

    uint32_t inputRate() const noexcept { return inputRate_; }
    uint32_t outputRate() const noexcept { return outputRate_; }

    /**
     * @brief Adjusts effective input/output step ratio by a small factor (e.g. 1.0005)
     *        to absorb hardware clock drift.
     */
    void setDriftCompensation(double factor) noexcept;

    /**
     * @brief Pushes stereo input frames into the internal history buffer and generates
     *        as many stereo output frames as available, appending into `outStereo`.
     */
    size_t process(const float* inStereo, size_t inFrames, std::vector<float>& outStereo);

    /**
     * @brief Estimates how many input frames are needed to produce `targetOutFrames`.
     */
    size_t estimateInputFramesNeeded(size_t targetOutFrames) const noexcept;

private:
    static constexpr int kTaps = 16;
    static constexpr int kHalfTaps = kTaps / 2;
    static constexpr int kPhases = 256;

    void buildKernelTable();
    float interpolateChannel(size_t baseFrame, int channel, double frac) const noexcept;

    uint32_t inputRate_ = 48000;
    uint32_t outputRate_ = 48000;
    double baseStep_ = 1.0;
    double driftFactor_ = 1.0;
    double phase_ = 0.0;

    // Interleaved stereo history buffer holding trailing frames + new input.
    std::vector<float> history_;
    std::vector<float> kernelTable_; // (kPhases + 1) * kTaps
};

} // namespace wavebridge
