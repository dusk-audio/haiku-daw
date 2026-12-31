#include "Commands.h"
#include "RangeEdit.h"       // RangeOverlap/TrimFade (the range commands' geometry)
#include "ClipStretch.h"      // ClampStretchRatio (the stretch command's range)
#include "ProjectTimebase.h"  // ScaleProjectTimebase (the sample-rate command)
#include "ProjectResample.h"  // ResampleMediaFile (its "resample the media" half)

#include <algorithm>
#include <cstdio>
#include <map>

namespace daw {
namespace {

// Both clip lists are kept sorted by startFrame -- the engine walks them in
// timeline order without re-sorting each playback pass, and Project::AddClip /
// AddMidiClip maintain that by inserting at the right place. A command that
// writes startFrame IN PLACE bypasses those mutators and so has to restore the
// invariant itself. MoveClipCommand does it by remove/re-add; sorting is the
// same thing without churning the vector twice. Stable, so regions sharing a
// start keep their relative order.
void ResortClips(Track& t) {
    std::stable_sort(t.clips.begin(), t.clips.end(),
                     [](const Clip& a, const Clip& b) {
                         return a.startFrame < b.startFrame; });
}

void ResortMidiClips(Track& t) {
    std::stable_sort(t.midiClips.begin(), t.midiClips.end(),
                     [](const MidiClip& a, const MidiClip& b) {
                         return a.startFrame < b.startFrame; });
}

} // namespace

// --- AddTrackCommand --------------------------------------------------

bool AddTrackCommand::Do(Project& p) {
    Track t;
    // Reuse the id across redo so history stays stable; only allocate the
    // first time.
    if (fCreatedId == kInvalidTrackId)
        fCreatedId = p.NextTrackId();
    t.id   = fCreatedId;
    t.type = fType;
    t.name = fName;
    return p.AddTrack(t);
}

void AddTrackCommand::Undo(Project& p) {
    p.RemoveTrack(fCreatedId);
}

// --- RemoveTrackCommand -----------------------------------------------

bool RemoveTrackCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fRemoved = *t;
    fIndex   = p.IndexOfTrack(fTrack);
    fOldLearn = p.midiLearn;
    RemoveMidiBindingsForTrack(p.midiLearn, fTrack);
    return p.RemoveTrack(fTrack);
}

void RemoveTrackCommand::Undo(Project& p) {
    if (fIndex >= 0)
        p.InsertTrack((size_t)fIndex, fRemoved);
    else
        p.AddTrack(fRemoved);
    p.midiLearn = fOldLearn;
}

// --- SetTrackNameCommand ----------------------------------------------

bool SetTrackNameCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldName = t->name;
    t->name  = fNewName;
    return true;
}

void SetTrackNameCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->name = fOldName;
}

// --- SetTrackOutputCommand --------------------------------------------

bool SetTrackOutputCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    // Reject a self-route; the engine's routing resolver rejects cycles too.
    if (fNewOutput == fTrack) return false;
    fOldOutput = t->output;
    t->output = fNewOutput;
    return true;
}

void SetTrackOutputCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->output = fOldOutput;
}

// --- SetTrackGainCommand ----------------------------------------------

bool SetTrackGainCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldGain = t->gain;
    t->gain  = fNewGain;
    return true;
}

void SetTrackGainCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->gain = fOldGain;
}

// --- SetTrackPanCommand -----------------------------------------------

bool SetTrackPanCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldPan = t->pan;
    t->pan  = fNewPan;
    return true;
}

void SetTrackPanCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->pan = fOldPan;
}

// --- SetTrackMuteCommand ----------------------------------------------

bool SetTrackMuteCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld.clear();
    const int group = t->muteGroup;
    if (group > 0) {
        // Mute-group: apply the new state to every member of the group.
        for (Track& o : p.Tracks())
            if (o.muteGroup == group) {
                fOld.push_back({o.id, o.muted});
                o.muted = fNewMuted;
            }
    } else {
        fOld.push_back({t->id, t->muted});
        t->muted = fNewMuted;
    }
    return true;
}

void SetTrackMuteCommand::Undo(Project& p) {
    for (const auto& pr : fOld)
        if (Track* t = p.FindTrack(pr.first))
            t->muted = pr.second;
}

// --- SetTrackMuteGroupCommand -----------------------------------------

bool SetTrackMuteGroupCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldGroup = t->muteGroup;
    t->muteGroup = fNewGroup < 0 ? 0 : fNewGroup;
    return true;
}

void SetTrackMuteGroupCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->muteGroup = fOldGroup;
}

// --- SetTrackSoloCommand ----------------------------------------------

bool SetTrackSoloCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld.clear();
    const int group = t->soloGroup;
    if (group > 0) {
        // Solo-group: the new state goes to every member of the group, exactly
        // as SetTrackMuteCommand's does for a mute group. Soloing one member
        // therefore solos the group, which is what a solo group is FOR.
        for (Track& o : p.Tracks())
            if (o.soloGroup == group) {
                fOld.push_back({o.id, o.soloed});
                o.soloed = fNewSoloed;
            }
    } else {
        fOld.push_back({t->id, t->soloed});
        t->soloed = fNewSoloed;
    }
    return true;
}

void SetTrackSoloCommand::Undo(Project& p) {
    for (const auto& pr : fOld)
        if (Track* t = p.FindTrack(pr.first))
            t->soloed = pr.second;
}

// --- SetTrackSoloGroupCommand -----------------------------------------

bool SetTrackSoloGroupCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldGroup = t->soloGroup;
    t->soloGroup = fNewGroup < 0 ? 0 : fNewGroup;
    return true;
}

void SetTrackSoloGroupCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->soloGroup = fOldGroup;
}

// --- SetTrackTrimCommand ----------------------------------------------

bool SetTrackTrimCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldTrim = t->trim;
    float v = fNewTrim;
    if (!(v >= 0.0f)) v = 0.0f;              // NaN -> silence, not garbage
    if (v > kTrackTrimMax) v = kTrackTrimMax;
    t->trim = v;
    return true;
}

void SetTrackTrimCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->trim = fOldTrim;
}

// --- SetTrackPhaseCommand ---------------------------------------------

bool SetTrackPhaseCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOldInvert = t->phaseInvert;
    t->phaseInvert = fNewInvert;
    return true;
}

void SetTrackPhaseCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->phaseInvert = fOldInvert;
}

// --- AddMidiClipCommand -----------------------------------------------

bool AddMidiClipCommand::Do(Project& p) {
    if (fClip.id == kInvalidClipId)
        fClip.id = p.NextClipId();
    return p.AddMidiClip(fTrack, fClip);
}

void AddMidiClipCommand::Undo(Project& p) {
    p.RemoveMidiClip(fTrack, fClip.id);
}

// --- AddClipCommand ---------------------------------------------------

bool AddClipCommand::Do(Project& p) {
    if (fClip.id == kInvalidClipId)
        fClip.id = p.NextClipId();
    return p.AddClip(fTrack, fClip);
}

void AddClipCommand::Undo(Project& p) {
    p.RemoveClip(fTrack, fClip.id);
}

// --- AddEffectCommand -------------------------------------------------

bool AddEffectCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    t->fx.push_back(fDesc);
    return true;
}

void AddEffectCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (!t->fx.empty())
            t->fx.pop_back();
}

// --- ClearEffectsCommand ----------------------------------------------

bool ClearEffectsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->fx;
    fOldLearn = p.midiLearn;
    t->fx.clear();
    ReconcileFxMidiBindings(p, fTrack, fOld, t->fx);
    return true;
}

void ClearEffectsCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->fx = fOld;
    p.midiLearn = fOldLearn;
}

// --- RemoveClipCommand ------------------------------------------------

bool RemoveClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fRemoved = *c;                    // save for Undo
    return p.RemoveClip(fTrack, fClip);
}

void RemoveClipCommand::Undo(Project& p) {
    p.AddClip(fTrack, fRemoved);      // re-inserted sorted by start
}

// --- SplitClipCommand -------------------------------------------------

bool SplitClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    const Frame start = c->startFrame;
    const Frame end   = c->startFrame + c->lengthFrames;
    if (fAt <= start || fAt >= end) return false;   // must fall strictly inside

    fOldLen     = c->lengthFrames;
    fOldFadeOut = c->fadeOutFrames;

    // Right half: remainder, fade-in cleared, source offset advanced. Allocate
    // the id once (cached) so redo reuses it and never leaks/reassigns ids.
    if (fNewClip == kInvalidClipId) fNewClip = p.NextClipId();
    Clip right = *c;
    right.id            = fNewClip;
    right.startFrame    = fAt;
    right.lengthFrames  = end - fAt;
    right.sourceOffset  = c->sourceOffset + (fAt - start);
    right.fadeInFrames  = 0;

    // Left half: shorten, drop the fade-out (now an interior cut).
    c->lengthFrames  = fAt - start;
    c->fadeOutFrames = 0;

    return p.AddClip(fTrack, right);
}

void SplitClipCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    p.RemoveClip(fTrack, fNewClip);
    if (Clip* c = t->FindClip(fClip)) {
        c->lengthFrames  = fOldLen;
        c->fadeOutFrames = fOldFadeOut;
    }
}

// --- RemoveMidiClipCommand --------------------------------------------

bool RemoveMidiClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fRemoved = *c;                    // save for Undo
    return p.RemoveMidiClip(fTrack, fClip);
}

void RemoveMidiClipCommand::Undo(Project& p) {
    p.AddMidiClip(fTrack, fRemoved);  // re-inserted sorted by start
}

// --- MoveMidiClipCommand ----------------------------------------------

bool MoveMidiClipCommand::Do(Project& p) {
    Track* src = p.FindTrack(fTrack);
    if (!src) return false;
    MidiClip* c = src->FindMidiClip(fClip);
    if (!c) return false;
    fOldTrack = fTrack;
    fOldStart = c->startFrame;
    if (fNewTrack == fTrack) {
        c->startFrame = fNewStart < 0 ? 0 : fNewStart;
        std::sort(src->midiClips.begin(), src->midiClips.end(),
                  [](const MidiClip& a, const MidiClip& b) {
                      return a.startFrame < b.startFrame; });
        return true;
    }
    // Cross-track move: pull from src, re-home in the destination.
    MidiClip moved = *c;
    moved.startFrame = fNewStart < 0 ? 0 : fNewStart;
    Track* dst = p.FindTrack(fNewTrack);
    if (!dst) return false;
    // Guard the id-collision case BEFORE mutating: if the dest already holds
    // this clip id, AddMidiClip would fail after the source removal and the
    // clip would be lost with no undo. Bail cleanly instead.
    if (dst->FindMidiClip(fClip)) return false;
    MidiClip original = *c;   // c dangles after the remove below
    p.RemoveMidiClip(fTrack, fClip);
    if (!p.AddMidiClip(fNewTrack, moved)) {
        p.AddMidiClip(fTrack, original);   // re-home in source: no data loss
        return false;
    }
    return true;
}

void MoveMidiClipCommand::Undo(Project& p) {
    // Find wherever the clip currently lives and move it back.
    if (fNewTrack != fOldTrack) {
        if (MidiClip* c = p.FindTrack(fNewTrack)
                ? p.FindTrack(fNewTrack)->FindMidiClip(fClip) : nullptr) {
            MidiClip moved = *c;
            moved.startFrame = fOldStart;
            p.RemoveMidiClip(fNewTrack, fClip);
            p.AddMidiClip(fOldTrack, moved);
            return;
        }
    }
    if (Track* t = p.FindTrack(fOldTrack)) {
        if (MidiClip* c = t->FindMidiClip(fClip)) {
            c->startFrame = fOldStart;
            std::sort(t->midiClips.begin(), t->midiClips.end(),
                      [](const MidiClip& a, const MidiClip& b) {
                          return a.startFrame < b.startFrame; });
        }
    }
}

// --- ResizeMidiClipCommand --------------------------------------------

bool ResizeMidiClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fOldLen = c->lengthFrames;
    c->lengthFrames = fNewLen < 1 ? 1 : fNewLen;
    return true;
}

void ResizeMidiClipCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (MidiClip* c = t->FindMidiClip(fClip))
            c->lengthFrames = fOldLen;
}

// --- SetMidiClipFadeCommand -------------------------------------------

bool SetMidiClipFadeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fOldIn = c->fadeInFrames; fOldOut = c->fadeOutFrames;
    Frame in = fIn < 0 ? 0 : fIn, out = fOut < 0 ? 0 : fOut;
    if (in > c->lengthFrames)  in = c->lengthFrames;
    if (out > c->lengthFrames) out = c->lengthFrames;
    c->fadeInFrames = in; c->fadeOutFrames = out;
    return true;
}

void SetMidiClipFadeCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (MidiClip* c = t->FindMidiClip(fClip)) {
            c->fadeInFrames = fOldIn; c->fadeOutFrames = fOldOut;
        }
}

// --- SplitMidiClipCommand ---------------------------------------------

bool SplitMidiClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    const Frame start = c->startFrame;
    const Frame end   = start + c->lengthFrames;
    if (fAt <= start || fAt >= end) return false;   // must fall strictly inside

    fOldLen   = c->lengthFrames;
    fOldNotes = c->notes;
    const Frame rel = fAt - start;   // cut point relative to the clip start

    // Right half: notes at/after the cut, re-based to the new start. Allocate
    // the id once (cached) so redo reuses it and never leaks/reassigns ids.
    if (fRightId == kInvalidClipId) fRightId = p.NextClipId();
    MidiClip right;
    right.id           = fRightId;
    right.startFrame   = fAt;
    right.lengthFrames = end - fAt;
    right.colorIndex   = c->colorIndex;
    for (const MidiNote& n : fOldNotes)
        if (n.startFrame >= rel) {
            MidiNote m = n; m.startFrame -= rel; right.notes.push_back(m);
        }

    // Left half: shorten + drop notes at/after the cut.
    c->lengthFrames = rel;
    c->notes.clear();
    for (const MidiNote& n : fOldNotes)
        if (n.startFrame < rel) c->notes.push_back(n);

    return p.AddMidiClip(fTrack, right);
}

void SplitMidiClipCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    p.RemoveMidiClip(fTrack, fRightId);
    if (MidiClip* c = t->FindMidiClip(fClip)) {
        c->lengthFrames = fOldLen;
        c->notes        = fOldNotes;
    }
}

// --- JoinClipsCommand / JoinMidiClipsCommand / SlipClipCommand ----------

// The clip that follows `left` on the same track, when it MEETS it. Both clip
// vectors are kept sorted by startFrame (Project::AddClip), so "the next one"
// is the following element -- and a video-editor's glue means exactly that, not
// "the next clip somewhere later on the track".
namespace {
// Shared preconditions for both joins. Returns the index of the left clip's
// successor on success, -1 when the two do not meet (or must not be joined).
template <typename Vec>
int JoinableSuccessor(const Vec& v, ClipId left) {
    if (v.size() < 2) return -1;
    std::size_t i = 0;
    for (; i < v.size(); i++)
        if (v[i].id == left) break;
    if (i + 1 >= v.size()) return -1;         // last clip: nothing to its right
    const auto& a = v[i];
    const auto& b = v[i + 1];
    // Comp takes are alternatives, not halves; gluing one into another would
    // leave a group member that is both. Refuse, as does an inactive take
    // (the user acted on what is on screen, and that one is not).
    if (a.takeGroup > 0 || b.takeGroup > 0) return -1;
    if (!a.takeActive || !b.takeActive) return -1;
    if (b.startFrame > a.startFrame + a.lengthFrames) return -1;   // a gap
    return (int)i;
}
} // namespace

bool JoinClipsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    const int i = JoinableSuccessor(t->clips, fLeft);
    if (i < 0) return false;
    Clip* c = &t->clips[(std::size_t)i];
    const Clip right = t->clips[(std::size_t)i + 1];

    fOldLen     = c->lengthFrames;
    fOldFadeOut = c->fadeOutFrames;
    fRight      = right;
    fHaveRight  = true;
    // The left clip already plays its source continuously, so growing it over
    // the right one's span renders the two halves as the one clip they were
    // before a split. The interior fade was a seam; drop it.
    c->lengthFrames  = right.startFrame + right.lengthFrames - c->startFrame;
    c->fadeOutFrames = 0;
    return p.RemoveClip(fTrack, right.id);
}

void JoinClipsCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fLeft)) {
        c->lengthFrames  = fOldLen;
        c->fadeOutFrames = fOldFadeOut;
    }
    if (fHaveRight)
        p.AddClip(fTrack, fRight);   // the id it had before, so references hold
}

bool JoinMidiClipsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    const int i = JoinableSuccessor(t->midiClips, fLeft);
    if (i < 0) return false;
    MidiClip* c = &t->midiClips[(std::size_t)i];
    const MidiClip right = t->midiClips[(std::size_t)i + 1];

    fOldLen     = c->lengthFrames;
    fOldFadeOut = c->fadeOutFrames;
    fOldNotes   = c->notes;
    fOldEvents  = c->events;
    fRight      = right;
    fHaveRight  = true;

    // The right region's content moves left by the start delta, so a note that
    // sat 100 frames into it sits exactly the same distance after the joined
    // region's start -- glue preserves what sounds, it does not move music.
    const Frame delta = right.startFrame - c->startFrame;
    for (const MidiNote& n : right.notes) {
        MidiNote m = n;
        m.startFrame += delta;
        c->notes.push_back(m);
    }
    for (const MidiClipEvent& e : right.events) {
        MidiClipEvent m = e;
        m.startFrame += delta;
        c->events.push_back(m);
    }
    c->lengthFrames  = right.startFrame + right.lengthFrames - c->startFrame;
    c->fadeOutFrames = 0;
    return p.RemoveMidiClip(fTrack, right.id);
}

void JoinMidiClipsCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (MidiClip* c = t->FindMidiClip(fLeft)) {
        c->lengthFrames  = fOldLen;
        c->fadeOutFrames = fOldFadeOut;
        c->notes         = fOldNotes;
        c->events        = fOldEvents;
    }
    if (fHaveRight)
        p.AddMidiClip(fTrack, fRight);
}

bool SlipClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOldOffset = c->sourceOffset;
    c->sourceOffset = fNewOffset < 0 ? 0 : fNewOffset;
    return true;
}

void SlipClipCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fClip))
        c->sourceOffset = fOldOffset;
}

// --- MoveClipCommand --------------------------------------------------

// Moving changes startFrame, which is the sort key. To preserve the
// "clips sorted by start" invariant we remove and re-insert via the
// Project mutators rather than editing in place.
bool MoveClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;

    fOldStart = c->startFrame;
    Clip moved = *c;                 // copy before we invalidate the ptr
    moved.startFrame = fNewStart;
    p.RemoveClip(fTrack, fClip);
    return p.AddClip(fTrack, moved);
}

void MoveClipCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    Clip* c = t->FindClip(fClip);
    if (!c) return;
    Clip moved = *c;
    moved.startFrame = fOldStart;
    p.RemoveClip(fTrack, fClip);
    p.AddClip(fTrack, moved);
}

// --- MoveClipToTrackCommand -------------------------------------------

bool MoveClipToTrackCommand::Do(Project& p) {
    Track* src = p.FindTrack(fSrc);
    Track* dst = p.FindTrack(fDst);
    if (!src || !dst) return false;
    Clip* c = src->FindClip(fClip);
    if (!c) return false;
    fMoved = *c;                       // save original (incl. its start) for undo
    Clip moved = fMoved;
    moved.startFrame = fNewStart;
    // Guard id collision BEFORE removing: AddClip keeps the same id, so if the
    // dest already holds it the add fails after the source removal and the clip
    // is lost with no undo. Bail cleanly instead.
    if (dst->FindClip(fClip)) return false;
    if (!p.RemoveClip(fSrc, fClip)) return false;
    if (!p.AddClip(fDst, moved)) {     // keeps the same clip id
        p.AddClip(fSrc, fMoved);       // re-home in source: no data loss
        return false;
    }
    return true;
}

void MoveClipToTrackCommand::Undo(Project& p) {
    p.RemoveClip(fDst, fClip);
    p.AddClip(fSrc, fMoved);           // back on the source track at its old start
}

// --- ResizeClipCommand ------------------------------------------------

bool ResizeClipCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOldLength = c->lengthFrames;
    c->lengthFrames = fNewLength > 1 ? fNewLength : 1;
    return true;
}

void ResizeClipCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fClip))
        c->lengthFrames = fOldLength;
}

// --- SetClipFadeCommand -----------------------------------------------

bool SetClipFadeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOldIn = c->fadeInFrames;
    fOldOut = c->fadeOutFrames;
    c->fadeInFrames  = fIn  < 0 ? 0 : fIn;
    c->fadeOutFrames = fOut < 0 ? 0 : fOut;
    return true;
}

void SetClipFadeCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fClip)) {
        c->fadeInFrames  = fOldIn;
        c->fadeOutFrames = fOldOut;
    }
}

// --- SetActiveTakeCommand ---------------------------------------------

bool SetActiveTakeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* target = t->FindClip(fClip);
    if (!target || target->takeGroup == 0) return false;
    const int group = target->takeGroup;
    fOld.clear();
    for (Clip& c : t->clips) {
        if (c.takeGroup != group) continue;
        fOld.push_back({c.id, c.takeActive});
        c.takeActive = (c.id == fClip);
    }
    return true;
}

void SetActiveTakeCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    for (const auto& pr : fOld)
        if (Clip* c = t->FindClip(pr.first))
            c->takeActive = pr.second;
}

// --- SetActiveMidiTakeCommand -----------------------------------------

bool SetActiveMidiTakeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* target = t->FindMidiClip(fClip);
    if (!target || target->takeGroup == 0) return false;
    const int group = target->takeGroup;
    fOld.clear();
    for (MidiClip& c : t->midiClips) {
        if (c.takeGroup != group) continue;
        fOld.push_back({c.id, c.takeActive});
        c.takeActive = (c.id == fClip);
    }
    return true;
}

void SetActiveMidiTakeCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    for (const auto& pr : fOld)
        if (MidiClip* c = t->FindMidiClip(pr.first))
            c->takeActive = pr.second;
}

// --- SetClipGainCommand -----------------------------------------------

bool SetClipGainCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->gain;
    c->gain = fGain < 0.0f ? 0.0f : fGain;
    return true;
}

void SetClipGainCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (t)
        if (Clip* c = t->FindClip(fClip))
            c->gain = fOld;
}

// --- Clip depth commands (M2.5) ----------------------------------------

bool SetClipNameCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->name;
    c->name = fNew;
    return true;
}

void SetClipNameCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (t)
        if (Clip* c = t->FindClip(fClip))
            c->name = fOld;
}

bool SetClipColorCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->colorIndex;
    c->colorIndex = fNew;
    return true;
}

void SetClipColorCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (t)
        if (Clip* c = t->FindClip(fClip))
            c->colorIndex = fOld;
}

bool SetClipMuteCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    if (fMidi) {
        MidiClip* c = t->FindMidiClip(fClip);
        if (!c) return false;
        fOld = c->muted;
        c->muted = fNew;
        return true;
    }
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->muted;
    c->muted = fNew;
    return true;
}

void SetClipMuteCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (fMidi) {
        if (MidiClip* c = t->FindMidiClip(fClip)) c->muted = fOld;
    } else if (Clip* c = t->FindClip(fClip)) {
        c->muted = fOld;
    }
}

bool SetClipFadeShapeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->fadeShape;
    c->fadeShape = fNew;
    return true;
}

void SetClipFadeShapeCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (t)
        if (Clip* c = t->FindClip(fClip))
            c->fadeShape = fOld;
}

// --- RangeDeleteCommand / RangeInsertSilenceCommand /
//     RangeRippleDeleteCommand (M2.4) ------------------------------------
//
// All three range commands rewrite whole clip lists per track, so their exact
// inverse is the list as it was — that is what they snapshot. `trimFade` and
// the split geometry (left keeps the id, the right piece gets a fresh one and
// the source offset advanced) match what Scissors/Trim already produce, so a
// range edit leaves the same shapes a manual edit would.

bool RangeDeleteCommand::Do(Project& p) {
    fSaved.clear();
    if (fB <= fA) return false;
    bool any = false;
    for (Track& t : p.Tracks()) {
        bool changed = false;
        std::vector<Clip> clips;
        std::vector<MidiClip> midi;
        clips.reserve(t.clips.size());
        midi.reserve(t.midiClips.size());

        for (const Clip& c : t.clips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (c.lengthFrames <= 0
                || RangeOverlap(cs, c.lengthFrames, fA, fB) <= 0) {
                clips.push_back(c);
                continue;
            }
            changed = true;
            if (cs >= fA && ce <= fB)
                continue;                       // wholly inside: gone
            if (cs < fA && ce > fB) {           // covers the range: split
                Clip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                clips.push_back(left);

                Clip right = c;
                right.id = p.NextClipId();      // never reused; safe across undo
                right.startFrame   = fB;
                right.lengthFrames = ce - fB;
                right.sourceOffset = c.sourceOffset + (fB - cs);
                right.fadeInFrames  = TrimFade(c.fadeInFrames, fB - cs,
                                               right.lengthFrames);
                right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                               right.lengthFrames);
                clips.push_back(right);
                continue;
            }
            if (cs < fA) {                      // straddles the start: trim
                Clip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                clips.push_back(left);
                continue;
            }
            // Straddles the end: keep the part after the range.
            Clip right = c;
            right.startFrame   = fB;
            right.lengthFrames = ce - fB;
            right.sourceOffset = c.sourceOffset + (fB - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fB - cs,
                                          right.lengthFrames);
            clips.push_back(right);
        }

        for (const MidiClip& c : t.midiClips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (c.lengthFrames <= 0
                || RangeOverlap(cs, c.lengthFrames, fA, fB) <= 0) {
                midi.push_back(c);
                continue;
            }
            changed = true;
            if (cs >= fA && ce <= fB)
                continue;
            if (cs < fA && ce > fB) {
                // The region is a non-destructive window: the left half keeps
                // its content and just narrows, and the right half's content is
                // rebased so the music keeps its absolute timeline position.
                MidiClip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                midi.push_back(left);

                MidiClip right = c;
                right.id = p.NextClipId();
                right.startFrame   = fB;
                right.lengthFrames = ce - fB;
                RebaseMidiContent(right, fB - cs);
                right.fadeInFrames  = TrimFade(c.fadeInFrames, fB - cs,
                                               right.lengthFrames);
                right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                               right.lengthFrames);
                midi.push_back(right);
                continue;
            }
            if (cs < fA) {
                MidiClip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                midi.push_back(left);
                continue;
            }
            MidiClip right = c;
            right.startFrame   = fB;
            right.lengthFrames = ce - fB;
            RebaseMidiContent(right, fB - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fB - cs,
                                          right.lengthFrames);
            midi.push_back(right);
        }

        if (changed) {
            fSaved.push_back({ t.id, t.clips, t.midiClips });
            t.clips     = std::move(clips);
            t.midiClips = std::move(midi);
            any = true;
        }
    }
    return any;
}

void RangeDeleteCommand::Undo(Project& p) {
    for (const Saved& s : fSaved)
        if (Track* t = p.FindTrack(s.track)) {
            t->clips     = s.clips;
            t->midiClips = s.midi;
        }
}

bool RangeInsertSilenceCommand::Do(Project& p) {
    fSaved.clear();
    const Frame len = fB - fA;
    if (len <= 0) return false;
    bool any = false;
    for (Track& t : p.Tracks()) {
        bool changed = false;
        std::vector<Clip> clips;
        std::vector<MidiClip> midi;
        clips.reserve(t.clips.size() + 1);
        midi.reserve(t.midiClips.size() + 1);

        for (const Clip& c : t.clips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (ce <= fA) {                 // wholly before the insert point
                clips.push_back(c);
                continue;
            }
            changed = true;
            if (cs >= fA) {                 // at/after it: shift right
                Clip n = c;
                n.startFrame = cs + len;
                clips.push_back(n);
                continue;
            }
            // Straddles the point: split there, shift the right half.
            Clip left = c;
            left.lengthFrames = fA - cs;
            left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                                 left.lengthFrames);
            clips.push_back(left);

            Clip right = c;
            right.id = p.NextClipId();
            right.startFrame   = fA + len;
            right.lengthFrames = ce - fA;
            right.sourceOffset = c.sourceOffset + (fA - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fA - cs,
                                          right.lengthFrames);
            right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                           right.lengthFrames);
            clips.push_back(right);
        }

        for (const MidiClip& c : t.midiClips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (ce <= fA) {
                midi.push_back(c);
                continue;
            }
            changed = true;
            if (cs >= fA) {
                MidiClip n = c;
                n.startFrame = cs + len;
                midi.push_back(n);
                continue;
            }
            MidiClip left = c;
            left.lengthFrames = fA - cs;
            left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                                 left.lengthFrames);
            midi.push_back(left);

            MidiClip right = c;
            right.id = p.NextClipId();
            right.startFrame   = fA + len;
            right.lengthFrames = ce - fA;
            RebaseMidiContent(right, fA - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fA - cs,
                                          right.lengthFrames);
            right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                           right.lengthFrames);
            midi.push_back(right);
        }

        if (changed) {
            fSaved.push_back({ t.id, t.clips, t.midiClips });
            t.clips     = std::move(clips);
            t.midiClips = std::move(midi);
            any = true;
        }
    }
    return any;
}

void RangeInsertSilenceCommand::Undo(Project& p) {
    for (const Saved& s : fSaved)
        if (Track* t = p.FindTrack(s.track)) {
            t->clips     = s.clips;
            t->midiClips = s.midi;
        }
}

// RangeRippleDeleteCommand: Delete Range's pass over every track, then Insert
// Silence's ripple with the sign reversed. The clear runs first, into scratch
// lists, because the failure rule is Delete Range's alone: a range no clip
// intersects is not a command, and the leftward ripple of the clips that merely
// sit after it must not turn that refusal into a mutation the stack never
// recorded. Only once something was cleared is the ripple applied and the
// lists committed, so Undo's snapshot of the untouched lists is exact.
bool RangeRippleDeleteCommand::Do(Project& p) {
    fSaved.clear();
    const Frame len = fB - fA;
    if (len <= 0) return false;
    struct Rebuilt {
        TrackId               track = kInvalidTrackId;
        std::vector<Clip>     clips;
        std::vector<MidiClip> midi;
        bool                  erased = false;   // the clear changed this track
        bool                  moved  = false;   // the ripple changed it
    };
    std::vector<Rebuilt> rebuilt;
    rebuilt.reserve(p.Tracks().size());
    bool any = false;

    for (Track& t : p.Tracks()) {
        Rebuilt rb;
        rb.track = t.id;
        rb.clips.reserve(t.clips.size());
        rb.midi.reserve(t.midiClips.size());

        // The clear: identical to RangeDeleteCommand's (the same split
        // geometry, the same TrimFade rules, the same region-is-a-window
        // rebasing for MIDI).
        for (const Clip& c : t.clips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (c.lengthFrames <= 0
                || RangeOverlap(cs, c.lengthFrames, fA, fB) <= 0) {
                rb.clips.push_back(c);
                continue;
            }
            rb.erased = true;
            if (cs >= fA && ce <= fB)
                continue;                       // wholly inside: gone
            if (cs < fA && ce > fB) {           // covers the range: split
                Clip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                rb.clips.push_back(left);

                Clip right = c;
                right.id = p.NextClipId();      // never reused; safe across undo
                right.startFrame   = fB;
                right.lengthFrames = ce - fB;
                right.sourceOffset = c.sourceOffset + (fB - cs);
                right.fadeInFrames  = TrimFade(c.fadeInFrames, fB - cs,
                                               right.lengthFrames);
                right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                               right.lengthFrames);
                rb.clips.push_back(right);
                continue;
            }
            if (cs < fA) {                      // straddles the start: trim
                Clip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                rb.clips.push_back(left);
                continue;
            }
            // Straddles the end: keep the part after the range.
            Clip right = c;
            right.startFrame   = fB;
            right.lengthFrames = ce - fB;
            right.sourceOffset = c.sourceOffset + (fB - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fB - cs,
                                          right.lengthFrames);
            rb.clips.push_back(right);
        }

        for (const MidiClip& c : t.midiClips) {
            const Frame cs = c.startFrame;
            const Frame ce = cs + c.lengthFrames;
            if (c.lengthFrames <= 0
                || RangeOverlap(cs, c.lengthFrames, fA, fB) <= 0) {
                rb.midi.push_back(c);
                continue;
            }
            rb.erased = true;
            if (cs >= fA && ce <= fB)
                continue;
            if (cs < fA && ce > fB) {
                MidiClip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                rb.midi.push_back(left);

                MidiClip right = c;
                right.id = p.NextClipId();
                right.startFrame   = fB;
                right.lengthFrames = ce - fB;
                RebaseMidiContent(right, fB - cs);
                right.fadeInFrames  = TrimFade(c.fadeInFrames, fB - cs,
                                               right.lengthFrames);
                right.fadeOutFrames = TrimFade(c.fadeOutFrames, 0,
                                               right.lengthFrames);
                rb.midi.push_back(right);
                continue;
            }
            if (cs < fA) {
                MidiClip left = c;
                left.lengthFrames = fA - cs;
                left.fadeOutFrames = TrimFade(c.fadeOutFrames, ce - fA,
                                              left.lengthFrames);
                rb.midi.push_back(left);
                continue;
            }
            MidiClip right = c;
            right.startFrame   = fB;
            right.lengthFrames = ce - fB;
            RebaseMidiContent(right, fB - cs);
            right.fadeInFrames = TrimFade(c.fadeInFrames, fB - cs,
                                          right.lengthFrames);
            rb.midi.push_back(right);
        }

        // The ripple, over what the clear left behind: everything that now
        // starts at or after `b` moves left by the range's length, so the part
        // of a clip that straddled `b` lands on `a` and the hole closes. A
        // clip that started inside the range was trimmed or split above, so
        // none of these can go negative; the clamp is the same guard the
        // nudge keeps for a clip pushed past the timeline's start.
        for (Clip& c : rb.clips) {
            if (c.startFrame < fB) continue;
            c.startFrame = std::max<Frame>(Frame(0), c.startFrame - len);
            rb.moved = true;
        }
        for (MidiClip& c : rb.midi) {
            if (c.startFrame < fB) continue;
            c.startFrame = std::max<Frame>(Frame(0), c.startFrame - len);
            rb.moved = true;
        }

        any |= rb.erased;
        rebuilt.push_back(std::move(rb));
    }
    // Nothing was cleared: the scratch lists are dropped, the model untouched.
    if (!any) return false;

    for (Rebuilt& rb : rebuilt) {
        if (!rb.erased && !rb.moved) continue;   // this track never changed
        Track* t = p.FindTrack(rb.track);
        if (!t) continue;
        fSaved.push_back({ t->id, t->clips, t->midiClips });
        t->clips     = std::move(rb.clips);
        t->midiClips = std::move(rb.midi);
    }
    return true;
}

void RangeRippleDeleteCommand::Undo(Project& p) {
    for (const Saved& s : fSaved)
        if (Track* t = p.FindTrack(s.track)) {
            t->clips     = s.clips;
            t->midiClips = s.midi;
        }
}

// --- SetTempoCommand / SetMasterGainCommand / SetSoloSafeCommand -------

bool SetTempoCommand::Do(Project& p) {
    if (!fCaptured) {
        fOldBpm    = p.tempoBPM;
        const TempoChange& t0 = p.tempoMap.Tempos().front();
        fOldMapBpm = t0.bpm;
        fOldRamp   = t0.ramp;
        fCaptured  = true;
    }
    p.tempoBPM = fBpm;
    p.tempoMap.sampleRate = p.sampleRate;   // the map's rate follows the project
    p.tempoMap.SetTempoAt(0, fBpm);
    return true;
}

void SetTempoCommand::Undo(Project& p) {
    p.tempoBPM = fOldBpm;
    p.tempoMap.SetTempoAt(0, fOldMapBpm, fOldRamp);
}

bool SetMasterGainCommand::Do(Project& p) {
    // Captured once: Do re-runs on redo, and Undo must return to the ORIGIN of
    // the drag (the value before the first post), which the coalescing above
    // keeps referring to.
    if (!fCaptured) {
        fOld = p.masterGain;
        fCaptured = true;
    }
    p.masterGain = fGain;
    return true;
}

void SetMasterGainCommand::Undo(Project& p) {
    p.masterGain = fOld;
}

bool SetSoloSafeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->soloSafe;
    t->soloSafe = fSafe;
    return true;
}

void SetSoloSafeCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->soloSafe = fOld;
}

// --- RelinkMediaCommand -----------------------------------------------

bool RelinkMediaCommand::Do(Project& p) {
    fOld.clear();
    for (const RelinkEntry& e : fNew) {
        Track* t = p.FindTrack(e.track);
        if (!t) continue;
        Clip* c = t->FindClip(e.clip);
        if (!c) continue;
        fOld.push_back(RelinkEntry{ e.track, e.clip, c->sourcePath });
        c->sourcePath = e.newPath;
    }
    // Nothing applicable is still a "success": the stack entry is harmless and
    // the caller has already reported what it could not do.
    return true;
}

void RelinkMediaCommand::Undo(Project& p) {
    for (const RelinkEntry& e : fOld) {
        Track* t = p.FindTrack(e.track);
        if (!t) continue;
        if (Clip* c = t->FindClip(e.clip))
            c->sourcePath = e.newPath;   // in fOld, newPath holds the OLD path
    }
}

// --- SetSendsCommand --------------------------------------------------

bool SetSendsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    // Drop invalid sends: a send to nothing, or a self-send (would loop).
    std::vector<Send> clean;
    clean.reserve(fNew.size());
    for (const Send& s : fNew)
        if (s.dest != kInvalidTrackId && s.dest != fTrack)
            clean.push_back(s);
    fNew.swap(clean);
    fOld = t->sends;
    t->sends = fNew;
    return true;
}

void SetSendsCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        t->sends = fOld;
}

// --- MoveTrackCommand -------------------------------------------------

bool MoveTrackCommand::Do(Project& p) {
    const int from = p.IndexOfTrack(fTrack);
    if (from < 0) return false;
    int to = from + fDelta;
    if (to < 0 || to >= (int)p.Tracks().size()) return false;   // at the edge
    fFrom = (size_t)from;
    fTo   = (size_t)to;
    return p.MoveTrack(fFrom, fTo);
}

void MoveTrackCommand::Undo(Project& p) {
    p.MoveTrack(fTo, fFrom);   // move it back
}

// --- SetAutoLaneCommand -----------------------------------------------

bool SetAutoLaneCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    AutomationLane& lane = (fKind == AutoLaneKind::Gain) ? t->gainAuto
                                                         : t->panAuto;
    fOld = lane;
    lane = fNew;
    return true;
}

void SetAutoLaneCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    ((fKind == AutoLaneKind::Gain) ? t->gainAuto : t->panAuto) = fOld;
}

// --- SetFxAutoLaneCommand ---------------------------------------------

bool SetFxAutoLaneCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t || fIdx < 0 || fIdx >= (int)t->fxAuto.size()) return false;
    fOld = t->fxAuto[(size_t)fIdx].lane;
    t->fxAuto[(size_t)fIdx].lane = fNew;
    return true;
}
void SetFxAutoLaneCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (t && fIdx >= 0 && fIdx < (int)t->fxAuto.size())
        t->fxAuto[(size_t)fIdx].lane = fOld;
}

// --- SetAutoModeCommand -----------------------------------------------

bool SetAutoModeCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->autoMode;
    t->autoMode = ClampAutoMode((int)fNew);
    return true;
}

void SetAutoModeCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->autoMode = fOld;
}

// --- SetFxCommand -----------------------------------------------------

bool SetFxCommand::Do(Project& p) {
    std::vector<EffectDesc>* dst = nullptr;
    if (fMaster) dst = &p.masterFx;
    else if (Track* t = p.FindTrack(fTrack)) dst = &t->fx;
    if (!dst) return false;
    fOld = *dst;
    if (!fMaster) fOldLearn = p.midiLearn;
    *dst = fNew;
    // An insert that moved follows its learn binding; one that is gone takes
    // the binding with it (only track chains carry learn targets).
    if (!fMaster) ReconcileFxMidiBindings(p, fTrack, fOld, fNew);
    return true;
}
void SetFxCommand::Undo(Project& p) {
    if (fMaster) { p.masterFx = fOld; return; }
    if (Track* t = p.FindTrack(fTrack)) t->fx = fOld;
    p.midiLearn = fOldLearn;
}

bool SetFxBypassCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t || fIndex < 0 || fIndex >= (int)t->fx.size())
        return false;   // no such slot: not an edit, so nothing to undo either
    fOld = t->fx[(size_t)fIndex].bypassed;
    t->fx[(size_t)fIndex].bypassed = fNew;
    return true;
}
void SetFxBypassCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t || fIndex < 0 || fIndex >= (int)t->fx.size()) return;
    t->fx[(size_t)fIndex].bypassed = fOld;
}

// --- Markers ----------------------------------------------------------

bool AddMarkerCommand::Do(Project& p) {
    size_t i = 0;
    while (i < p.markers.size() && p.markers[i].frame < fFrame) i++;
    fIndex = (int)i;
    p.markers.insert(p.markers.begin() + i, Marker{fFrame, fName});
    return true;
}
void AddMarkerCommand::Undo(Project& p) {
    if (fIndex >= 0 && fIndex < (int)p.markers.size())
        p.markers.erase(p.markers.begin() + fIndex);
}

bool RemoveMarkerCommand::Do(Project& p) {
    for (size_t i = 0; i < p.markers.size(); i++)
        if (p.markers[i].frame == fFrame
            && (!fHasName || p.markers[i].name == fName)) {
            fRemoved = p.markers[i];
            fIndex   = (int)i;
            p.markers.erase(p.markers.begin() + i);
            return true;
        }
    return false;
}
void RemoveMarkerCommand::Undo(Project& p) {
    if (fIndex >= 0 && fIndex <= (int)p.markers.size())
        p.markers.insert(p.markers.begin() + fIndex, fRemoved);
}

bool RenameMarkerCommand::Do(Project& p) {
    for (size_t i = 0; i < p.markers.size(); i++)
        if (p.markers[i].frame == fFrame
            && (!fHasMatch || p.markers[i].name == fOldMatch)) {
            fOld = p.markers[i].name;
            fIndex = (int)i;
            p.markers[i].name = fNew;
            return true;
        }
    return false;
}
void RenameMarkerCommand::Undo(Project& p) {
    // Rename never reorders (frame unchanged), so the index is stable.
    if (fIndex >= 0 && fIndex < (int)p.markers.size())
        p.markers[fIndex].name = fOld;
}

// The marker lane's drag: one undo step for the whole gesture. Remove and
// re-insert, because a move across another marker has to leave the vector
// sorted (every reader assumes it is: JumpToMarker walks it in order).
bool MoveMarkerCommand::Do(Project& p) {
    for (std::size_t i = 0; i < p.markers.size(); ++i) {
        if (p.markers[i].frame != fOldFrame) continue;
        // The name tells two markers on one frame apart; with none given, the
        // first at that frame is the one (RemoveMarkerCommand's rule).
        if (!fName.empty() && p.markers[i].name != fName) continue;
        fMoved    = p.markers[i];       // the old frame and name, for Undo
        fOldIndex = (int)i;
        p.markers.erase(p.markers.begin() + (std::ptrdiff_t)i);
        break;
    }
    if (fOldIndex < 0) return false;
    std::size_t at = 0;
    while (at < p.markers.size() && p.markers[at].frame < fNewFrame) ++at;
    p.markers.insert(p.markers.begin() + (std::ptrdiff_t)at,
                     Marker{fNewFrame, fMoved.name});
    fNewIndex = (int)at;
    return true;
}
void MoveMarkerCommand::Undo(Project& p) {
    if (fNewIndex < 0 || fNewIndex >= (int)p.markers.size()) return;
    p.markers.erase(p.markers.begin() + (std::ptrdiff_t)fNewIndex);
    if (fOldIndex >= 0 && fOldIndex <= (int)p.markers.size())
        p.markers.insert(p.markers.begin() + (std::ptrdiff_t)fOldIndex, fMoved);
}

// --- SetTrackInputCommand ---------------------------------------------

bool SetTrackInputCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->input;
    t->input = fNew;
    return true;
}

// --- SetTrackChannelsCommand (M5) -------------------------------------

bool SetTrackChannelsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->channels;
    t->channels = fNew;
    return true;
}

void SetTrackChannelsCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->channels = fOld;
}
void SetTrackInputCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->input = fOld;
}

// --- SetInstrumentCommand ---------------------------------------------

// The chain a command addresses, or null when the target is gone. Both halves
// of SetFxParamCommand go through here so Do and Undo cannot disagree about
// which chain was meant.
static std::vector<EffectDesc>* FxChainFor(Project& p, TrackId track, bool master) {
    if (master) return &p.masterFx;
    Track* t = p.FindTrack(track);
    return t ? &t->fx : nullptr;
}

bool SetFxParamCommand::Do(Project& p) {
    std::vector<EffectDesc>* chain = FxChainFor(p, fTrack, fMaster);
    if (!chain || fIndex < 0 || fIndex >= (int)chain->size()) return false;
    EffectDesc& d = (*chain)[(size_t)fIndex];
    fOld.clear();
    for (const SlotValue& sv : fNew) {
        // A slot past the end of this descriptor is a plugin whose port count
        // changed under a saved project, not an edit worth recording.
        if (sv.slot < 0 || (size_t)sv.slot >= d.params.size()) continue;
        fOld.push_back({ sv.slot, d.params[(size_t)sv.slot] });
        d.params[(size_t)sv.slot] = sv.value;
    }
    // Nothing landed: report failure so the stack does not push an empty step
    // (CommandStack skips a command whose Do returns false).
    return !fOld.empty();
}
bool SetMidiLearnCommand::Do(Project& p) {
    fOld = p.midiLearn;
    p.midiLearn = fNew;
    return true;
}
void SetMidiLearnCommand::Undo(Project& p) {
    p.midiLearn = fOld;
}

void SetFxParamCommand::Undo(Project& p) {
    std::vector<EffectDesc>* chain = FxChainFor(p, fTrack, fMaster);
    if (!chain || fIndex < 0 || fIndex >= (int)chain->size()) return;
    EffectDesc& d = (*chain)[(size_t)fIndex];
    // Reverse: a command may carry the same slot twice (no sender does today,
    // but nothing prevents it), and fOld then holds the value from before the
    // FIRST write followed by the one from before the second. Undoing in order
    // would leave the first entry's value behind; undoing in reverse restores
    // what the slot held before the command ran.
    for (size_t i = fOld.size(); i > 0; --i) {
        const SlotValue& sv = fOld[i - 1];
        if (sv.slot >= 0 && (size_t)sv.slot < d.params.size())
            d.params[(size_t)sv.slot] = sv.value;
    }
}

bool SetInstrumentCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->instrument;
    t->instrument = fNew;
    return true;
}
void SetInstrumentCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->instrument = fOld;
}

// --- SetMidiClipNotesCommand ------------------------------------------

bool TrimClipFrontCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    if (fMidi) {
        MidiClip* c = t->FindMidiClip(fClip);
        if (!c) return false;
        fOldStart  = c->startFrame;
        fOldLen    = c->lengthFrames;
        fOldNotes  = c->notes;
        fOldEvents = c->events;
        // A MIDI region's notes and controllers are CLIP-relative, so moving
        // the start without rebasing them drags the music along with the edge:
        // trimming 100 ms off the front would move every note 100 ms later. The
        // audio equivalent is sourceOffset below, and this is the same bug.
        RebaseMidiContent(*c, fNewStart - fOldStart);
        c->startFrame   = fNewStart;
        c->lengthFrames = fNewLen;
        ResortMidiClips(*t);   // startFrame is the sort key; c dangles now
        return true;
    }
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOldStart = c->startFrame;
    fOldLen   = c->lengthFrames;
    fOldSrc   = c->sourceOffset;
    c->startFrame   = fNewStart;
    c->lengthFrames = fNewLen;
    c->sourceOffset = fNewSrc;
    ResortClips(*t);           // startFrame is the sort key; c dangles now
    return true;
}
void TrimClipFrontCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (fMidi) {
        if (MidiClip* c = t->FindMidiClip(fClip)) {
            c->startFrame   = fOldStart;
            c->lengthFrames = fOldLen;
            c->notes        = fOldNotes;    // exact, not a reverse rebase
            c->events       = fOldEvents;
            ResortMidiClips(*t);
        }
        return;
    }
    if (Clip* c = t->FindClip(fClip)) {
        c->startFrame   = fOldStart;
        c->lengthFrames = fOldLen;
        c->sourceOffset = fOldSrc;
        ResortClips(*t);
    }
}

bool SetMidiClipNotesCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fOld    = c->notes;
    fOldLen = c->lengthFrames;
    c->notes = fNew;

    // Grow to cover anything drawn past the end. Only ever GROW: shrinking to
    // fit would silently trim a region the user had deliberately made longer
    // than its notes (trailing space before the next region, a held tail), and
    // the length is theirs to set by dragging the edge.
    Frame end = 0;
    for (const MidiNote& n : c->notes) {
        const Frame e = n.startFrame + (n.lengthFrames > 0 ? n.lengthFrames : 1);
        if (e > end) end = e;
    }
    if (end > c->lengthFrames) c->lengthFrames = end;
    return true;
}
void SetMidiClipNotesCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (MidiClip* c = t->FindMidiClip(fClip)) {
            c->notes        = fOld;
            c->lengthFrames = fOldLen;
        }
}

bool ApplyMidiOpCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fOld = c->notes;
    c->notes = fNew;
    return true;   // length untouched: a transform must not resize the region
}
void ApplyMidiOpCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (MidiClip* c = t->FindMidiClip(fClip))
            c->notes = fOld;
}

bool SetMidiClipEventsCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    MidiClip* c = t->FindMidiClip(fClip);
    if (!c) return false;
    fOld = c->events;
    c->events = fNew;
    return true;
}
void SetMidiClipEventsCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack))
        if (MidiClip* c = t->FindMidiClip(fClip))
            c->events = fOld;
}

// --- SetClipStretchCommand (M7.2) -------------------------------------

bool SetClipStretchCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOldLength = c->lengthFrames;
    fOldRatio  = c->stretchRatio;
    fOldPitch  = c->pitchSemis;
    // The same floor ResizeClipCommand applies: a clip is never zero-length,
    // because zero source frames consumed is not a stretch, it is a hole.
    c->lengthFrames = fNewLength > 1 ? fNewLength : 1;
    c->stretchRatio = ClampStretchRatio(fNewRatio);
    c->pitchSemis   = ClampPitchSemis(fNewPitch);
    return true;
}

void SetClipStretchCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fClip)) {
        c->lengthFrames = fOldLength;
        c->stretchRatio = fOldRatio;
        c->pitchSemis   = fOldPitch;
    }
}

// --- SetClipPitchCommand (package 64) ---------------------------------

bool SetClipPitchCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    Clip* c = t->FindClip(fClip);
    if (!c) return false;
    fOld = c->pitchSemis;
    c->pitchSemis = ClampPitchSemis(fNew);
    return true;
}

void SetClipPitchCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return;
    if (Clip* c = t->FindClip(fClip)) c->pitchSemis = fOld;
}

// --- SetTrackColor / SetTrackHeight -----------------------------------

bool SetTrackColorCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->colorIndex;
    t->colorIndex = fNew;
    return true;
}
void SetTrackColorCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->colorIndex = fOld;
}

bool SetTrackHeightCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->height;
    t->height = fNew < 24 ? 24 : fNew;   // match ProjectIO's load floor (24)
    return true;
}
void SetTrackHeightCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->height = fOld;
}

// --- SetTrackCollapsed / DuplicateTrack (M2.6) ------------------------

bool SetTrackCollapsedCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    fOld = t->collapsed;
    t->collapsed = fNew;
    return true;
}
void SetTrackCollapsedCommand::Undo(Project& p) {
    if (Track* t = p.FindTrack(fTrack)) t->collapsed = fOld;
}

// Every clip and region gets a fresh id, including the ones stashed by Freeze
// (they become live clips again on Unfreeze, so they must be unique too).
void DuplicateTrackCommand::FreshenClipIds(Project& p, Track& t) {
    for (Clip& c : t.clips)         c.id = p.NextClipId();
    for (MidiClip& c : t.midiClips) c.id = p.NextClipId();
    for (Clip& c : t.freezeClips)   c.id = p.NextClipId();
    for (MidiClip& c : t.freezeMidi) c.id = p.NextClipId();
}

bool DuplicateTrackCommand::Do(Project& p) {
    const Track* src = p.FindTrack(fTrack);
    if (!src) return false;
    if (!fBuilt) {
        // Built ONCE and reused on redo: the clip ids are allocated here, and a
        // redo that re-allocated them would leave every id-addressed selection
        // and clipboard item pointing at nothing.
        fBuilt = true;
        fCreatedId = p.NextTrackId();
        fCopy = *src;
        fCopy.id   = fCreatedId;
        fCopy.name = src->name + " copy";
        FreshenClipIds(p, fCopy);
    }
    const int at = p.IndexOfTrack(fTrack);
    if (at < 0) return false;
    fIndex = at + 1;                        // directly after the source
    return p.InsertTrack((size_t)fIndex, fCopy);
}
void DuplicateTrackCommand::Undo(Project& p) {
    p.RemoveTrack(fCreatedId);
}

bool FreezeTrackCommand::Do(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t) return false;
    if (fFreeze && t->frozen) return false;    // already frozen
    if (!fFreeze && !t->frozen) return false;  // nothing to unfreeze

    // Snapshot every field this command touches, so Undo restores exactly.
    fSType        = t->type;
    fSClips       = t->clips;
    fSMidi        = t->midiClips;
    fSFx          = t->fx;
    fSGain        = t->gain;
    fSPan         = t->pan;
    fSFrozen      = t->frozen;
    fSFreezeClips = t->freezeClips;
    fSFreezeMidi  = t->freezeMidi;
    fSFreezeFx    = t->freezeFx;
    fSFreezeGain  = t->freezeGain;
    fSFreezePan   = t->freezePan;
    fSFreezeType  = t->freezeType;
    fOldLearn     = p.midiLearn;
    fCaptured     = true;

    if (fFreeze) {
        // Stash the pre-freeze content, then install the rendered clip as the
        // sole content with a flat unity fader and no inserts (all baked in).
        t->freezeClips = t->clips;
        t->freezeMidi  = t->midiClips;
        t->freezeFx    = t->fx;
        t->freezeGain  = t->gain;
        t->freezePan   = t->pan;
        t->freezeType  = t->type;

        t->clips.assign(1, fFrozenClip);
        t->midiClips.clear();
        std::vector<EffectDesc> before = t->fx;
        t->fx.clear();
        ReconcileFxMidiBindings(p, fTrack, before, t->fx);
        t->gain = 1.0f;
        t->pan  = 0.0f;
        t->type = TrackType::Audio;
        t->frozen = true;
    } else {
        // Restore from the stash and drop it.
        t->clips     = t->freezeClips;
        t->midiClips = t->freezeMidi;
        t->fx        = t->freezeFx;
        t->gain      = t->freezeGain;
        t->pan       = t->freezePan;
        t->type      = t->freezeType;
        t->frozen    = false;
        t->freezeClips.clear();
        t->freezeMidi.clear();
        t->freezeFx.clear();
    }
    return true;
}

void FreezeTrackCommand::Undo(Project& p) {
    Track* t = p.FindTrack(fTrack);
    if (!t || !fCaptured) return;
    t->type         = fSType;
    t->clips        = fSClips;
    t->midiClips    = fSMidi;
    t->fx           = fSFx;
    t->gain         = fSGain;
    t->pan          = fSPan;
    t->frozen       = fSFrozen;
    t->freezeClips  = fSFreezeClips;
    t->freezeMidi   = fSFreezeMidi;
    t->freezeFx     = fSFreezeFx;
    t->freezeGain   = fSFreezeGain;
    t->freezePan    = fSFreezePan;
    t->freezeType   = fSFreezeType;
    p.midiLearn     = fOldLearn;
}

// --- the Project Settings window's edits (M3.6) -----------------------------

bool SetMeterCommand::Do(Project& p) {
    if (!fCaptured) {
        fOldNum = p.timeSig.numerator;
        fOldDenom = p.timeSig.denominator;
        const MeterChange& m0 = p.tempoMap.Meters().front();
        fOldMapNum = m0.num;
        fOldMapDenom = m0.denom;
        fCaptured = true;
    }
    p.timeSig.numerator   = fNum > 0 ? fNum : 1;
    p.timeSig.denominator = fDenom > 0 ? fDenom : 1;
    p.tempoMap.sampleRate = p.sampleRate;
    p.tempoMap.SetMeterAt(0, p.timeSig.numerator, p.timeSig.denominator);
    return true;
}

void SetMeterCommand::Undo(Project& p) {
    p.timeSig.numerator   = fOldNum;
    p.timeSig.denominator = fOldDenom;
    p.tempoMap.SetMeterAt(0, fOldMapNum, fOldMapDenom);
}

bool SetProjectNotesCommand::Do(Project& p) {
    if (!fCaptured) {
        fOld = p.notes;
        fCaptured = true;
    }
    p.notes = fNotes;
    return true;
}

void SetProjectNotesCommand::Undo(Project& p) {
    p.notes = fOld;
}

bool SetSampleRateCommand::Do(Project& p) {
    if (!(fNewRate > 0.0)) return false;
    if (!(p.sampleRate > 0.0)) return false;   // nothing to rescale FROM
    // Captured once: a redo re-runs Do() from the state Undo() restored, so
    // the origin is the same every time.
    if (!fCaptured) {
        fBefore = p;
        fCaptured = true;
    }

    // The media first, while the clips still name the old files: every DISTINCT
    // source is converted once, then the clips that used it follow. A file that
    // cannot be converted keeps the clip where it is -- the engine plays any
    // source rate at the right pitch, so nothing is broken by leaving it.
    fResampled.clear();
    if (fResample) {
        std::map<std::string, std::string> rewritten;
        for (const Track& t : p.Tracks()) {
            for (const Clip& c : t.clips) {
                if (c.sourcePath.empty()) continue;
                if (rewritten.find(c.sourcePath) != rewritten.end()) continue;
                std::string err;
                const std::string out =
                    ResampleMediaFile(c.sourcePath, fNewRate, &err);
                if (out.empty()) {
                    std::fprintf(stderr,
                                 "daw: %s stays at its own rate (%s)\n",
                                 c.sourcePath.c_str(),
                                 err.empty() ? "not converted" : err.c_str());
                }
                rewritten.emplace(c.sourcePath, out);
            }
        }
        for (Track& t : p.Tracks()) {
            for (Clip& c : t.clips) {
                const auto it = rewritten.find(c.sourcePath);
                if (it == rewritten.end() || it->second.empty()) continue;
                c.sourcePath = it->second;
            }
        }
        for (const auto& kv : rewritten)
            if (!kv.second.empty()) fResampled.push_back(kv);
    }

    // Then the timeline: frames are samples at the project's rate, so the
    // ratio moves every position, length and anchor with the rate.
    ScaleProjectTimebase(p, fNewRate / p.sampleRate);
    p.sampleRate = fNewRate;
    p.tempoMap.sampleRate = fNewRate;
    return true;
}

void SetSampleRateCommand::Undo(Project& p) {
    // The whole project, so the undo is exact whatever the ratio rounded to
    // (and whatever the resample did to the clip paths).
    p = fBefore;
}

} // namespace daw
