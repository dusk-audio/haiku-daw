// Real Media Kit callback -> native-editor audio feed regression. These tests
// require the built LV2 fixture bundle, and skip only for a missing output
// device. No mock producer can prove that a MIDI track's rendered instrument
// reaches its insert editor, or that a later insert sees the preceding DSP.
#include "../src/engine/Engine.h"
#include "../src/plugin/FxAudioFeed.h"
#include "../src/plugin/Lv2Host.h"

#include <OS.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace daw;

static int gChecks = 0, gFails = 0;
#define CHECK(condition)                                                   \
    do { ++gChecks; if (!(condition)) { ++gFails;                          \
        std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);  \
    } } while (0)

namespace {

constexpr const char* kGain = "urn:haiku-daw:test:mono-gain";
constexpr const char* kStateful = "urn:haiku-daw:test:stateful";
constexpr const char* kMissing = "urn:haiku-daw:test:not-installed";
constexpr Frame kDuration = 96000 * 30;

EffectDesc Plugin(const char* uri, float gain) {
    EffectDesc d;
    d.type = EffectType::Lv2;
    d.pluginName = uri;
    d.params = {gain};
    return d;
}

uint64_t Identity(const char* uri) {
    return FxAudioIdentity(EffectType::Lv2, uri);
}

float Peak(const FxAudioBlock& b) {
    float peak = 0.0f;
    for (size_t i = 0; i < b.frames * 2; ++i)
        peak = std::max(peak, std::fabs(b.input[i]));
    return peak;
}

bool Scaled(const FxAudioBlock& before, const FxAudioBlock& after, float gain) {
    if (!before.frames || before.frames != after.frames) return false;
    for (size_t i = 0; i < before.frames * 2; ++i)
        if (!std::isfinite(before.input[i]) || !std::isfinite(after.input[i])
            || std::fabs(after.input[i] - before.input[i] * gain) > 0.000002f)
            return false;
    return true;
}

// All taps in one collection are bound while the player is stopped. Their
// first chunks belong to the same callback. Sequence counters survive rebinding
// independently, so compare deltas from that first chunk; a dropped chunk still
// advances its delta and cannot shift later audio into the wrong comparison.
class Collection {
public:
    using Blocks = std::array<FxAudioBlock, Engine::kWatchSlots>;

    template<class Predicate>
    bool Wait(Engine& e, const std::vector<int>& slots, Blocks& out,
              Predicate predicate, bigtime_t timeout = 2000000) {
        const bigtime_t deadline = system_time() + timeout;
        do {
            for (int slot : slots) {
                FxAudioBlock block;
                for (int n = 0; n < 32 && e.WatchedFxAudio(slot, block); ++n) {
                    if (!fFirst[slot]) fFirst[slot] = block.sequence;
                    fPending[slot][block.sequence - fFirst[slot]] = block;
                    while (fPending[slot].size() > 64)
                        fPending[slot].erase(fPending[slot].begin());
                }
            }
            auto& candidates = fPending[slots.front()];
            for (auto it = candidates.begin(); it != candidates.end();) {
                const uint64_t sequence = it->first;
                bool complete = true;
                for (int slot : slots) {
                    const auto found = fPending[slot].find(sequence);
                    if (found == fPending[slot].end()) { complete = false; break; }
                    out[slot] = found->second;
                }
                ++it;
                if (complete && predicate(out)) {
                    for (int slot : slots) {
                        auto& pending = fPending[slot];
                        pending.erase(pending.begin(), pending.upper_bound(sequence));
                    }
                    return true;
                }
            }
            snooze(10000);
        } while (system_time() < deadline);
        return false;
    }

private:
    std::array<uint64_t, Engine::kWatchSlots> fFirst{};
    std::array<std::map<uint64_t, FxAudioBlock>, Engine::kWatchSlots> fPending;
};

void CheckBlock(const FxAudioBlock& b, Engine& e, uint64_t epoch) {
    CHECK(b.epoch == epoch);
    CHECK(b.sequence > 0);
    CHECK(b.frames > 0 && b.frames <= FxAudioBlock::kFrames);
    CHECK(std::fabs(b.sampleRate - e.OutputRate()) < 0.01);
    CHECK(b.paramCount == 1);
    CHECK(Peak(b) > 0.001f);
    bool zeroKey = true;
    for (size_t i = 0; i < b.frames * 2; ++i)
        if (b.key[i] != 0.0f) zeroKey = false;
    CHECK(zeroKey); // No sidechain is assigned; never reuse another tap's key.
}

template<class Predicate>
bool WaitBlock(Engine& e, int slot, FxAudioBlock& out, Predicate predicate) {
    const bigtime_t deadline = system_time() + 2000000;
    do {
        for (int n = 0; n < 32 && e.WatchedFxAudio(slot, out); ++n)
            if (predicate(out)) return true;
        snooze(10000);
    } while (system_time() < deadline);
    return false;
}

bool NoAudio(Engine& e, int slot, bigtime_t duration = 150000) {
    const bigtime_t deadline = system_time() + duration;
    FxAudioBlock b;
    do {
        if (e.WatchedFxAudio(slot, b)) return false;
        snooze(10000);
    } while (system_time() < deadline);
    return true;
}

void Drain(Engine& e, int slot) {
    FxAudioBlock b;
    for (int n = 0; n < 32 && e.WatchedFxAudio(slot, b); ++n) {}
}

void BindPair(Engine& e, TrackId track, const char* first, const char* second,
              uint64_t epoch) {
    e.SetFxAudioWatch(0, track, false, 0, Identity(first), epoch);
    e.SetFxAudioWatch(1, track, false, 1, Identity(second), epoch + 1);
}

} // namespace

int main() {
    Lv2Host& host = Lv2Host::Instance();
    host.ScanAll();
    CHECK(host.Find(kGain) != nullptr);
    CHECK(host.Find(kStateful) != nullptr);
    CHECK(host.Find(kMissing) == nullptr);
    if (gFails) return 1; // A missing deterministic fixture is a failed test.

    Project p;
    p.sampleRate = 96000.0; // Feed must report the negotiated rate, not 48 kHz.
    Track t;
    t.id = p.NextTrackId();
    t.type = TrackType::Midi;
    t.name = "Synth with two LV2 inserts";
    t.instrument.synth.attack = 0.0f;
    t.instrument.synth.decay = 0.0f;
    t.instrument.synth.sustain = 1.0f;
    t.fx = {Plugin(kGain, 0.25f), Plugin(kStateful, 1.0f)};
    MidiClip clip;
    clip.id = p.NextClipId();
    clip.lengthFrames = kDuration;
    MidiNote note;
    note.pitch = 60;
    note.velocity = 100;
    note.lengthFrames = kDuration;
    clip.notes.push_back(note);
    t.midiClips.push_back(clip);
    CHECK(p.AddTrack(t));
    const TrackId track = t.id;
    // The missing model slot must not compress the runtime chain: an editor
    // opened on model index 2 still watches this stateful insert at index 2.
    p.masterFx = {Plugin(kGain, 0.5f), Plugin(kMissing, 1.0f),
                  Plugin(kStateful, 1.0f)};

    Engine e;
    e.SetBufferFrames(256);
    const status_t device = e.EnsurePlayer(p);
    if (device != B_OK) {
        std::printf("lv2_audio_feed_tests: SKIP -- output device unavailable (%ld)\n",
                    static_cast<long>(device));
        return 77;
    }
    CHECK(e.Load(p, 0, kDuration) == B_OK);
    if (e.LastLoadStatus() != B_OK) return 1;
    std::printf("lv2_audio_feed_tests: device rate %.0f Hz\n", e.OutputRate());

    FxAudioBlock single;
    CHECK(!e.WatchedFxAudio(-1, single));
    CHECK(!e.WatchedFxAudio(Engine::kWatchSlots, single));
    CHECK(!e.WatchedFxAudio(0, single));
    BindPair(e, track, kGain, kStateful, 100);
    e.SetFxAudioWatch(2, track, false, 0, Identity(kStateful), 102);
    e.SetFxAudioWatch(3, kInvalidTrackId, true, 2, Identity(kStateful), 103);
    e.Start();

    Collection playing;
    Collection::Blocks b{};
    CHECK(playing.Wait(e, {0, 1, 3}, b, [](const Collection::Blocks& audio) {
        return Peak(audio[0]) > 0.001f;
    }));
    CheckBlock(b[0], e, 100);
    CheckBlock(b[1], e, 101);
    CheckBlock(b[3], e, 103);
    CHECK(b[0].params[0] == 0.25f && !b[0].bypassed);
    CHECK(b[1].params[0] == 1.0f && !b[1].bypassed);
    CHECK(Scaled(b[0], b[1], 0.25f)); // Actual first insert processing, not a bus tap.
    CHECK(Scaled(b[1], b[3], 0.5f));  // Actual master FX before the model's slot 2.
    CHECK(NoAudio(e, 2));            // Wrong plugin identity never receives audio.

    CHECK(e.SyncFx(p)); // The missing master slot does not force a false rebuild.
    e.SetFxParamLive(kInvalidTrackId, true, 2, 0, 0.9f);
    CHECK(playing.Wait(e, {0, 1, 3}, b, [](const Collection::Blocks& audio) {
        return audio[3].paramCount == 1 && audio[3].params[0] == 0.9f;
    }));
    CHECK(Scaled(b[1], b[3], 0.5f));
    p.masterFx[2].params[0] = 0.9f;

    // Live edits ride on the very audio block the plugin processes. A parameter
    // snapshot from the model alone cannot satisfy this downstream comparison.
    e.SetFxParamLive(track, false, 0, 0, 0.5f);
    CHECK(playing.Wait(e, {0, 1}, b, [](const Collection::Blocks& audio) {
        return audio[0].params[0] == 0.5f && !audio[0].bypassed;
    }));
    CHECK(Scaled(b[0], b[1], 0.5f));
    p.FindTrack(track)->fx[0].params[0] = 0.5f;
    p.FindTrack(track)->fx[0].bypassed = true;
    CHECK(e.SyncFx(p));
    CHECK(playing.Wait(e, {0, 1}, b, [](const Collection::Blocks& audio) {
        return audio[0].bypassed && Peak(audio[0]) > 0.001f;
    }));
    CHECK(Scaled(b[0], b[1], 1.0f));

    // Rebuilding a chain with different plugins cannot feed a still-open old
    // editor the new insert at the same index. Allow an in-flight old callback
    // to retire, then reject every new block under the old identities.
    p.FindTrack(track)->fx = {Plugin(kStateful, 0.8f), Plugin(kGain, 0.75f)};
    const uint64_t builds = e.GraphsPublished();
    e.RequestLoad(p, 0, kDuration, Engine::LoadMode::InPlace);
    CHECK(e.WaitForLoad(2000000));
    CHECK(e.LastLoadStatus() == B_OK);
    CHECK(e.GraphsPublished() > builds);
    const bigtime_t settle = system_time() + 150000;
    do { Drain(e, 0); Drain(e, 1); snooze(10000); } while (system_time() < settle);
    CHECK(NoAudio(e, 0));
    CHECK(NoAudio(e, 1));

    e.Stop();
    BindPair(e, track, kStateful, kGain, 200);
    Collection rebound;
    e.Start();
    CHECK(rebound.Wait(e, {0, 1}, b, [](const Collection::Blocks& audio) {
        return Peak(audio[0]) > 0.001f;
    }));
    CheckBlock(b[0], e, 200);
    CheckBlock(b[1], e, 201);
    CHECK(b[0].params[0] == 0.8f && b[1].params[0] == 0.75f);
    CHECK(Scaled(b[0], b[1], 0.8f));

    // An editor on the same plugin survives graph replacement without caching
    // an instance pointer, and its audio/params come from the new graph.
    p.FindTrack(track)->fx[0].params[0] = 0.6f;
    e.RequestLoad(p, 0, kDuration, Engine::LoadMode::InPlace);
    CHECK(e.WaitForLoad(2000000));
    CHECK(e.LastLoadStatus() == B_OK);
    CHECK(rebound.Wait(e, {0, 1}, b, [](const Collection::Blocks& audio) {
        return audio[0].params[0] == 0.6f && Peak(audio[0]) > 0.001f;
    }));
    CHECK(Scaled(b[0], b[1], 0.6f));
    CHECK(b[0].epoch == 200 && b[1].epoch == 201);

    // Closing one editor stops its audio immediately, including queued blocks;
    // another open editor continues receiving the real callback's signal.
    e.SetFxWatch(1, kInvalidTrackId, false, -1);
    CHECK(NoAudio(e, 1));
    CHECK(WaitBlock(e, 0, single, [](const FxAudioBlock& audio) {
        return audio.epoch == 200 && Peak(audio) > 0.001f;
    }));
    e.SetFxWatch(0, kInvalidTrackId, false, -1);
    CHECK(NoAudio(e, 0));
    e.Stop();

    // Piano-roll audition while transport is stopped: no timeline notes and no
    // armed MIDI input. The selected track's live synth must still reach both
    // native insert editors through the monitor-only callback path.
    p.FindTrack(track)->midiClips.clear();
    p.FindTrack(track)->fx = {Plugin(kGain, 0.25f), Plugin(kStateful, 1.0f)};
    e.SetMonitorOnly(true);
    e.SetAuditionTrack(track);
    CHECK(e.Load(p, 0, kDuration) == B_OK);
    BindPair(e, track, kGain, kStateful, 300);
    Collection audition;
    const uint64_t notesBefore = e.AuditionNotesRendered();
    e.Start();
    const Frame stoppedPosition = e.Playhead();
    e.AuditionNote(64, 100, true);
    CHECK(audition.Wait(e, {0, 1}, b, [](const Collection::Blocks& audio) {
        return Peak(audio[0]) > 0.001f;
    }));
    CheckBlock(b[0], e, 300);
    CheckBlock(b[1], e, 301);
    CHECK(Scaled(b[0], b[1], 0.25f));
    CHECK(e.AuditionNotesRendered() > notesBefore);
    CHECK(e.Playhead() == stoppedPosition);
    e.AuditionNote(64, 0, false);
    e.SetFxWatch(0, kInvalidTrackId, false, -1);
    e.SetFxWatch(1, kInvalidTrackId, false, -1);
    e.SetFxWatch(2, kInvalidTrackId, false, -1);
    e.SetFxWatch(3, kInvalidTrackId, true, -1);
    e.Stop();

    std::printf("lv2_audio_feed_tests: %d checks, %d failures\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
