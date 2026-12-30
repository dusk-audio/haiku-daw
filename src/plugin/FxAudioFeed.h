// Bounded audio feed from the real-time insert chain to a native editor's
// private DSP instance. One audio producer, one UI consumer. Construction is
// the only allocation; a full feed drops audio rather than delaying playback.
#pragma once

#include "../model/Effect.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <type_traits>

namespace daw {

// Keep the engine and editor's existing insert identity calculation identical.
inline uint64_t FxAudioIdentity(EffectType type, const std::string& pluginName) {
    return (static_cast<uint64_t>(static_cast<int>(type)) * 1099511628211ull)
        ^ (static_cast<uint64_t>(std::hash<std::string>{}(pluginName))
           + 0x9e3779b97f4a7c15ull);
}

// A mono editor represents one of the engine's two mono DSP instances. Use
// the channel with the larger peak, preserving its real samples and polarity:
// averaging channels could hide antiphase audio or a signal only on the right.
inline int FxAudioRepresentativeChannel(const float* stereo, size_t frames) noexcept {
    if (!stereo || frames == 0) return 0;
    float leftPeak = 0.0f, rightPeak = 0.0f;
    for (size_t i = 0; i < frames; ++i) {
        leftPeak = std::max(leftPeak, std::fabs(stereo[i * 2]));
        rightPeak = std::max(rightPeak, std::fabs(stereo[i * 2 + 1]));
    }
    return rightPeak > leftPeak ? 1 : 0;
}

struct FxAudioBlock {
    static constexpr size_t kFrames = 1024;
    static constexpr size_t kParams = 64;

    uint64_t epoch = 0;
    uint64_t sequence = 0;
    double sampleRate = 0.0;
    uint32_t frames = 0;
    uint32_t paramCount = 0;
    bool bypassed = false;
    float input[kFrames * 2]{};
    float key[kFrames * 2]{};
    float params[kParams]{};
};

static_assert(std::is_trivially_copyable<FxAudioBlock>::value,
              "Audio packets must be copied without invoking user code");
static_assert(std::atomic<size_t>::is_always_lock_free,
              "Audio queue indices must be lock-free");
static_assert(std::atomic<uint64_t>::is_always_lock_free,
              "Audio watch identities and epochs must be lock-free");
static_assert(std::atomic<int>::is_always_lock_free,
              "Audio watch insert indices must be lock-free");
static_assert(std::atomic<bool>::is_always_lock_free,
              "Audio watch master flags must be lock-free");

class FxAudioQueue {
public:
    static constexpr size_t kCapacity = 16;

    FxAudioQueue() : fBlocks(new FxAudioBlock[kCapacity]) {}

    // Producer only. Checking capacity before copying is useful for captures
    // because preparing an audio packet costs more than this index check.
    bool CanPush() const {
        const size_t write = fWrite.load(std::memory_order_relaxed);
        return write - fRead.load(std::memory_order_acquire) < kCapacity;
    }

    bool Push(const FxAudioBlock& block) {
        const size_t write = fWrite.load(std::memory_order_relaxed);
        if (write - fRead.load(std::memory_order_acquire) >= kCapacity)
            return false;
        std::memcpy(&fBlocks[write % kCapacity], &block, sizeof(block));
        fWrite.store(write + 1, std::memory_order_release);
        return true;
    }

    // Consumer only. The read index advances after the packet copy, so the
    // producer cannot reuse its storage while it is still being read.
    bool Pop(FxAudioBlock& block) {
        const size_t read = fRead.load(std::memory_order_relaxed);
        if (read == fWrite.load(std::memory_order_acquire)) return false;
        std::memcpy(&block, &fBlocks[read % kCapacity], sizeof(block));
        fRead.store(read + 1, std::memory_order_release);
        return true;
    }

    // Consumer only, including while the producer is active. Never reset the
    // producer's index: a capture already underway may still publish afterward.
    void ClearConsumer() {
        fRead.store(fWrite.load(std::memory_order_acquire),
                    std::memory_order_release);
    }

private:
    std::unique_ptr<FxAudioBlock[]> fBlocks;
    alignas(64) std::atomic<size_t> fRead{0};
    alignas(64) std::atomic<size_t> fWrite{0};
};

class FxAudioWatch {
public:
    FxAudioWatch() : fCapture(new FxAudioBlock) {}

    // Consumer only. Each binding needs a unique nonzero epoch, even when an
    // insert or watch slot is reused. An epoch of zero disables the watch.
    void Configure(TrackId track, bool master, int fx, uint64_t identity,
                   uint64_t epoch) {
        fEpoch.store(0, std::memory_order_release);
        fQueue.ClearConsumer();
        // Release/acquire on each field is intentional: if the producer sees
        // ANY new field, the preceding epoch-zero store happens before its
        // final epoch check. It cannot accept a mixed tuple under an old epoch.
        fTrack.store(track, std::memory_order_release);
        fMaster.store(master, std::memory_order_release);
        fFx.store(fx, std::memory_order_release);
        fIdentity.store(identity, std::memory_order_release);
        fEpoch.store(epoch, std::memory_order_release);
    }

    void Stop() {
        fEpoch.store(0, std::memory_order_release);
        fQueue.ClearConsumer();
    }

    // Producer-side fast path: do not read plugin controls for an unwatched
    // insert. Capture rechecks this binding before publishing its copy.
    bool Matches(TrackId track, bool master, int fx, uint64_t identity) const {
        const uint64_t epoch = fEpoch.load(std::memory_order_acquire);
        return epoch != 0 && fTrack.load(std::memory_order_acquire) == track
            && fMaster.load(std::memory_order_acquire) == master
            && fFx.load(std::memory_order_acquire) == fx
            && fIdentity.load(std::memory_order_acquire) == identity
            && fEpoch.load(std::memory_order_acquire) == epoch;
    }

    // Producer only. Return true if at least one packet was published. Sample
    // sequence numbers count matching chunks that are dropped too, so the
    // editor can detect discontinuities and reset its analysis history.
    bool Capture(TrackId track, bool master, int fx, uint64_t identity,
                 const float* stereo, const float* key, size_t frames,
                 double sampleRate, bool bypassed, const float* params,
                 int nParams) {
        const uint64_t epoch = fEpoch.load(std::memory_order_acquire);
        if (epoch == 0 || frames == 0 || !stereo) return false;
        if (fTrack.load(std::memory_order_acquire) != track
            || fMaster.load(std::memory_order_acquire) != master
            || fFx.load(std::memory_order_acquire) != fx
            || fIdentity.load(std::memory_order_acquire) != identity
            || fEpoch.load(std::memory_order_acquire) != epoch)
            return false;

        const size_t count = params && nParams > 0
            ? std::min(static_cast<size_t>(nParams), FxAudioBlock::kParams) : 0;
        bool published = false;
        for (size_t offset = 0; offset < frames;) {
            const size_t remaining = frames - offset;
            const size_t chunk = std::min(remaining, FxAudioBlock::kFrames);
            const uint64_t sequence = ++fSequence;
            if (!fQueue.CanPush()) {
                // Drop the rest in O(1), including their sequence numbers.
                fSequence += (remaining - 1) / FxAudioBlock::kFrames;
                return published;
            }
            if (fEpoch.load(std::memory_order_acquire) != epoch)
                return published;

            FxAudioBlock& block = *fCapture;
            block.epoch = epoch;
            block.sequence = sequence;
            block.sampleRate = sampleRate;
            block.frames = static_cast<uint32_t>(chunk);
            block.paramCount = static_cast<uint32_t>(count);
            block.bypassed = bypassed;
            const size_t samples = chunk * 2;
            std::memcpy(block.input, stereo + offset * 2,
                        samples * sizeof(float));
            std::fill(block.input + samples,
                      block.input + FxAudioBlock::kFrames * 2, 0.0f);
            if (key) {
                std::memcpy(block.key, key + offset * 2,
                            samples * sizeof(float));
                std::fill(block.key + samples,
                          block.key + FxAudioBlock::kFrames * 2, 0.0f);
            } else {
                std::fill(block.key, block.key + FxAudioBlock::kFrames * 2,
                          0.0f);
            }
            if (count) std::memcpy(block.params, params, count * sizeof(float));
            std::fill(block.params + count,
                      block.params + FxAudioBlock::kParams, 0.0f);

            // A rebind during the copy must not label old audio with the new
            // epoch. A rebind immediately after this check may still let this
            // OLD-epoch packet commit; Pop rejects it without touching new DSP.
            if (fEpoch.load(std::memory_order_acquire) != epoch)
                return published;
            published = fQueue.Push(block) || published;
            offset += chunk;
        }
        return published;
    }

    // Consumer only. Bound stale-packet work even if the producer keeps filling
    // the queue. The caller can try again on its next UI tick.
    bool Pop(FxAudioBlock& block) {
        const uint64_t epoch = fEpoch.load(std::memory_order_acquire);
        for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i) {
            if (!fQueue.Pop(block)) return false;
            if (epoch != 0 && block.epoch == epoch) return true;
        }
        return false;
    }

private:
    FxAudioQueue fQueue;
    std::unique_ptr<FxAudioBlock> fCapture; // producer's scratch, allocated off RT
    uint64_t fSequence = 0;                // producer only; survives rebinding
    std::atomic<TrackId> fTrack{kInvalidTrackId};
    std::atomic<bool> fMaster{false};
    std::atomic<int> fFx{-1};
    std::atomic<uint64_t> fIdentity{0};
    std::atomic<uint64_t> fEpoch{0};
};

} // namespace daw
