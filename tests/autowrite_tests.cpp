// Host-buildable tests for automation write / touch / latch (package 62):
// the kit-free WriteSession rules (Write erases the pass span, Touch records
// only the held span and hands back, Latch holds the released value to stop,
// a control never touched records nothing), ClampAutoMode on garbage, the
// SetAutoModeCommand's undo, and the Exporter agreement (a bounce renders the
// committed lane and a render started with a track armed moves no point).

#include "../src/model/AutoWrite.h"
#include "../src/model/Commands.h"
#include "../src/model/Project.h"
#include "../src/engine/Exporter.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                       \
    do { ++g_checks; if (!(cond)) { ++g_fails;                            \
        std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); }   \
    } while (0)

using namespace daw;

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// True when the lane has a point exactly at `frame` with approximately `value`.
static bool HasPoint(const AutomationLane& lane, Frame frame, float value) {
    for (size_t i = 0; i < lane.Count(); i++)
        if (lane.At(i).frame == frame)
            return near(lane.At(i).value, value);
    return false;
}

static bool HasFrame(const AutomationLane& lane, Frame frame) {
    for (size_t i = 0; i < lane.Count(); i++)
        if (lane.At(i).frame == frame) return true;
    return false;
}

static std::string ReadFileBytes(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main() {
    // ClampAutoMode: garbage can never reach an out-of-range enum value.
    CHECK(ClampAutoMode(-100) == AutoMode::Read);
    CHECK(ClampAutoMode(-1) == AutoMode::Read);
    CHECK(ClampAutoMode(0) == AutoMode::Read);
    CHECK(ClampAutoMode(1) == AutoMode::Write);
    CHECK(ClampAutoMode(2) == AutoMode::Touch);
    CHECK(ClampAutoMode(3) == AutoMode::Latch);
    CHECK(ClampAutoMode(4) == AutoMode::Latch);
    CHECK(ClampAutoMode(9) == AutoMode::Latch);
    CHECK(ClampAutoMode(99999) == AutoMode::Latch);
    CHECK(std::string(AutoModeName(AutoMode::Read)) == "Read");
    CHECK(std::string(AutoModeName(AutoMode::Touch)) == "Touch");

    // Write: erases the existing points across the whole pass span and keeps
    // the ones outside it (before the pass start and after the stop frame).
    {
        AutomationLane old;
        old.AddPoint(0, 0.1f);
        old.AddPoint(1000, 0.2f);
        old.AddPoint(3000, 0.5f);     // inside the pass -> erased
        old.AddPoint(5500, 0.55f);    // inside the pass -> erased
        old.AddPoint(8000, 0.9f);     // after the pass -> kept
        old.AddPoint(12000, 0.7f);

        WriteSession s(GainTarget(1), AutoMode::Write, 2000);
        s.RecordPoint(2100, 0.3f);
        s.RecordPoint(4000, 0.6f);
        CHECK(s.HasPoints());
        const AutomationLane nl = s.Finish(6000, old);

        CHECK(HasPoint(nl, 0, 0.1f));
        CHECK(HasPoint(nl, 1000, 0.2f));
        CHECK(HasPoint(nl, 8000, 0.9f));
        CHECK(HasPoint(nl, 12000, 0.7f));
        CHECK(!HasFrame(nl, 3000));    // old point inside the span is gone
        CHECK(!HasFrame(nl, 5500));
        CHECK(HasPoint(nl, 2100, 0.3f));
        CHECK(HasPoint(nl, 4000, 0.6f));
        // Between the two recorded points the new curve interpolates.
        CHECK(near(nl.ValueAt(3050, 0.0f), 0.45f));
    }

    // Write with no recorded points leaves the lane untouched.
    {
        AutomationLane old;
        old.AddPoint(0, 0.4f);
        WriteSession s(GainTarget(1), AutoMode::Write, 0);
        const AutomationLane nl = s.Finish(1000, old);
        CHECK(nl.Count() == 1 && near(nl.At(0).value, 0.4f));
    }

    // Touch: records only the held span, keeps the old points before the touch
    // and after the release, and stops the instant the control is released
    // (the touch-up check — dropping it is the "keeps writing to stop" bug).
    {
        AutomationLane old;
        old.AddPoint(0, 0.1f);
        old.AddPoint(1000, 0.2f);     // before the touch -> kept
        old.AddPoint(2000, 0.5f);     // inside the held span -> erased
        old.AddPoint(5000, 0.9f);     // after the release -> kept

        WriteSession s(PanTarget(1), AutoMode::Touch, 0);
        s.OnTouchDown(1500);
        s.RecordPoint(1600, 0.3f);
        s.RecordPoint(2500, 0.4f);
        s.RecordPoint(3000, 0.45f);
        s.OnTouchUp(3000);
        CHECK(!s.Touched());
        s.RecordPoint(4000, 0.7f);    // after release: must be ignored
        const AutomationLane nl = s.Finish(6000, old);

        CHECK(HasPoint(nl, 0, 0.1f));
        CHECK(HasPoint(nl, 1000, 0.2f));
        CHECK(HasPoint(nl, 5000, 0.9f));
        CHECK(!HasFrame(nl, 2000));   // old point inside the held span is gone
        CHECK(HasPoint(nl, 1600, 0.3f));
        CHECK(HasPoint(nl, 2500, 0.4f));
        CHECK(HasPoint(nl, 3000, 0.45f));
        CHECK(!HasFrame(nl, 4000));   // the pre-release point never landed
        // The curve ramps from the release value to the resumed old point,
        // not to the ignored 0.7 sample.
        CHECK(near(nl.ValueAt(4000, 0.0f), 0.675f));
    }

    // Latch: like Touch while held, then holds the released value to the stop
    // frame, erasing the old points after the release inside the span.
    {
        AutomationLane old;
        old.AddPoint(0, 0.1f);        // before the touch -> kept
        old.AddPoint(3000, 0.5f);     // inside the span -> erased
        old.AddPoint(7000, 0.8f);     // after stop -> kept

        WriteSession s(GainTarget(1), AutoMode::Latch, 0);
        s.OnTouchDown(1000);
        s.RecordPoint(1100, 0.2f);
        s.RecordPoint(1500, 0.6f);
        s.OnTouchUp(1800);
        s.RecordPoint(2200, 0.99f);   // after release: ignored by the check
        const AutomationLane nl = s.Finish(5000, old);

        CHECK(HasPoint(nl, 0, 0.1f));
        CHECK(HasPoint(nl, 7000, 0.8f));
        CHECK(!HasFrame(nl, 3000));
        CHECK(!HasFrame(nl, 2200));
        CHECK(HasPoint(nl, 1100, 0.2f));
        CHECK(HasPoint(nl, 1500, 0.6f));
        CHECK(HasPoint(nl, 5000, 0.6f));   // held to the stop frame
        CHECK(near(nl.ValueAt(4000, 0.0f), 0.6f));
        CHECK(near(nl.ValueAt(4900, 0.0f), 0.6f));
    }

    // A Touch session whose control was never touched records nothing and
    // returns the old lane unchanged.
    {
        AutomationLane old;
        old.AddPoint(100, 0.25f);
        WriteSession s(GainTarget(1), AutoMode::Touch, 0);
        s.RecordPoint(200, 0.9f);
        CHECK(!s.HasPoints());
        const AutomationLane nl = s.Finish(1000, old);
        CHECK(nl.Count() == 1 && nl.At(0).frame == 100);
        CHECK(near(nl.ValueAt(200, 0.0f), 0.25f));
    }

    // Read mode records nothing and Finish returns the lane untouched.
    {
        AutomationLane old;
        old.AddPoint(0, 0.33f);
        WriteSession s(GainTarget(1), AutoMode::Read, 0);
        s.OnTouchDown(10);
        s.RecordPoint(20, 0.99f);
        s.OnTouchUp(30);
        CHECK(!s.HasPoints());
        const AutomationLane nl = s.Finish(1000, old);
        CHECK(nl.Count() == 1 && near(nl.ValueAt(500, 0.0f), 0.33f));
    }

    // SetAutoModeCommand: undoable, redoable, marks the project dirty.
    {
        Project p;
        CommandStack st;
        st.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "T"), p);
        const TrackId tid = p.Tracks().front().id;
        st.MarkSaved();
        CHECK(!st.IsDirty());
        CHECK(st.Execute(std::make_unique<SetAutoModeCommand>(tid, AutoMode::Touch), p));
        CHECK(p.Tracks().front().autoMode == AutoMode::Touch);
        CHECK(st.IsDirty());
        CHECK(st.UndoName() == "Set Automation Mode");
        st.Undo(p);
        CHECK(p.Tracks().front().autoMode == AutoMode::Read);
        st.Redo(p);
        CHECK(p.Tracks().front().autoMode == AutoMode::Touch);
    }

    // Exporter: a bounce of a committed pass renders the lane, and a render
    // started with the track still armed as Write moves no point (the write
    // modes are inert offline — the committed lane is the authority).
    {
        const double SR = 48000.0;
        auto build = [&](const AutomationLane& lane, AutoMode mode) {
            Project pr;
            pr.sampleRate = SR;
            pr.masterGain = 1.0f;
            Track m;
            m.id = pr.NextTrackId();
            m.type = TrackType::Midi;
            m.name = "aw";
            m.gain = 1.0f;
            m.pan = 0.0f;
            MidiClip c;
            c.id = pr.NextClipId();
            c.startFrame = 0;
            c.lengthFrames = (Frame)SR;
            c.notes.push_back({ 69, 110, 0, (Frame)SR });
            m.midiClips.push_back(c);
            m.gainAuto = lane;
            m.autoMode = mode;
            pr.AddTrack(m);
            return pr;
        };

        // The committed pass: a 1.0 -> 0.0 ramp written by a WriteSession.
        WriteSession s(GainTarget(1), AutoMode::Write, 0);
        s.RecordPoint(0, 1.0f);
        s.RecordPoint((Frame)(SR / 2), 0.5f);
        s.RecordPoint((Frame)SR, 0.0f);
        AutomationLane written = s.Finish((Frame)SR, AutomationLane{});
        CHECK(written.Count() == 3);

        Project armed = build(written, AutoMode::Write);
        AutomationLane before = armed.Tracks()[0].gainAuto;
        const char* pa = "/tmp/haiku_daw_autowrite_armed.wav";
        std::remove(pa);
        ExportOptions opts;
        opts.format.bitDepth = 32;
        opts.format.dither = false;
        CHECK(ExportWav(armed, pa, SR, opts));
        CHECK(armed.Tracks()[0].gainAuto.Count() == before.Count());
        bool same = true;
        for (size_t i = 0; i < before.Count() && i < armed.Tracks()[0].gainAuto.Count(); i++)
            if (armed.Tracks()[0].gainAuto.At(i).frame != before.At(i).frame
                || !near(armed.Tracks()[0].gainAuto.At(i).value, before.At(i).value))
                same = false;
        CHECK(same);
        CHECK(armed.Tracks()[0].autoMode == AutoMode::Write);

        // The same lane assigned directly (Read) bounces identically: the
        // armed flag changed nothing in the render, and the committed lane is
        // the whole of what automation contributes.
        Project plain = build(written, AutoMode::Read);
        const char* pb = "/tmp/haiku_daw_autowrite_plain.wav";
        std::remove(pb);
        CHECK(ExportWav(plain, pb, SR, opts));
        CHECK(ReadFileBytes(pa) == ReadFileBytes(pb));
        std::remove(pa);
        std::remove(pb);
    }

    std::printf("\n%d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
