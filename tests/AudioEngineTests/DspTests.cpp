#include "TestHarness.h"
#include "Mixer/AudioMixer.h"
#include "Mixer/MeterCalculator.h"
#include "Mixer/Resampler.h"
#include "Mixer/SoftLimiter.h"

#include <cmath>
#include <vector>

using namespace wavebridge;

namespace {
constexpr double kPi = 3.14159265358979323846;

std::vector<float> makeSineStereo(uint32_t rate, double freqHz, size_t frames, float ampL, float ampR) {
    std::vector<float> buf(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        double phase = 2.0 * kPi * freqHz * static_cast<double>(i) / static_cast<double>(rate);
        float s = static_cast<float>(std::sin(phase));
        buf[i * 2] = s * ampL;
        buf[i * 2 + 1] = s * ampR;
    }
    return buf;
}
} // namespace

TEST(DSP, ChannelMappingMonoAndSurround) {
    std::vector<float> mono{0.25f, -0.5f};
    std::vector<float> stereo;
    mapChannelsToStereo(mono.data(), 2, 1, stereo);
    EXPECT_EQ(stereo.size(), size_t(4));
    EXPECT_NEAR(stereo[0], 0.25f, 1e-6);
    EXPECT_NEAR(stereo[1], 0.25f, 1e-6);
    EXPECT_NEAR(stereo[2], -0.5f, 1e-6);
    EXPECT_NEAR(stereo[3], -0.5f, 1e-6);

    // 5.1 layout: FL=0.4, FR=0.2, FC=0.2, LFE=0.9 (ignored), BL=0.1, BR=0.1
    std::vector<float> surround{0.4f, 0.2f, 0.2f, 0.9f, 0.1f, 0.1f};
    mapChannelsToStereo(surround.data(), 1, 6, stereo);
    EXPECT_NEAR(stereo[0], 0.4f + 0.2f * 0.70710678f + 0.05f, 1e-4);
    EXPECT_NEAR(stereo[1], 0.2f + 0.2f * 0.70710678f + 0.05f, 1e-4);
}

TEST(DSP, PolyphaseResampler44100To48000PreservesSine) {
    constexpr uint32_t inRate = 44100;
    constexpr uint32_t outRate = 48000;
    constexpr double freqHz = 1000.0;

    auto input = makeSineStereo(inRate, freqHz, 4410, 0.5f, 0.5f); // 100 ms
    PolyphaseResampler resampler(inRate, outRate);
    std::vector<float> output;
    resampler.process(input.data(), 4410, output);

    const size_t outFrames = output.size() / 2;
    EXPECT_TRUE(outFrames > 4600 && outFrames < 4900);

    // Skip initial filter warm-up (first 100 frames) and verify RMS matches 0.5 / sqrt(2).
    double sumSq = 0.0;
    size_t count = 0;
    for (size_t i = 200; i + 200 < outFrames; ++i) {
        sumSq += static_cast<double>(output[i * 2]) * output[i * 2];
        ++count;
    }
    double rms = std::sqrt(sumSq / static_cast<double>(count));
    EXPECT_NEAR(rms, 0.5 / std::sqrt(2.0), 0.015);
}

TEST(DSP, SoftLimiterIsLinearBelowThresholdAndClampedAbove) {
    SoftLimiter limiter(0.90f, 0.995f);
    std::vector<float> buf{0.5f, -0.8f, 1.5f, -3.0f};
    float prePeak = 0.0f;
    bool clipped = limiter.processInPlace(buf.data(), buf.size(), &prePeak);

    EXPECT_TRUE(clipped);
    EXPECT_NEAR(prePeak, 3.0f, 1e-6);
    EXPECT_NEAR(buf[0], 0.5f, 1e-6);
    EXPECT_NEAR(buf[1], -0.8f, 1e-6);
    EXPECT_TRUE(buf[2] > 0.90f && buf[2] <= 0.995f);
    EXPECT_TRUE(buf[3] < -0.90f && buf[3] >= -0.995f);
}

TEST(DSP, MeterCalculatorSineRmsAndPeak) {
    MeterCalculator meter(0.0f); // no decay smoothing for instant measurement
    auto sine = makeSineStereo(48000, 1000.0, 480, 0.8f, 0.4f);
    MeterLevels lvl = meter.update(42, sine.data(), 480, false);

    EXPECT_EQ(lvl.sourceId, uint32_t(42));
    EXPECT_NEAR(lvl.rmsL, 0.8f / std::sqrt(2.0f), 0.02);
    EXPECT_NEAR(lvl.rmsR, 0.4f / std::sqrt(2.0f), 0.02);
    EXPECT_NEAR(lvl.peakL, 0.8f, 0.01);
    EXPECT_NEAR(lvl.peakR, 0.4f, 0.01);
}

TEST(DSP, AudioMixerCombinesSourcesAndRespectsMutes) {
    AudioMixer mixer;
    auto s1 = mixer.addOrGetSource(101, 48000);
    auto s2 = mixer.addOrGetSource(102, 48000);

    std::vector<float> dc1(480 * 2, 0.25f);
    std::vector<float> dc2(480 * 2, 0.35f);
    s1->pushAudio(dc1.data(), 480, 48000, 2);
    s2->pushAudio(dc2.data(), 480, 48000, 2);

    std::vector<float> mixed;
    std::vector<MeterLevels> meters;
    mixer.processSingleBlock(480, mixed, &meters);

    // Tail of block has settled ramp -> 0.25 + 0.35 = 0.60
    EXPECT_NEAR(mixed.back(), 0.60f, 1e-4);
    EXPECT_EQ(meters.size(), size_t(3)); // s1 + s2 + master

    // Mute s1 while keeping s2 active
    s1->setControls(1.0f, true);
    s1->pushAudio(dc1.data(), 480, 48000, 2);
    s2->pushAudio(dc2.data(), 480, 48000, 2);
    mixer.processSingleBlock(480, mixed, &meters);
    EXPECT_NEAR(mixed.back(), 0.35f, 1e-4);

    // Master mute silences entire mix
    mixer.setMasterControls(1.0f, true);
    s1->pushAudio(dc1.data(), 480, 48000, 2);
    s2->pushAudio(dc2.data(), 480, 48000, 2);
    mixer.processSingleBlock(480, mixed, &meters);
    EXPECT_NEAR(mixed.back(), 0.0f, 1e-5);
}

TEST(DSP, JitterPrebufferHoldsSilenceUntilPrimedThenStreamsContinuously) {
    MixSource src(77, 48000, 48000);
    src.setPrebufferMs(20); // requires 960 frames at 48 kHz

    std::vector<float> block1(480 * 2, 0.5f);
    src.pushAudio(block1.data(), 480, 48000, 2);

    // Only 10 ms buffered: should remain silent while priming
    std::vector<float> accum(480 * 2, 0.0f);
    src.pullAndMix(accum.data(), 480, 48000);
    EXPECT_NEAR(accum[0], 0.0f, 1e-6);

    // Push second 10 ms -> reaches 20 ms prime threshold and outputs full signal
    src.pushAudio(block1.data(), 480, 48000, 2);
    std::fill(accum.begin(), accum.end(), 0.0f);
    src.pullAndMix(accum.data(), 480, 48000);
    EXPECT_NEAR(accum.back(), 0.5f, 1e-4);
}
