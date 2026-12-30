#ifndef AUDIO_SAMPLE_BUFFER_HPP
#define AUDIO_SAMPLE_BUFFER_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>

// A bounded FIFO of signed mono PCM samples. Access is serialized by
// SDL's audio lock (the SDL callback already holds it). If the producer gets
// ahead, discard the oldest sample rather than corrupt memory or add latency.
template <std::size_t Capacity, typename Sample = uint8_t>
class AudioSampleBuffer {
    static_assert(Capacity > 0, "PCM FIFO must not be empty");
public:
    void push(Sample sample) {
        if (size_ == Capacity) {
            head_ = (head_ + 1) % Capacity;
            --size_;
        }
        data_[(head_ + size_) % Capacity] = sample;
        ++size_;
    }

    void output(uint8_t* destination, std::size_t requested) {
        const std::size_t available = std::min(requested / sizeof(Sample), size_);
        const std::size_t first = std::min(available, Capacity - head_);
        if (first) std::memcpy(destination, data_.data() + head_, first * sizeof(Sample));
        if (available > first) std::memcpy(destination + first * sizeof(Sample), data_.data(), (available - first) * sizeof(Sample));
        // Signed PCM silence is all-zero bytes, including any partial trailing sample.
        const std::size_t copied = available * sizeof(Sample);
        if (requested > copied) std::memset(destination + copied, 0, requested - copied);
        head_ = (head_ + available) % Capacity;
        size_ -= available;
    }

private:
    std::array<Sample, Capacity> data_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

// The APU mixes nonnegative channel levels, not signed PCM. Remove the slow
// DC component before converting to native-endian S16, preserve the relative
// channel weights, and avoid clipping or 8-bit quantization artefacts.
class PcmOutputFilter {
public:
    void setSampleRate(int frequency) {
        if (frequency <= 0 || frequency == frequency_) return;
        frequency_ = frequency;
        coefficient_ = std::exp(-6.283185307179586 * 90.0 / frequency_);
    }

    int16_t convert(double level) {
        const double input = std::clamp(level * 2.0, 0.0, 1.0);
        const double output = input - previousInput_ + coefficient_ * previousOutput_;
        previousInput_ = input;
        previousOutput_ = output;
        return static_cast<int16_t>(std::lround(std::clamp(output, -1.0, 1.0) * 32767.0));
    }

private:
    int frequency_ = 0;
    double coefficient_ = 0.988; // 48 kHz default, set explicitly by the producer.
    double previousInput_ = 0.0;
    double previousOutput_ = 0.0;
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
