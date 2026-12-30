#ifndef AUDIO_SAMPLE_BUFFER_HPP
#define AUDIO_SAMPLE_BUFFER_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

// A bounded FIFO of signed, mono 8-bit PCM bytes. Access is serialized by
// SDL's audio lock (the SDL callback already holds it). If the producer gets
// ahead, discard the oldest sample rather than corrupt memory or add latency.
template <std::size_t Capacity>
class AudioSampleBuffer {
    static_assert(Capacity > 0, "PCM FIFO must not be empty");
public:
    void push(uint8_t sample) {
        if (size_ == Capacity) {
            head_ = (head_ + 1) % Capacity;
            --size_;
        }
        data_[(head_ + size_) % Capacity] = sample;
        ++size_;
    }

    void output(uint8_t* destination, std::size_t requested) {
        const std::size_t available = std::min(requested, size_);
        const std::size_t first = std::min(available, Capacity - head_);
        if (first) std::memcpy(destination, data_.data() + head_, first);
        if (available > first) std::memcpy(destination + first, data_.data(), available - first);
        // AUDIO_S8 silence is zero. Never leave a callback's unused bytes undefined.
        if (requested > available) std::memset(destination + available, 0, requested - available);
        head_ = (head_ + available) % Capacity;
        size_ -= available;
    }

private:
    std::array<uint8_t, Capacity> data_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

// Preserve fractional samples so non-divisible rates do not drift.
class AudioSampleClock {
public:
    int samplesForTick(int frequency, int frameRate) {
        if (frequency <= 0 || frameRate <= 0) return 0;
        const uint64_t ticksPerSecond = 4ULL * static_cast<uint64_t>(frameRate);
        remainder_ += static_cast<uint64_t>(frequency);
        const int result = static_cast<int>(remainder_ / ticksPerSecond);
        remainder_ %= ticksPerSecond;
        return result;
    }
private:
    uint64_t remainder_ = 0;
};

#endif
