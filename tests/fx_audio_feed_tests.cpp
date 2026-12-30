// Kit-free regression tests for live insert audio delivered to LV2 editors.
// Build: g++ -std=c++17 -O2 -pthread -Isrc tests/fx_audio_feed_tests.cpp -o /tmp/fx_audio_feed_tests
// Run: /tmp/fx_audio_feed_tests
#include "../src/plugin/FxAudioFeed.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                       \
    do { ++g_checks; if (!(cond)) { ++g_fails;                            \
        std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); }   \
    } while (0)

using namespace daw;

namespace {

constexpr TrackId kTrack = 7;
constexpr int kFx = 2;
constexpr uint64_t kIdentity = 123;

void RepresentativeChannel() {
    // Equal and opposite channels are audible. Selecting the left on a tie
    // must preserve those samples, rather than cancelling them in a mono sum.
    const float antiphase[] = {-0.4f, 0.4f, 0.4f, -0.4f,
                              -0.4f, 0.4f, 0.4f, -0.4f};
    const int selected = FxAudioRepresentativeChannel(antiphase, 4);
    CHECK(selected == 0);
    const float expected[] = {-0.4f, 0.4f, -0.4f, 0.4f};
    for (size_t i = 0; i < 4; ++i)
        CHECK(antiphase[i * 2 + selected] == expected[i]);

    const float rightOnly[] = {0.0f, -0.2f, 0.0f, 0.8f, 0.0f, -0.5f};
    const int right = FxAudioRepresentativeChannel(rightOnly, 3);
    CHECK(right == 1);
    CHECK(rightOnly[right] == -0.2f);
    CHECK(rightOnly[2 + right] == 0.8f);
    CHECK(rightOnly[4 + right] == -0.5f);

    // Compare absolute peaks across the entire block, not first samples,
    // signed maxima or channel RMS. The large negative left sample wins.
    const float leftDominant[] = {0.0f, 0.4f, -0.7f, 0.4f, 0.0f, 0.4f};
    CHECK(FxAudioRepresentativeChannel(leftDominant, 3) == 0);
    CHECK(FxAudioRepresentativeChannel(leftDominant, 1) == 1);
    const float silence[] = {0.0f, 0.0f, 0.0f, 0.0f};
    CHECK(FxAudioRepresentativeChannel(silence, 2) == 0);
    CHECK(FxAudioRepresentativeChannel(antiphase, 0) == 0);
    CHECK(FxAudioRepresentativeChannel(nullptr, 0) == 0);
    CHECK(FxAudioRepresentativeChannel(nullptr, 17) == 0);
}

bool Capture(FxAudioWatch& watch, const std::vector<float>& audio,
             const float* key = nullptr, const float* params = nullptr,
             int count = 0, bool bypass = false) {
    return watch.Capture(kTrack, false, kFx, kIdentity, audio.data(), key,
                         audio.size() / 2, 96000.0, bypass, params, count);
}

void QueueCapacityAndWrap() {
    // The queue object must stay small enough to embed several watches in an
    // engine: its packet storage belongs on the heap, never its owner's stack.
    CHECK(sizeof(FxAudioQueue) < 1024);
    CHECK(sizeof(FxAudioWatch) < 2048);
    FxAudioQueue queue;
    FxAudioBlock input, output;
    CHECK(!queue.Pop(output));
    for (size_t cycle = 0; cycle < 12; ++cycle) {
        for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i) {
            input.sequence = cycle * FxAudioQueue::kCapacity + i;
            input.frames = 1;
            input.input[0] = static_cast<float>(input.sequence);
            CHECK(queue.CanPush());
            CHECK(queue.Push(input));
        }
        CHECK(!queue.CanPush());
        CHECK(!queue.Push(input));
        for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i) {
            CHECK(queue.Pop(output));
            CHECK(output.sequence == cycle * FxAudioQueue::kCapacity + i);
            CHECK(output.input[0] == static_cast<float>(output.sequence));
        }
        CHECK(!queue.Pop(output));
    }
    CHECK(queue.Push(input));
    queue.ClearConsumer();
    CHECK(!queue.Pop(output));
    CHECK(queue.CanPush());
    CHECK(queue.Push(input));
    CHECK(queue.Pop(output));
}

void AudioAndControls() {
    FxAudioWatch watch;
    watch.Configure(kTrack, false, kFx, kIdentity, 9);
    const size_t frames = FxAudioBlock::kFrames * 2 + 37;
    std::vector<float> audio(frames * 2), key(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        audio[i * 2] = static_cast<float>(i) / 4096.0f;
        audio[i * 2 + 1] = -audio[i * 2];
        key[i * 2] = 0.5f + audio[i * 2];
        key[i * 2 + 1] = -key[i * 2];
    }
    const float params[] = {23.0f, -1.5f, 0.75f};
    CHECK(Capture(watch, audio, key.data(), params, 3, true));
    FxAudioBlock block;
    size_t offset = 0;
    uint64_t expectedSequence = 1;
    while (watch.Pop(block)) {
        CHECK(block.epoch == 9);
        CHECK(block.sequence == expectedSequence++);
        CHECK(block.sampleRate == 96000.0);
        CHECK(block.frames == std::min(frames - offset, FxAudioBlock::kFrames));
        CHECK(block.paramCount == 3);
        CHECK(block.bypassed);
        bool matches = true;
        for (size_t i = 0; i < block.frames * 2; ++i) {
            matches = matches && block.input[i] == audio[offset * 2 + i];
            matches = matches && block.key[i] == key[offset * 2 + i];
        }
        CHECK(matches);
        bool tailIsZero = true;
        for (size_t i = block.frames * 2; i < FxAudioBlock::kFrames * 2; ++i)
            tailIsZero = tailIsZero && block.input[i] == 0.0f && block.key[i] == 0.0f;
        CHECK(tailIsZero);
        CHECK(block.params[0] == params[0] && block.params[1] == params[1]
              && block.params[2] == params[2]);
        CHECK(block.params[3] == 0.0f && block.params[FxAudioBlock::kParams - 1] == 0.0f);
        offset += block.frames;
    }
    CHECK(offset == frames);
    CHECK(expectedSequence == 4);

    // Reusing the producer's scratch must clear a previous sidechain, control
    // frame and long packet's tail when the new packet supplies none of them.
    const std::vector<float> small{0.1f, -0.2f, 0.3f, -0.4f};
    CHECK(Capture(watch, small));
    CHECK(watch.Pop(block));
    CHECK(block.frames == 2 && block.paramCount == 0 && !block.bypassed);
    bool cleared = true;
    for (float value : block.key) cleared = cleared && value == 0.0f;
    for (float value : block.params) cleared = cleared && value == 0.0f;
    for (size_t i = small.size(); i < FxAudioBlock::kFrames * 2; ++i)
        cleared = cleared && block.input[i] == 0.0f;
    CHECK(cleared);

    std::vector<float> manyParams(FxAudioBlock::kParams + 7);
    for (size_t i = 0; i < manyParams.size(); ++i) manyParams[i] = static_cast<float>(i);
    CHECK(Capture(watch, small, nullptr, manyParams.data(), static_cast<int>(manyParams.size())));
    CHECK(watch.Pop(block));
    CHECK(block.paramCount == FxAudioBlock::kParams);
    CHECK(block.params[FxAudioBlock::kParams - 1] == manyParams[FxAudioBlock::kParams - 1]);
    CHECK(Capture(watch, small, nullptr, params, -3));
    CHECK(watch.Pop(block));
    CHECK(block.paramCount == 0 && block.params[0] == 0.0f);
    CHECK(Capture(watch, small, nullptr, nullptr, 3));
    CHECK(watch.Pop(block));
    CHECK(block.paramCount == 0);
}

void FullFeedDropsAndRecovers() {
    FxAudioWatch watch;
    watch.Configure(kTrack, false, kFx, kIdentity, 1);
    const std::vector<float> one{1.0f, -1.0f};
    for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i)
        CHECK(Capture(watch, one));

    // A full queue must return before touching audio beyond this two-sample
    // pointer. This deliberately enormous block also proves dropping remaining
    // chunks is O(1), rather than spending the callback in a drop loop.
    const size_t droppedFrames = (static_cast<size_t>(1) << 30) + 11;
    const auto start = std::chrono::steady_clock::now();
    CHECK(!watch.Capture(kTrack, false, kFx, kIdentity, one.data(), nullptr,
                         droppedFrames, 48000.0, false, nullptr, 0));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(elapsed < std::chrono::seconds(1));

    FxAudioBlock block;
    for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i) {
        CHECK(watch.Pop(block));
        CHECK(block.sequence == i + 1);
    }
    CHECK(!watch.Pop(block));
    CHECK(Capture(watch, one));
    CHECK(watch.Pop(block));
    const uint64_t droppedChunks = (droppedFrames - 1) / FxAudioBlock::kFrames + 1;
    CHECK(block.sequence == FxAudioQueue::kCapacity + droppedChunks + 1);

    // A call with room for only one of its three chunks publishes that first
    // chunk, returns true, and leaves a detectable gap before the next call.
    for (size_t i = 0; i < FxAudioQueue::kCapacity - 1; ++i) CHECK(Capture(watch, one));
    std::vector<float> three(FxAudioBlock::kFrames * 2 * 3, 0.25f);
    CHECK(Capture(watch, three));
    uint64_t last = 0;
    for (size_t i = 0; i < FxAudioQueue::kCapacity; ++i) {
        CHECK(watch.Pop(block));
        last = block.sequence;
    }
    CHECK(block.frames == FxAudioBlock::kFrames && block.input[0] == 0.25f);
    CHECK(Capture(watch, one));
    CHECK(watch.Pop(block));
    CHECK(block.sequence == last + 3);
}

void BindingAndStop() {
    FxAudioWatch watch;
    const std::vector<float> one{0.5f, -0.5f};
    FxAudioBlock block;
    CHECK(!Capture(watch, one));
    watch.Configure(kTrack, false, kFx, kIdentity, 10);
    auto wrong = [&](TrackId track, bool master, int fx, uint64_t identity) {
        return watch.Capture(track, master, fx, identity, one.data(), nullptr,
                             1, 48000.0, false, nullptr, 0);
    };
    CHECK(!wrong(kTrack + 1, false, kFx, kIdentity));
    CHECK(!wrong(kTrack, true, kFx, kIdentity));
    CHECK(!wrong(kTrack, false, kFx + 1, kIdentity));
    CHECK(!wrong(kTrack, false, kFx, kIdentity + 1));
    CHECK(!watch.Capture(kTrack, false, kFx, kIdentity, nullptr, nullptr,
                          1, 48000.0, false, nullptr, 0));
    CHECK(!watch.Capture(kTrack, false, kFx, kIdentity, one.data(), nullptr,
                          0, 48000.0, false, nullptr, 0));
    CHECK(!watch.Pop(block));
    CHECK(Capture(watch, one));
    CHECK(watch.Pop(block));
    CHECK(block.sequence == 1);

    CHECK(Capture(watch, one));
    watch.Stop();
    CHECK(!watch.Pop(block));
    CHECK(!Capture(watch, one));
    watch.Configure(kTrack, false, kFx, kIdentity, 11);
    CHECK(Capture(watch, one));
    CHECK(watch.Pop(block));
    CHECK(block.epoch == 11 && block.sequence == 3);

    // Reusing the index for a different plugin must reject the old identity
    // and clear old packets, while preserving producer sequence monotonicity.
    CHECK(Capture(watch, one));
    watch.Configure(kTrack, false, kFx, kIdentity + 1, 12);
    CHECK(!watch.Pop(block));
    CHECK(!Capture(watch, one));
    CHECK(wrong(kTrack, false, kFx, kIdentity + 1));
    CHECK(watch.Pop(block));
    CHECK(block.epoch == 12 && block.sequence == 5);

    watch.Configure(kInvalidTrackId, true, 0, kIdentity, 13);
    CHECK(wrong(kInvalidTrackId, true, 0, kIdentity));
    CHECK(watch.Pop(block));
    CHECK(block.epoch == 13);
    watch.Configure(kTrack, false, kFx, kIdentity, 0);
    CHECK(!Capture(watch, one));
    CHECK(!watch.Pop(block));

    const auto existing = (static_cast<uint64_t>(static_cast<int>(EffectType::Lv2))
                          * 1099511628211ull)
        ^ (static_cast<uint64_t>(std::hash<std::string>{}("urn:example:eq"))
           + 0x9e3779b97f4a7c15ull);
    CHECK(FxAudioIdentity(EffectType::Lv2, "urn:example:eq") == existing);
    CHECK(FxAudioIdentity(EffectType::Plugin, "urn:example:eq") != existing);
}

void ConcurrentRebinding() {
    struct Target {
        TrackId track;
        bool master;
        int fx;
        uint64_t identity;
        float tag;
        double rate;
    };
    // Include an identical track/index with a different plugin identity, as
    // well as a different track and master. Accepting any mixed tuple can
    // therefore deliver a known wrong audio/control tag to the new binding.
    const Target targets[] = {
        {7, false, 2, 1001, 10.0f, 44100.0},
        {7, false, 2, 1002, 20.0f, 48000.0},
        {8, false, 3, 1003, 30.0f, 88200.0},
        {0, true, 0, 1004, 40.0f, 96000.0},
    };
    float audio[4][FxAudioBlock::kFrames * 2];
    float key[4][FxAudioBlock::kFrames * 2];
    for (size_t t = 0; t < 4; ++t) {
        for (size_t i = 0; i < FxAudioBlock::kFrames; ++i) {
            audio[t][i * 2] = targets[t].tag + static_cast<float>(i) / 4096.0f;
            audio[t][i * 2 + 1] = -audio[t][i * 2];
            key[t][i * 2] = audio[t][i * 2] + 0.5f;
            key[t][i * 2 + 1] = -key[t][i * 2];
        }
    }
    FxAudioWatch watch;
    std::atomic<bool> running{true};
    std::atomic<uint64_t> attempts{0};
    std::thread producer([&] {
        while (running.load(std::memory_order_relaxed)) {
            for (size_t t = 0; t < 4; ++t) {
                const Target& target = targets[t];
                const float params[] = {target.tag, -target.tag};
                watch.Capture(target.track, target.master, target.fx,
                              target.identity, audio[t], key[t],
                              FxAudioBlock::kFrames, target.rate, target.master,
                              params, 2);
            }
            attempts.fetch_add(1, std::memory_order_relaxed);
        }
    });

    FxAudioBlock block;
    uint64_t lastSequence = 0;
    size_t received = 0;
    bool faithful = true;
    bool timedOut = false;
    for (uint64_t epoch = 1; epoch <= 1000; ++epoch) {
        const size_t t = static_cast<size_t>((epoch - 1) % 4);
        const Target& target = targets[t];
        watch.Configure(target.track, target.master, target.fx, target.identity, epoch);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!watch.Pop(block)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true;
                break;
            }
            std::this_thread::yield();
        }
        if (timedOut) break;
        ++received;
        faithful = faithful && block.epoch == epoch && block.sequence > lastSequence
            && block.sampleRate == target.rate && block.bypassed == target.master
            && block.frames == FxAudioBlock::kFrames && block.paramCount == 2
            && block.params[0] == target.tag && block.params[1] == -target.tag;
        for (size_t i = 0; i < FxAudioBlock::kFrames * 2; ++i)
            faithful = faithful && block.input[i] == audio[t][i] && block.key[i] == key[t][i];
        lastSequence = block.sequence;
        // Stop races an active producer too; no packet should leak through a
        // stopped watch, even if it committed after ClearConsumer's snapshot.
        if (epoch % 7 == 0) {
            watch.Stop();
            faithful = faithful && !watch.Pop(block);
        }
    }
    running.store(false, std::memory_order_relaxed);
    producer.join();
    CHECK(!timedOut);
    CHECK(received == 1000);
    CHECK(faithful);
    CHECK(attempts.load(std::memory_order_relaxed) > 0);
    watch.Stop();
    CHECK(!watch.Pop(block));
}

} // namespace

int main() {
    RepresentativeChannel();
    QueueCapacityAndWrap();
    AudioAndControls();
    FullFeedDropsAndRecovers();
    BindingAndStop();
    ConcurrentRebinding();
    std::printf("fx_audio_feed_tests: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
