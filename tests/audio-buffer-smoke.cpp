#include "../source/Emulation/AudioSampleBuffer.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>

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
