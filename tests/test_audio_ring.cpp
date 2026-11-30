#include "audio_ring.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

// Largest step between consecutive output samples: a pop is a jump far above the signal's own.
static int max_jump(const std::vector<std::int16_t>& s, int prev) {
    int m = 0;
    for (size_t i = 0; i < s.size(); i += 2) { m = std::max(m, std::abs(s[i] - prev)); prev = s[i]; }
    return m;
}

int main() {
    using fb::AudioRing;
    static AudioRing ring;
    std::vector<std::int16_t> out(1024 * 2), dc(4096 * 2, 12000);

    // Holds silence until the 60 ms cushion is buffered.
    ring.push(dc.data(), AudioRing::kResumeFrames - 1);
    ring.render(out.data(), 1024);
    assert(!ring.playing());
    for (auto v : out) assert(v == 0);

    // Resumes with a ramp, not a jump from 0 to 12000.
    ring.push(dc.data(), 1);
    ring.render(out.data(), 1024);
    assert(ring.playing());
    assert(max_jump(out, 0) <= 12000 / int(AudioRing::kFadeFrames) + 2);
    assert(out[2046] == 12000);

    // Runs dry near the end of a callback: the ramp to zero continues into the next callback,
    // so it is never shorter than kFadeFrames. One underrun is counted and playback holds.
    const int step = 12000 / int(AudioRing::kFadeFrames) + 2;
    const unsigned left = ring.fill();
    std::vector<std::int16_t> tail(2048 * 2), next(1024 * 2);
    ring.render(tail.data(), 2048);
    ring.render(next.data(), 1024);
    assert(left > 2048 - AudioRing::kFadeFrames && ring.underruns() == 1 && !ring.playing());
    tail.insert(tail.end(), next.begin(), next.end());
    assert(max_jump(tail, 12000) <= step && tail.back() == 0);

    // Overflow drops the excess instead of clearing what is buffered.
    for (int i = 0; i < 7; ++i) ring.push(dc.data(), 4096);
    assert(ring.fill() == AudioRing::kCapacityFrames && ring.dropped() == 7u * 4096 - AudioRing::kCapacityFrames);

    // Resumes with a ramp; then a clear request (menu) fades out and waits for a new cushion.
    ring.render(out.data(), 1024);
    assert(ring.playing() && max_jump(out, 0) <= step && out.back() == 12000);
    ring.request_clear();
    ring.render(out.data(), 1024);
    assert(ring.fill() == 0 && !ring.playing() && out.back() == 0);
    assert(max_jump(out, 12000) <= step);

    std::puts("PASS audio-ring: cushion, fade in/out, underrun hold, overflow drop, clear");
    return 0;
}
