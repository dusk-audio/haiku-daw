// MIDI learn (spec 63). Included by ui_functional_tests.cpp after the common
// helpers. The control is armed exactly as the inspector and the mixer post it,
// a CC is fed through the engine's published controller snapshot (a fake
// IMidiInput attached with Engine::SetLiveMidi), and the UI pulse is pumped:
// the first move binds the controller and drives the gain, a later move follows
// it, and one Undo reverses the whole turn.
#pragma once

#include "../src/midi/IMidiInput.h"
#include "../src/midi/MidiEventRing.h"
#include "../src/ui/MidiLearnUi.h"

namespace {
class FakeMidiLearnInput : public IMidiInput {
public:
    void Feed(uint8_t channel, uint8_t cc, uint8_t value) {
        fRing.Push(MidiEvent::ControlChange(channel, cc, value));
    }
    std::size_t ReadEvents(MidiEvent* dst, std::size_t max) override {
        return fRing.Read(dst, max);
    }

private:
    MidiEventRing fRing{64};
};
} // namespace

static void TestMidiLearn(MainWindow* win, Project& project,
                          CommandStack* stack) {
    HideOtherWindows(win);
    CHECK(WaitQuiet());
    std::printf("midi learn ...\n");

    // The engine outlives Play: Stop leaves the player standing, as the idle
    // monitor and the functional fixtures rely on (M4.1).
    win->PostMessage(MSG_PLAY);
    CHECK(WaitFor([&] { return win->EngineBufferFramesForTest() > 0; }));
    win->PostMessage(MSG_STOP);
    CHECK(WaitFor([&] { return !win->IsPlaying(); }));
    Engine* e = win->EngineForTest();
    CHECK(e != nullptr);
    if (e == nullptr) return;

    Track probe;
    probe.id = project.NextTrackId();
    probe.type = TrackType::Audio;
    probe.name = "midi-learn";
    probe.gain = 1.0f;
    const TrackId tid = probe.id;
    CHECK(LockedAddTrack(win, project, probe));

    // The engine's test MIDI input: a monitor-only graph (no clips, no
    // transport) whose callback drains the fake source's ring.
    FakeMidiLearnInput midi;
    e->SetLiveMidi(nullptr);
    e->SetMonitorOnly(true);
    const Frame ph = project.transport.playhead;
    const Frame end = ph + (Frame)(project.sampleRate * 60.0);
    const status_t loadRc = e->Load(project, ph, end);
    CHECK(loadRc == B_OK);
    if (loadRc == B_OK) {
        e->SetLiveMidi(&midi);
        e->Start();
    }

    auto lock = [&](const std::function<void()>& fn) {
        if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
        fn();
        win->Unlock();
    };
    auto undoDepth = [&]() -> size_t {
        size_t d = 0;
        lock([&] { d = stack->UndoDepth(); });
        return d;
    };
    auto gainNow = [&]() -> float {
        float g = 0.0f;
        lock([&] {
            if (const Track* t = project.FindTrack(tid)) g = t->gain;
        });
        return g;
    };
    auto pumpUntil = [&](const std::function<bool()>& pred) {
        return WaitFor([&] {
            win->PostMessage(MSG_PULSE);
            return pred();
        }, 5000000);
    };
    // The idle monitor the suite leaves behind (armed tracks keep asking for
    // it) is stopped and re-raised on any monitor refresh, and StopIdleMonitor
    // detaches the live MIDI pointer and stops the player on the way. So what
    // this test owns is re-stated on every poll, the way TestInputMonitor
    // re-attaches its monitor source: monitor-only flag, the fake input, and
    // the player running on the graph this test loaded.
    auto attach = [&] {
        e->SetMonitorOnly(true);
        e->SetLiveMidi(&midi);
        if (!e->PlayerRunning()) e->Start();
    };

    const size_t depthBefore = undoDepth();

    // Arm the track's gain, exactly as the inspector/mixer context menu posts
    // it. One pulse before the move seeds the snapshot gate: a controller that
    // was already down when the first tick ran is not a change.
    MidiBinding target;
    target.target = MidiTarget::TrackGain;
    target.track = tid;
    {
        BMessage arm(kMsgMidiLearnArm);
        EncodeMidiTarget(arm, target);
        win->PostMessage(&arm);
    }
    win->PostMessage(MSG_PULSE);
    snooze(150000);

    // --- the first move binds the controller AND drives the gain ------------
    attach();
    const uint32_t c0 = e->LiveCcCounter();
    midi.Feed(0, 7, 64);
    CHECK(WaitFor([&] { attach(); return e->LiveCcCounter() > c0; }, 5000000));

    MidiBinding bound;
    bool haveBinding = false;
    float firstGain = 0.0f;
    float firstExpect = 0.0f;
    CHECK(pumpUntil([&] {
        bool ok = false;
        lock([&] {
            const Track* t = project.FindTrack(tid);
            const MidiBinding* b = FindMidiBinding(project.midiLearn, target);
            if (t == nullptr || b == nullptr) return;
            if (b->cc != 7 || b->channel != 0) return;
            bound = *b;
            haveBinding = true;
            float lo = 0.0f, hi = 0.0f;
            MidiLearnGainRange(&lo, &hi);
            firstExpect = ApplyCc(*b, 64, lo, hi);
            firstGain = t->gain;
            ok = std::fabs(firstGain - firstExpect) < 1e-4f;
        });
        return ok;
    }));
    CHECK(haveBinding);
    CHECK(std::fabs(firstGain - firstExpect) < 1e-4f);

    // --- a second move follows the same controller --------------------------
    float expected127 = firstExpect;
    {
        float lo = 0.0f, hi = 0.0f;
        MidiLearnGainRange(&lo, &hi);
        expected127 = ApplyCc(bound, 127, lo, hi);
    }
    attach();
    const uint32_t c1 = e->LiveCcCounter();
    midi.Feed(0, 7, 127);
    CHECK(WaitFor([&] { attach(); return e->LiveCcCounter() > c1; }, 5000000));
    float secondGain = 0.0f;
    CHECK(pumpUntil([&] {
        secondGain = gainNow();
        return std::fabs(secondGain - expected127) < 1e-4f;
    }));
    CHECK(std::fabs(secondGain - firstGain) > 1e-3f);

    // The binding is one step and the two moves coalesced into ONE gain step
    // (the same rule a fader drag follows).
    const size_t depthAfter = undoDepth();
    CHECK(depthAfter == depthBefore + 2);

    // --- Undo once reverses the whole turn ----------------------------------
    win->PostMessage(MSG_EDIT_UNDO);
    CHECK(WaitFor([&] {
        return std::fabs(gainNow() - 1.0f) < 1e-4f;
    }));
    CHECK(undoDepth() == depthAfter - 1);
    bool bindingKept = false;
    lock([&] {
        bindingKept = FindMidiBinding(project.midiLearn, target) != nullptr;
    });
    CHECK(bindingKept);   // the learning step is separate and still there

    // --- leave the session as it was found ----------------------------------
    if (win->LockWithTimeout(1000000) == B_OK) {
        stack->Execute(std::make_unique<RemoveTrackCommand>(tid), project);
        win->Unlock();
    }
    win->PostMessage(kMsgUiRefresh);
    e->SetLiveMidi(nullptr);
    e->Stop();
    e->SetMonitorOnly(false);
    CHECK(WaitQuiet());
}
