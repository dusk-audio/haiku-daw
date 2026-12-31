// Host tests for MIDI learn (spec 63): the kit-free binding model, the 0..127
// -> parameter mapping, the learn session, the snapshot change gate, and the
// undo exactness of SetMidiLearnCommand.
//
// Build/run:
//   g++ -std=c++17 -Isrc tests/midilearn_tests.cpp src/model/MidiLearn.cpp \
//       -o /tmp/ml && /tmp/ml
#include "../src/model/MidiLearn.h"
#include "../src/model/Project.h"
#include "../src/model/Commands.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                       \
    do { ++g_checks; if (!(cond)) { ++g_fails;                            \
        std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); }   \
    } while (0)

using namespace daw;

static bool Near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

static MidiBinding Target(MidiTarget kind, TrackId track = kInvalidTrackId,
                          int fx = 0, int slot = 0) {
    MidiBinding b;
    b.target = kind;
    b.track = track;
    b.fxIndex = fx;
    b.slot = slot;
    return b;
}

static MidiBinding Bound(MidiTarget kind, TrackId track, int ch, int cc,
                         int fx = 0, int slot = 0) {
    MidiBinding b = Target(kind, track, fx, slot);
    b.channel = ch;
    b.cc = cc;
    return b;
}

int main() {
    // --- ApplyCc: endpoints, midpoint, clamping, stored range --------------
    {
        MidiBinding b = Bound(MidiTarget::TrackPan, 1, 0, 7);
        CHECK(Near(ApplyCc(b, 0, -1.0f, 1.0f), -1.0f));
        CHECK(Near(ApplyCc(b, 127, -1.0f, 1.0f), 1.0f));
        CHECK(Near(ApplyCc(b, 64, -1.0f, 1.0f), -1.0f + 2.0f * 64.0f / 127.0f));
        CHECK(Near(ApplyCc(b, -5, 0.0f, 1.0f), 0.0f));        // clamp low
        CHECK(Near(ApplyCc(b, 999, 0.0f, 1.0f), 1.0f));       // clamp high

        // The binding's own range (a later limited-range UI) wins over lo/hi.
        MidiBinding lim = b;
        lim.minValue = 100.0f;
        lim.maxValue = 200.0f;
        CHECK(lim.HasRange());
        CHECK(Near(ApplyCc(lim, 0, 0.0f, 1.0f), 100.0f));
        CHECK(Near(ApplyCc(lim, 127, 0.0f, 1.0f), 200.0f));
        CHECK(Near(ApplyCc(lim, 64, 0.0f, 1.0f), 100.0f + 100.0f * 64.0f / 127.0f));
    }

    // --- match by channel and any-channel ---------------------------------
    {
        MidiBinding any = Bound(MidiTarget::TrackGain, 1, kMidiLearnAnyChannel, 7);
        CHECK(MidiBindingMatches(any, 0, 7));
        CHECK(MidiBindingMatches(any, 15, 7));
        CHECK(!MidiBindingMatches(any, 3, 8));    // wrong CC

        MidiBinding ch2 = Bound(MidiTarget::TrackGain, 1, 2, 7);
        CHECK(MidiBindingMatches(ch2, 2, 7));
        CHECK(!MidiBindingMatches(ch2, 3, 7));    // wrong channel
        CHECK(!MidiBindingMatches(ch2, 2, 6));    // wrong CC
    }

    // --- list rules: same-target replacement, one CC many targets ----------
    {
        std::vector<MidiBinding> list;
        CHECK(UpsertMidiBinding(list, Bound(MidiTarget::TrackGain, 1, 0, 7)));
        CHECK(list.size() == 1);
        // A new CC on the same target replaces the old binding.
        CHECK(UpsertMidiBinding(list, Bound(MidiTarget::TrackGain, 1, 1, 20)));
        CHECK(list.size() == 1);
        CHECK(list[0].cc == 20 && list[0].channel == 1);

        // One CC may drive several targets.
        CHECK(UpsertMidiBinding(list, Bound(MidiTarget::TrackPan, 1, 1, 20)));
        CHECK(UpsertMidiBinding(list, Bound(MidiTarget::MasterGain,
                                            kInvalidTrackId, 1, 20)));
        CHECK(UpsertMidiBinding(list, Bound(MidiTarget::FxParam, 1, 1, 20, 0, 2)));
        CHECK(list.size() == 4);
        int hits = 0;
        for (const MidiBinding& b : list)
            if (MidiBindingMatches(b, 1, 20)) hits++;
        CHECK(hits == 4);
        // A CC with no binding matches nothing.
        for (const MidiBinding& b : list)
            CHECK(!MidiBindingMatches(b, 1, 21));

        // Forgetting one target leaves the others alone.
        CHECK(RemoveMidiBinding(list, Target(MidiTarget::TrackPan, 1)));
        CHECK(list.size() == 3);
        CHECK(FindMidiBinding(list, Target(MidiTarget::TrackPan, 1)) == nullptr);
        CHECK(FindMidiBinding(list, Target(MidiTarget::TrackGain, 1)) != nullptr);

        // Invalid selectors / targets are refused, not clamped into bindings.
        MidiBinding badCc = Bound(MidiTarget::TrackGain, 1, 0, 999);
        CHECK(!UpsertMidiBinding(list, badCc));
        MidiBinding badCh = Bound(MidiTarget::TrackGain, 1, 99, 7);
        CHECK(!UpsertMidiBinding(list, badCh));
        MidiBinding badTrack = Bound(MidiTarget::TrackGain, kInvalidTrackId, 0, 7);
        CHECK(!UpsertMidiBinding(list, badTrack));
        CHECK(list.size() == 3);
    }

    // --- same target comparison ignores the selector ------------------------
    {
        MidiBinding a = Bound(MidiTarget::FxParam, 4, 0, 7, 2, 5);
        MidiBinding b = Bound(MidiTarget::FxParam, 4, 1, 9, 2, 5);
        CHECK(SameMidiTarget(a, b));
        MidiBinding c = b; c.slot = 6;
        CHECK(!SameMidiTarget(a, c));
        MidiBinding d = b; d.fxIndex = 3;
        CHECK(!SameMidiTarget(a, d));
        MidiBinding e = b; e.track = 5;
        CHECK(!SameMidiTarget(a, e));
    }

    // --- LearnSession binds the first CC and only the first ----------------
    {
        LearnSession s;
        CHECK(!s.Armed());
        MidiBinding arm = Target(MidiTarget::TrackGain, 7);
        arm.channel = 4; arm.cc = 50;   // selector fields are reset by Arm
        s.Arm(arm);
        CHECK(s.Armed());
        CHECK(s.Target().channel == kMidiLearnAnyChannel);
        CHECK(!s.Offer(200, 1, 100));   // invalid CC: still armed
        CHECK(s.Armed());
        CHECK(s.Offer(7, 2, 100));
        CHECK(!s.Armed());
        CHECK(s.Target().cc == 7);
        CHECK(s.Target().channel == 2);
        CHECK(s.Target().target == MidiTarget::TrackGain);
        CHECK(s.Target().track == 7);
        // The second CC does not rebind.
        CHECK(!s.Offer(9, 3, 64));
        CHECK(s.Target().cc == 7 && s.Target().channel == 2);
        s.Cancel();
        CHECK(!s.Armed());
    }

    // --- the snapshot gate: a counter that never bumped does nothing -------
    {
        CcSnapshotTracker t;
        uint8_t vals[128] = {}, chans[128] = {};
        std::vector<CcChange> out;
        CHECK(!t.Take(0, vals, chans, &out));   // seeds, no change
        vals[7] = 100; chans[7] = 2;            // channel 1, value 100
        // The mutation guard: values changed but counter did NOT -> no change.
        CHECK(!t.Take(0, vals, chans, &out));
        CHECK(out.empty());
        // Counter moved: the changed CC is reported with channel/value.
        CHECK(t.Take(1, vals, chans, &out));
        CHECK(out.size() == 1);
        if (out.size() == 1) {
            CHECK(out[0].cc == 7);
            CHECK(out[0].channel == 1);
            CHECK(out[0].value == 100);
        }
        // The same value again (counter moved) reports nothing.
        CHECK(t.Take(2, vals, chans, &out));
        CHECK(out.empty());
        // A first CC whose value is 0 on channel 0 is still a change: the
        // channel byte going 0 -> 1 marks it.
        CcSnapshotTracker t2;
        uint8_t v2[128] = {}, c2[128] = {};
        CHECK(!t2.Take(0, v2, c2, &out));
        c2[11] = 1;   // channel 0, value 0
        CHECK(t2.Take(1, v2, c2, &out));
        CHECK(out.size() == 1);
        if (out.size() == 1) {
            CHECK(out[0].cc == 11);
            CHECK(out[0].channel == 0);
            CHECK(out[0].value == 0);
        }
    }

    // --- gain/pan ranges are the fader's and the model's -------------------
    {
        float lo = 0.0f, hi = 0.0f;
        MidiLearnGainRange(&lo, &hi);
        CHECK(Near(lo, 0.0f));
        CHECK(hi > 3.9f && hi < 4.0f);   // +12 dB
        MidiLearnPanRange(&lo, &hi);
        CHECK(Near(lo, -1.0f) && Near(hi, 1.0f));
    }

    // --- SetMidiLearnCommand undo restores the exact list ------------------
    {
        Project p;
        CommandStack s;
        s.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "A"), p);
        TrackId t = p.Tracks().front().id;
        s.Execute(std::make_unique<AddEffectCommand>(t, LowPassDesc(500.0f)), p);
        CHECK(p.midiLearn.empty());
        std::vector<MidiBinding> list;
        list.push_back(Bound(MidiTarget::TrackGain, t, 0, 7));
        list.push_back(Bound(MidiTarget::FxParam, t, 1, 20, 0, 1));
        CHECK(s.Execute(std::make_unique<SetMidiLearnCommand>(list), p));
        CHECK(p.midiLearn.size() == 2);
        CHECK(p.midiLearn[0].cc == 7);
        CHECK(p.midiLearn[1].fxIndex == 0 && p.midiLearn[1].slot == 1);
        CHECK(s.Undo(p));
        CHECK(p.midiLearn.empty());
        CHECK(s.Redo(p));
        CHECK(p.midiLearn.size() == 2);
        CHECK(p.midiLearn[1].cc == 20);

        // Removing the track takes its bindings with it; Undo restores both.
        CHECK(s.Execute(std::make_unique<RemoveTrackCommand>(t), p));
        CHECK(p.midiLearn.empty());
        CHECK(s.Undo(p));
        CHECK(p.Tracks().size() == 1);
        CHECK(p.midiLearn.size() == 2);

        // Removing the insert the fx binding names drops that binding and
        // leaves the gain binding alone.
        std::vector<EffectDesc> chain;   // empty chain
        CHECK(s.Execute(std::make_unique<SetFxCommand>(t, false, chain), p));
        CHECK(p.midiLearn.size() == 1);
        CHECK(p.midiLearn[0].target == MidiTarget::TrackGain);
        CHECK(s.Undo(p));
        CHECK(p.midiLearn.size() == 2);
    }

    // --- reconciliation: an insert that moves follows, duplicates drop -----
    {
        Project p;
        CommandStack s;
        s.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "R"), p);
        TrackId t = p.Tracks().front().id;
        s.Execute(std::make_unique<AddEffectCommand>(t, LowPassDesc(500.0f)), p);
        s.Execute(std::make_unique<AddEffectCommand>(t, DelayDesc()), p);
        std::vector<MidiBinding> list;
        list.push_back(Bound(MidiTarget::FxParam, t, 0, 7, 1, 2));   // Delay slot 2
        s.Execute(std::make_unique<SetMidiLearnCommand>(list), p);

        // Swap the order: Delay moves 1 -> 0; the binding must follow it.
        std::vector<EffectDesc> swapped = { DelayDesc(), LowPassDesc(500.0f) };
        s.Execute(std::make_unique<SetFxCommand>(t, false, swapped), p);
        CHECK(p.midiLearn.size() == 1);
        if (p.midiLearn.size() == 1) CHECK(p.midiLearn[0].fxIndex == 0);
        s.Undo(p);
        CHECK(p.midiLearn.size() == 1);
        if (p.midiLearn.size() == 1) CHECK(p.midiLearn[0].fxIndex == 1);

        // Two copies of one plugin: there is no honest index to follow, so a
        // duplicate-heavy chain edit drops the binding rather than guessing.
        std::vector<EffectDesc> twoCopies = { DelayDesc(), LowPassDesc(500.0f),
                                              DelayDesc() };
        s.Execute(std::make_unique<SetFxCommand>(t, false, twoCopies), p);
        CHECK(p.midiLearn.empty());
    }

    // --- Prune: missing track / out-of-range fx are dropped ----------------
    {
        Project p;
        std::vector<MidiBinding> list;
        list.push_back(Bound(MidiTarget::TrackGain, 99, 0, 7));     // no track
        list.push_back(Bound(MidiTarget::MasterGain, kInvalidTrackId, 0, 7));
        list.push_back(Bound(MidiTarget::FxParam, 99, 0, 7, 0, 0));
        p.midiLearn = list;
        PruneMidiBindings(p);
        CHECK(p.midiLearn.size() == 1);
        CHECK(p.midiLearn[0].target == MidiTarget::MasterGain);
    }

    std::printf("midilearn_tests: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
