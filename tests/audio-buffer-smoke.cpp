#include "../source/Emulation/AudioSampleBuffer.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cmath>

int main() {
    AudioSampleBuffer<8> queue;
    std::array<uint8_t, 12> out;
    out.fill(0xac);
    queue.output(out.data(), out.size());
    assert(std::all_of(out.begin(), out.end(), [](uint8_t v) { return v == 0; }));
    queue.push(10); queue.push(20); queue.push(30);
    out.fill(0xac);
    queue.output(out.data(), 5);
    assert(out[0] == 10 && out[1] == 20 && out[2] == 30 && out[3] == 0 && out[4] == 0 && out[5] == 0xac);
    for (uint8_t i=1; i<=12; ++i) queue.push(i);
    queue.output(out.data(), 8);
    for (int i=0; i<8; ++i) assert(out[i] == i+5);
    for (uint8_t i=1; i<=7; ++i) queue.push(i);
    queue.output(out.data(), 3);
    for (int i=0; i<3; ++i) assert(out[i] == i+1);
    for (uint8_t i=8; i<=11; ++i) queue.push(i);
    queue.output(out.data(), 12);
    for (int i=0; i<8; ++i) assert(out[i] == i+4);
    for (int i=8; i<12; ++i) assert(out[i] == 0);
    // Signed 16-bit frames remain atomic across overflow and wrap, even when
    // a malformed request contains a partial final sample.
    AudioSampleBuffer<3, int16_t> pcm;
    for (const int16_t v : {-30000, -12345, 12345, 30000}) pcm.push(v);
    std::array<int16_t, 4> signedOut{1, 1, 1, 1};
    pcm.output(reinterpret_cast<uint8_t*>(signedOut.data()), sizeof(signedOut));
    assert((signedOut == std::array<int16_t, 4>{-12345, 12345, 30000, 0}));
    pcm.push(-2048);
    std::array<uint8_t, 3> oddOut{0xff, 0xff, 0xff};
    pcm.output(oddOut.data(), oddOut.size());
    int16_t recovered;
    std::memcpy(&recovered, oddOut.data(), sizeof(recovered));
    assert(recovered == -2048 && oddOut[2] == 0);

    // Numerical non-musical PCM test: a DC step must settle to digital zero.
    // A subsequent falling edge must be negative, not unsigned wrap or clipping.
    for (const int rate : {22050, 44100, 48000, 96000}) {
        PcmOutputFilter filter;
        filter.setSampleRate(rate);
        assert(filter.convert(0.0) == 0);
        const auto positive = filter.convert(.42735); // analytical APU maximum
        assert(positive > 27000 && positive < 29000);
        int16_t settled = 1;
        for (int i=0; i<rate/10; ++i) settled = filter.convert(.42735);
        assert(std::abs(settled) <= 1);
        const auto negative = filter.convert(0.0);
        assert(negative < -27000 && negative > -29000);
        for (int i=0; i<rate/10; ++i) settled = filter.convert(0.0);
        assert(std::abs(settled) <= 1);
        assert(filter.convert(1.0) == 32767);
        assert(filter.convert(0.0) <= 0);
    }
    for (const int rate : {22050, 44100, 48000, 96000}) {
        for (const int frameRate : {50, 60, 144}) {
            AudioSampleClock clock;
            int total = 0;
            for (int tick=0; tick<frameRate*4; ++tick) total += clock.samplesForTick(rate, frameRate);
            assert(total == rate);
        }
    }
    return 0;
}
