#pragma once

#include <windows.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace wavebridge {

enum class SampleFormatKind {
    Float32,
    Pcm16,
    Pcm24,
    Pcm32,
    Unknown
};

inline WAVEFORMATEXTENSIBLE makeFloatWaveFormat(uint32_t sampleRate, uint16_t channels) noexcept {
    WAVEFORMATEXTENSIBLE wfx{};
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = channels;
    wfx.Format.nSamplesPerSec = sampleRate;
    wfx.Format.wBitsPerSample = 32;
    wfx.Format.nBlockAlign = static_cast<WORD>(channels * sizeof(float));
    wfx.Format.nAvgBytesPerSec = sampleRate * wfx.Format.nBlockAlign;
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.Samples.wValidBitsPerSample = 32;
    wfx.dwChannelMask = (channels == 1) ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    wfx.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return wfx;
}

inline SampleFormatKind detectSampleFormat(const WAVEFORMATEX* wfx) noexcept {
    if (!wfx) {
        return SampleFormatKind::Unknown;
    }
    WORD tag = wfx->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) {
            tag = WAVE_FORMAT_IEEE_FLOAT;
        } else if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
            tag = WAVE_FORMAT_PCM;
        }
    }

    if (tag == WAVE_FORMAT_IEEE_FLOAT && wfx->wBitsPerSample == 32) {
        return SampleFormatKind::Float32;
    }
    if (tag == WAVE_FORMAT_PCM) {
        if (wfx->wBitsPerSample == 16) return SampleFormatKind::Pcm16;
        if (wfx->wBitsPerSample == 24) return SampleFormatKind::Pcm24;
        if (wfx->wBitsPerSample == 32) return SampleFormatKind::Pcm32;
    }
    return SampleFormatKind::Unknown;
}

/**
 * @brief Converts a captured packet (or silence) into 32-bit float samples in `outScratch`.
 */
inline void convertPacketToFloat(const BYTE* data,
                                 UINT32 frameCount,
                                 uint16_t channels,
                                 SampleFormatKind kind,
                                 bool silentFlag,
                                 std::vector<float>& outScratch) {
    const size_t totalSamples = static_cast<size_t>(frameCount) * channels;
    outScratch.resize(totalSamples);
    if (silentFlag || data == nullptr || frameCount == 0) {
        std::fill(outScratch.begin(), outScratch.end(), 0.0f);
        return;
    }

    switch (kind) {
        case SampleFormatKind::Float32:
            std::memcpy(outScratch.data(), data, totalSamples * sizeof(float));
            break;
        case SampleFormatKind::Pcm16: {
            const auto* src = reinterpret_cast<const int16_t*>(data);
            constexpr float kScale = 1.0f / 32768.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                outScratch[i] = static_cast<float>(src[i]) * kScale;
            }
            break;
        }
        case SampleFormatKind::Pcm24: {
            constexpr float kScale = 1.0f / 8388608.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                const BYTE* p = data + i * 3;
                int32_t val = (static_cast<int32_t>(p[0])) |
                              (static_cast<int32_t>(p[1]) << 8) |
                              (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16);
                outScratch[i] = static_cast<float>(val) * kScale;
            }
            break;
        }
        case SampleFormatKind::Pcm32: {
            const auto* src = reinterpret_cast<const int32_t*>(data);
            constexpr float kScale = 1.0f / 2147483648.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                outScratch[i] = static_cast<float>(src[i]) * kScale;
            }
            break;
        }
        case SampleFormatKind::Unknown:
            std::fill(outScratch.begin(), outScratch.end(), 0.0f);
            break;
    }
}

/**
 * @brief Converts 32-bit float samples into the target render endpoint sample format.
 */
inline void convertFloatToRenderPacket(const float* src,
                                       UINT32 frameCount,
                                       uint16_t channels,
                                       SampleFormatKind kind,
                                       BYTE* dst) {
    const size_t totalSamples = static_cast<size_t>(frameCount) * channels;
    if (src == nullptr || dst == nullptr || totalSamples == 0) {
        return;
    }

    switch (kind) {
        case SampleFormatKind::Float32:
            std::memcpy(dst, src, totalSamples * sizeof(float));
            break;
        case SampleFormatKind::Pcm16: {
            auto* out = reinterpret_cast<int16_t*>(dst);
            for (size_t i = 0; i < totalSamples; ++i) {
                float s = std::clamp(src[i], -1.0f, 1.0f);
                out[i] = static_cast<int16_t>(s * 32767.0f);
            }
            break;
        }
        case SampleFormatKind::Pcm24: {
            for (size_t i = 0; i < totalSamples; ++i) {
                float s = std::clamp(src[i], -1.0f, 1.0f);
                int32_t v = static_cast<int32_t>(s * 8388607.0f);
                BYTE* p = dst + i * 3;
                p[0] = static_cast<BYTE>(v & 0xFF);
                p[1] = static_cast<BYTE>((v >> 8) & 0xFF);
                p[2] = static_cast<BYTE>((v >> 16) & 0xFF);
            }
            break;
        }
        case SampleFormatKind::Pcm32: {
            auto* out = reinterpret_cast<int32_t*>(dst);
            for (size_t i = 0; i < totalSamples; ++i) {
                float s = std::clamp(src[i], -1.0f, 1.0f);
                out[i] = static_cast<int32_t>(s * 2147483647.0);
            }
            break;
        }
        case SampleFormatKind::Unknown:
            std::memset(dst, 0, totalSamples * sizeof(float));
            break;
    }
}

} // namespace wavebridge
