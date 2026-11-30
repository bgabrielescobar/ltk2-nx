// Audio output buffer between the guest's AX mixer (producer) and the SDL device callback
// (consumer), single producer / single consumer.
//
// 0.8.15: with SDL's queue, a slow frame let the queue run dry between two AX blocks; SDL then
// cut to silence mid-waveform and the next block started mid-waveform again: audible pops.
// Bursts after a stall were cleared above 250 ms (another cut). Here the consumer ramps the last
// sample down to zero when it runs out, holds silence until kResumeFrames are buffered, then
// ramps back in. The producer steers the fill toward a target with a small resampling change.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fb {
class AudioRing {
public:
    static constexpr unsigned kRate = 48000;
    static constexpr unsigned kCapacityFrames = kRate / 2;          // 500 ms
    static constexpr unsigned kResumeFrames = kRate * 60 / 1000;    // 60 ms before playing again
    static constexpr unsigned kFadeFrames = kRate * 5 / 1000;       // 5 ms ramps

    // Producer. Frames that do not fit are dropped (counted).
    void push(const std::int16_t* lr, unsigned frames) {
        const std::uint64_t head = head_.load(std::memory_order_relaxed);
        const std::uint64_t tail = tail_.load(std::memory_order_acquire);
        const unsigned room = kCapacityFrames - unsigned(head - tail);
        if (frames > room) { dropped_.fetch_add(frames - room, std::memory_order_relaxed); frames = room; }
        for (unsigned i = 0; i < frames; ++i) {
            const unsigned at = unsigned((head + i) % kCapacityFrames) * 2;
            data_[at] = lr[i * 2]; data_[at + 1] = lr[i * 2 + 1];
        }
        head_.store(head + frames, std::memory_order_release);
    }
    // Either thread: buffered frames.
    unsigned fill() const {
        return unsigned(head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire));
    }
    // Any thread: the consumer discards what is buffered and waits for a new cushion.
    void request_clear() { clear_.store(true, std::memory_order_release); }

    // Consumer (device callback): fills out with frames stereo frames.
    void render(std::int16_t* out, unsigned frames) {
        std::uint64_t tail = tail_.load(std::memory_order_relaxed);
        std::uint64_t head = head_.load(std::memory_order_acquire);
        if (clear_.exchange(false, std::memory_order_acq_rel)) {
            tail = head; holding_ = true;
            if (!fade_left_) start_fade();
            emit_fade(out, frames, 0);
            tail_.store(tail, std::memory_order_release);
            return;
        }
        unsigned done = 0;
        if (holding_) {
            // The fade begun when the buffer ran dry continues across callbacks.
            if (head - tail < kResumeFrames || fade_left_) { emit_fade(out, frames, 0); return; }
            holding_ = false; fade_in_ = kFadeFrames; ++resumes_;
        }
        const unsigned available = unsigned(std::min<std::uint64_t>(head - tail, frames));
        for (; done < available; ++done) {
            const unsigned at = unsigned((tail + done) % kCapacityFrames) * 2;
            float gain = 1.0f;
            if (fade_in_) { gain = 1.0f - float(fade_in_) / float(kFadeFrames); --fade_in_; }
            last_[0] = std::int16_t(std::lround(data_[at] * gain));
            last_[1] = std::int16_t(std::lround(data_[at + 1] * gain));
            out[done * 2] = last_[0]; out[done * 2 + 1] = last_[1];
        }
        tail += available;
        tail_.store(tail, std::memory_order_release);
        if (done < frames) {
            // Ran dry: ramp from the last sample to zero instead of cutting, then hold.
            holding_ = true;
            underruns_.fetch_add(1, std::memory_order_relaxed);
            start_fade();
            emit_fade(out, frames, done);
        }
    }

    bool playing() const { return !holding_; }
    std::uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    std::uint64_t dropped() const { return dropped_.load(std::memory_order_relaxed); }
    std::uint64_t resumes() const { return resumes_; }

private:
    // A kFadeFrames ramp from the last sample played down to zero, then silence.
    void start_fade() { fade_from_[0] = last_[0]; fade_from_[1] = last_[1]; fade_left_ = kFadeFrames; last_[0] = last_[1] = 0; }
    void emit_fade(std::int16_t* out, unsigned frames, unsigned from) {
        for (unsigned i = from; i < frames; ++i) {
            float gain = 0.0f;
            if (fade_left_) { --fade_left_; gain = float(fade_left_) / float(kFadeFrames); }
            out[i * 2] = std::int16_t(std::lround(fade_from_[0] * gain));
            out[i * 2 + 1] = std::int16_t(std::lround(fade_from_[1] * gain));
        }
    }
    std::vector<std::int16_t> data_ = std::vector<std::int16_t>(kCapacityFrames * 2);
    std::atomic<std::uint64_t> head_{0}, tail_{0};
    std::atomic<bool> clear_{false};
    std::atomic<std::uint64_t> underruns_{0}, dropped_{0};
    // Written by the consumer only (holding_ is also read for the log).
    std::atomic<bool> holding_{true};
    unsigned fade_in_ = 0, fade_left_ = 0;
    std::int16_t last_[2] = {0, 0}, fade_from_[2] = {0, 0};
    std::uint64_t resumes_ = 0;
};
} // namespace fb
