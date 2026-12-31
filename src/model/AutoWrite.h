// AutoWrite — the write side of automation: write / touch / latch.
//
// Reading automation (AutomationLane) has always been here; this header adds
// the rules for *recording* it. A track carries an AutoMode (Read by default,
// so a project that never arms a track behaves exactly as before), and a
// WriteSession turns the control values sampled during a rolling pass into a
// new lane.
//
// The session is UI-thread only and pure STL: the engine is told only which
// parameter's lane override to skip (a write-mask bit on its graph node), and
// the lane the session produces becomes a committed edit through the ordinary
// SetAutoLaneCommand / SetFxAutoLaneCommand when the pass ends. Nothing here
// allocates on or is read by the audio thread.
#pragma once

#include "Automation.h"

#include <cstdint>
#include <tuple>

namespace daw {

// What a track does to its automation lanes while the transport rolls:
//   Read  — play the lanes (the default; untouched behaviour),
//   Write — record the control's value across the whole pass span,
//   Touch — record only while a control is held, handing back afterwards,
//   Latch — like Touch, then hold the released value until the stop frame.
enum class AutoMode { Read = 0, Write = 1, Touch = 2, Latch = 3 };

// Clamp a serialized or foreign value into the enum's range. Like
// ClampStretchRatio: garbage is never allowed to stick an out-of-range enum
// into the model, because every consumer switches on it.
inline AutoMode ClampAutoMode(int v) {
    if (v < 0) return AutoMode::Read;
    if (v > 3) return AutoMode::Latch;
    return static_cast<AutoMode>(v);
}

// The display name for a mode, shared by the inspector and the tests.
inline const char* AutoModeName(AutoMode m) {
    switch (m) {
        case AutoMode::Write: return "Write";
        case AutoMode::Touch: return "Touch";
        case AutoMode::Latch: return "Latch";
        case AutoMode::Read:
        default:              return "Read";
    }
}

// Which lane a write session targets, including the track it belongs to: a
// session is keyed by this so several controls can be written in one pass.
struct AutoWriteTarget {
    enum Kind { Gain = 0, Pan = 1, Fx = 2 };
    TrackId track   = kInvalidTrackId;
    Kind    kind    = Gain;
    int     fxIndex = -1;   // Fx only: effect index in the track's chain
    int     slot    = -1;   // Fx only: parameter slot within that effect

    bool operator==(const AutoWriteTarget& o) const {
        return track == o.track && kind == o.kind
            && fxIndex == o.fxIndex && slot == o.slot;
    }
    bool operator<(const AutoWriteTarget& o) const {
        return std::tie(track, kind, fxIndex, slot)
             < std::tie(o.track, o.kind, o.fxIndex, o.slot);
    }
};

inline AutoWriteTarget GainTarget(TrackId track) {
    AutoWriteTarget t; t.track = track; t.kind = AutoWriteTarget::Gain; return t;
}
inline AutoWriteTarget PanTarget(TrackId track) {
    AutoWriteTarget t; t.track = track; t.kind = AutoWriteTarget::Pan; return t;
}
inline AutoWriteTarget FxTarget(TrackId track, int fxIndex, int slot) {
    AutoWriteTarget t; t.track = track; t.kind = AutoWriteTarget::Fx;
    t.fxIndex = fxIndex; t.slot = slot; return t;
}

// One recording pass for one automation target.
//
// The session records the control's value at the UI pulse (RecordPoint), not
// per sample, and produces the post-pass lane in Finish(): the commit is one
// whole-lane command, so a pass is one undo step and never one per tick.
class WriteSession {
public:
    WriteSession() = default;
    WriteSession(AutoWriteTarget target, AutoMode mode, Frame passStart)
        : fTarget(target), fMode(mode), fPassStart(passStart) {}

    // The control was grabbed at `frame`. Touch and Latch record only between
    // this and the matching OnTouchUp; Write records touched or not.
    void OnTouchDown(Frame frame) {
        if (fMode == AutoMode::Read) return;
        if (frame < fPassStart) frame = fPassStart;
        if (!fTouched) fTouchStart = frame;
        fTouched = true;
    }

    // The control was released at `frame`. From here Touch stops recording
    // (the old lane resumes after the release frame) and Latch holds the last
    // value it wrote to the stop frame.
    void OnTouchUp(Frame frame) {
        if (fMode == AutoMode::Read || !fTouched) return;
        fTouched = false;
        if (frame < fPassStart) frame = fPassStart;
        if (fPoints.Count() > 0) {
            const Frame last = fPoints.At(fPoints.Count() - 1).frame;
            if (frame < last) frame = last;
        }
        fReleaseFrame = frame;
        fHaveRelease = true;
    }

    // Sample the control at `frame` (a UI pulse while the transport rolls).
    // Ignored for Read, and for Touch/Latch whenever the control is not held:
    // dropping that check is what turns Touch into "keeps writing to stop".
    void RecordPoint(Frame frame, float value) {
        if (fMode == AutoMode::Read) return;
        if ((fMode == AutoMode::Touch || fMode == AutoMode::Latch) && !fTouched)
            return;
        if (frame < fPassStart) frame = fPassStart;
        fPoints.AddPoint(frame, value);
        fLastValue = value;
        fHaveLast = true;
    }

    // Build the post-pass lane from the lane as it was before the pass:
    //   Write  — erase [passStart, stopFrame], keep points outside it;
    //   Touch  — erase only the held span [touchStart, releaseFrame], so the
    //            drawn lane's later points resume after the release;
    //   Latch  — erase [touchStart, stopFrame] and hold the released value to
    //            the stop frame (the hold-until-stop policy).
    // Read, or a session that recorded nothing, returns `oldLane` unchanged.
    AutomationLane Finish(Frame stopFrame, const AutomationLane& oldLane) const {
        if (fMode == AutoMode::Read || fPoints.Count() == 0) return oldLane;
        if (stopFrame < fPassStart) stopFrame = fPassStart;
        Frame lo = fPassStart;
        Frame hi = stopFrame;
        if (fMode == AutoMode::Touch) {
            lo = fTouchStart;
            hi = fHaveRelease ? fReleaseFrame : stopFrame;
        } else if (fMode == AutoMode::Latch) {
            lo = fTouchStart;
            hi = stopFrame;
        }
        if (hi < lo) hi = lo;
        AutomationLane out;
        for (size_t i = 0; i < oldLane.Count(); i++) {
            const AutoPoint& p = oldLane.At(i);
            if (p.frame < lo || p.frame > hi)
                out.AddPoint(p.frame, p.value);
        }
        for (size_t i = 0; i < fPoints.Count(); i++)
            out.AddPoint(fPoints.At(i).frame, fPoints.At(i).value);
        if (fMode == AutoMode::Latch && fHaveLast)
            out.AddPoint(hi, fLastValue);
        return out;
    }

    AutoWriteTarget Target() const { return fTarget; }
    AutoMode        Mode() const { return fMode; }
    Frame           PassStart() const { return fPassStart; }
    bool            Touched() const { return fTouched; }
    bool            HasPoints() const { return fPoints.Count() > 0; }
    const AutomationLane& Points() const { return fPoints; }
    float           LastValue() const { return fLastValue; }
    bool            HasLastValue() const { return fHaveLast; }
    Frame           TouchStart() const { return fTouchStart; }
    Frame           ReleaseFrame() const { return fHaveRelease ? fReleaseFrame : -1; }

private:
    AutoWriteTarget fTarget;
    AutoMode        fMode = AutoMode::Read;
    Frame           fPassStart = 0;
    Frame           fTouchStart = 0;
    bool            fTouched = false;
    Frame           fReleaseFrame = 0;
    bool            fHaveRelease = false;
    AutomationLane  fPoints;      // recorded points, sorted and frame-unique
    float           fLastValue = 0.0f;
    bool            fHaveLast = false;
};

} // namespace daw
