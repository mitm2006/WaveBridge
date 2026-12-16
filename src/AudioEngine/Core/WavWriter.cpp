#include "Core/WavWriter.h"

#include <algorithm>
#include <filesystem>

namespace wavebridge {

namespace {
template <typename T>
void writeLE(std::ofstream& out, T value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}
} // namespace

WavWriter::~WavWriter() {
    close();
}

bool WavWriter::open(const std::wstring& path, uint32_t sampleRate, uint16_t channels) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (open_) {
        close();
    }

    std::filesystem::path fsPath(path);
    if (fsPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    }

    file_.open(fsPath, std::ios::binary | std::ios::trunc);
    if (!file_.is_open()) {
        return false;
    }

    sampleRate_ = sampleRate;
    channels_ = channels;
    framesWritten_ = 0;
    dataBytes_ = 0;
    open_ = true;

    writeHeaderPlaceholder();
    return file_.good();
}

bool WavWriter::writeSamples(const float* samples, size_t frameCount) {
    if (samples == nullptr || frameCount == 0) {
        return true;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!open_ || !file_.is_open()) {
        return false;
    }

    const size_t sampleCount = frameCount * channels_;
    const size_t byteCount = sampleCount * sizeof(float);
    file_.write(reinterpret_cast<const char*>(samples), static_cast<std::streamsize>(byteCount));
    if (!file_.good()) {
        return false;
    }

    framesWritten_ += frameCount;
    dataBytes_ += static_cast<uint32_t>(byteCount);
    return true;
}

void WavWriter::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!open_) {
        return;
    }
    if (file_.is_open()) {
        finalizeHeader();
        file_.close();
    }
    open_ = false;
}

bool WavWriter::isOpen() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return open_;
}

void WavWriter::writeHeaderPlaceholder() {
    const uint16_t bitsPerSample = 32;
    const uint16_t blockAlign = static_cast<uint16_t>(channels_ * (bitsPerSample / 8));
    const uint32_t byteRate = sampleRate_ * blockAlign;

    file_.write("RIFF", 4);
    writeLE<uint32_t>(file_, 36); // updated on close
    file_.write("WAVE", 4);

    // fmt chunk (16 bytes, IEEE float format tag = 3)
    file_.write("fmt ", 4);
    writeLE<uint32_t>(file_, 16);
    writeLE<uint16_t>(file_, 3); // WAVE_FORMAT_IEEE_FLOAT
    writeLE<uint16_t>(file_, channels_);
    writeLE<uint32_t>(file_, sampleRate_);
    writeLE<uint32_t>(file_, byteRate);
    writeLE<uint16_t>(file_, blockAlign);
    writeLE<uint16_t>(file_, bitsPerSample);

    // data chunk
    file_.write("data", 4);
    writeLE<uint32_t>(file_, 0); // updated on close
}

void WavWriter::finalizeHeader() {
    file_.flush();
    const uint32_t riffSize = 36u + dataBytes_;
    file_.seekp(4, std::ios::beg);
    writeLE<uint32_t>(file_, riffSize);
    file_.seekp(40, std::ios::beg);
    writeLE<uint32_t>(file_, dataBytes_);
    file_.flush();
}

} // namespace wavebridge
