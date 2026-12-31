// Concrete edit commands. Each captures enough state in Do() to reverse
// itself exactly in Undo(). This starter set proves the pattern across the
// three mutation shapes: create, delete-implied, and property change.
#pragma once

#include "Command.h"
#include "ClipStretch.h"   // ClampPitchSemis (the pitch command's range)

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace daw {

// Add a new track. Allocates a fresh id via Project::NextTrackId in Do()
// and stores it so Undo() can remove exactly this track.
class AddTrackCommand : public Command {
public:
    AddTrackCommand(TrackType type, std::string name)
        : fType(type), fName(std::move(name)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Add Track"; }

    TrackId CreatedId() const { return fCreatedId; }

private:
    TrackType   fType;
    std::string fName;
    TrackId     fCreatedId = kInvalidTrackId;
};

// Remove a track. Stores the whole track + its index so Undo restores it in
// place.
class RemoveTrackCommand : public Command {
public:
    explicit RemoveTrackCommand(TrackId track) : fTrack(track) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Remove Track"; }

private:
    TrackId fTrack;
    Track   fRemoved;    // saved in Do()
    int     fIndex = -1;
    // The MIDI-learn bindings the removal takes with it; Undo restores them
    // so a mistaken delete undoes as one step, bindings included.
    std::vector<MidiBinding> fOldLearn;
};

// Rename a track. Stores the previous name for Undo().
class SetTrackNameCommand : public Command {
public:
    SetTrackNameCommand(TrackId track, std::string name)
        : fTrack(track), fNewName(std::move(name)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Rename Track"; }

private:
    TrackId     fTrack;
    std::string fNewName;
    std::string fOldName;
};

// Route a track's output to a bus (or master = kInvalidTrackId). Stores old.
class SetTrackOutputCommand : public Command {
public:
    SetTrackOutputCommand(TrackId track, TrackId output)
        : fTrack(track), fNewOutput(output) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Route Track"; }

private:
    TrackId fTrack;
    TrackId fNewOutput;
    TrackId fOldOutput = kInvalidTrackId;
};

// Change a track's linear gain. Stores the previous value for Undo().
class SetTrackGainCommand : public Command {
public:
    // `coalesceKey` is a MIDI-learn binding's key (MidiLearnCoalesceKey): only
    // two commands carrying the SAME non-zero key fold, so one turn of a
    // learned knob is one undo step while a fader drag (key 0) keeps its own
    // one-command-per-gesture behaviour.
    SetTrackGainCommand(TrackId track, float gain, uint32_t coalesceKey = 0)
        : fTrack(track), fNewGain(gain), fCoalesceKey(coalesceKey) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Gain"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetTrackGainCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        if (fCoalesceKey == 0 || p->fCoalesceKey != fCoalesceKey) return false;
        p->fNewGain = fNewGain;
        return true;
    }

private:
    TrackId  fTrack;
    float    fNewGain;
    float    fOldGain = 1.0f;
    uint32_t fCoalesceKey = 0;
};

// Change a track's pan (-1 left .. +1 right). Stores previous for Undo().
class SetTrackPanCommand : public Command {
public:
    SetTrackPanCommand(TrackId track, float pan, uint32_t coalesceKey = 0)
        : fTrack(track), fNewPan(pan), fCoalesceKey(coalesceKey) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Pan"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetTrackPanCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        if (fCoalesceKey == 0 || p->fCoalesceKey != fCoalesceKey) return false;
        p->fNewPan = fNewPan;
        return true;
    }

private:
    TrackId  fTrack;
    float    fNewPan;
    float    fOldPan = 0.0f;
    uint32_t fCoalesceKey = 0;
};

// Toggle/set a track's mute. If the track belongs to a mute group (muteGroup>0)
// the new state is applied to every member of that group. Stores each affected
// track's previous state for Undo().
class SetTrackMuteCommand : public Command {
public:
    SetTrackMuteCommand(TrackId track, bool muted)
        : fTrack(track), fNewMuted(muted) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Mute Track"; }

private:
    TrackId fTrack;
    bool    fNewMuted;
    std::vector<std::pair<TrackId, bool>> fOld;   // affected tracks' prior mute
};

// Assign a track's mute group (0 = none). Stores the old group for Undo().
class SetTrackMuteGroupCommand : public Command {
public:
    SetTrackMuteGroupCommand(TrackId track, int group)
        : fTrack(track), fNewGroup(group) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Mute Group"; }

private:
    TrackId fTrack;
    int     fNewGroup;
    int     fOldGroup = 0;
};

// Set a track's solo flag. If the track belongs to a solo group (soloGroup>0)
// the new state is applied to every member of that group -- the mute-group
// cascade's counterpart (M3.4). Stores each affected track's previous state
// for Undo().
class SetTrackSoloCommand : public Command {
public:
    SetTrackSoloCommand(TrackId track, bool soloed)
        : fTrack(track), fNewSoloed(soloed) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Solo Track"; }

private:
    TrackId fTrack;
    bool    fNewSoloed;
    std::vector<std::pair<TrackId, bool>> fOld;   // affected tracks' prior solo
};

// Assign a track's solo group (0 = none). Stores the old group for Undo().
class SetTrackSoloGroupCommand : public Command {
public:
    SetTrackSoloGroupCommand(TrackId track, int group)
        : fTrack(track), fNewGroup(group) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Solo Group"; }

private:
    TrackId fTrack;
    int     fNewGroup;
    int     fOldGroup = 0;
};

// Set a track's input trim (linear, pre-fader, pre-inserts; M3.4). Clamped to
// 0..kTrackTrimMax so a drag cannot drive it to something unrepresentable.
class SetTrackTrimCommand : public Command {
public:
    SetTrackTrimCommand(TrackId track, float trim)
        : fTrack(track), fNewTrim(trim) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Input Trim"; }
    // A knob drag posts continuously: one undo step per gesture.
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetTrackTrimCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        p->fNewTrim = fNewTrim;
        return true;
    }

private:
    TrackId fTrack;
    float   fNewTrim;
    float   fOldTrim = 1.0f;
};

// Flip a track's polarity (M3.4).
class SetTrackPhaseCommand : public Command {
public:
    SetTrackPhaseCommand(TrackId track, bool invert)
        : fTrack(track), fNewInvert(invert) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Invert Phase"; }

private:
    TrackId fTrack;
    bool    fNewInvert;
    bool    fOldInvert = false;
};

// Set a track's record input source (MIDI endpoint / audio input). Discrete
// choice from the header input picker; stores the old source for Undo().
class SetTrackInputCommand : public Command {
public:
    SetTrackInputCommand(TrackId track, InputSource input)
        : fTrack(track), fNew(std::move(input)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Input"; }

private:
    TrackId     fTrack;
    InputSource fNew;
    InputSource fOld;
};

// Set a track's channel width (M5): mono records one device channel into a
// 1-channel take, stereo a pair. Discrete choice from the input picker; stores
// the old width for Undo(). A document edit like any other -- it changes what
// the next take is and how the track pans, so it undoes and marks the project
// dirty.
class SetTrackChannelsCommand : public Command {
public:
    SetTrackChannelsCommand(TrackId track, TrackChannels channels)
        : fTrack(track), fNew(channels) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Channels"; }

private:
    TrackId       fTrack;
    TrackChannels fNew;
    TrackChannels fOld = TrackChannels::Stereo;
};

// --- Markers (named timeline positions) -------------------------------

// Add a named marker (Project::markers stays sorted by frame). Undo removes it.
class AddMarkerCommand : public Command {
public:
    AddMarkerCommand(Frame frame, std::string name)
        : fFrame(frame), fName(std::move(name)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Add Marker"; }
private:
    Frame       fFrame;
    std::string fName;
    int         fIndex = -1;   // where it landed (for undo)
};

// Remove the marker at `frame`. Stores it for undo. Pass `name` to disambiguate
// when two markers share a frame (else the first at that frame is removed).
class RemoveMarkerCommand : public Command {
public:
    explicit RemoveMarkerCommand(Frame frame) : fFrame(frame) {}
    RemoveMarkerCommand(Frame frame, std::string name)
        : fFrame(frame), fName(std::move(name)), fHasName(true) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Remove Marker"; }
private:
    Frame       fFrame;
    std::string fName;
    bool        fHasName = false;
    Marker      fRemoved;
    int         fIndex = -1;
};

// Rename the marker at `frame`. Stores the old name for undo. Pass `oldName` to
// disambiguate when two markers share a frame (else the first is renamed).
class RenameMarkerCommand : public Command {
public:
    RenameMarkerCommand(Frame frame, std::string name)
        : fFrame(frame), fNew(std::move(name)) {}
    RenameMarkerCommand(Frame frame, std::string oldName, std::string newName)
        : fFrame(frame), fNew(std::move(newName)),
          fOldMatch(std::move(oldName)), fHasMatch(true) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Rename Marker"; }
private:
    Frame       fFrame;
    std::string fNew, fOld, fOldMatch;
    bool        fHasMatch = false;
    int         fIndex = -1;
};

// Move the marker at `oldFrame` to `newFrame` (the marker lane's drag). Pass
// `name` to disambiguate when two markers share a frame (else the first at
// that frame is moved). Project::markers stays sorted by frame, so a move
// across another marker reorders: Do() removes and re-inserts at the sorted
// position, and Undo() puts the marker back at the index it came from.
// A marker's frame is all that changes — the name rides along.
class MoveMarkerCommand : public Command {
public:
    MoveMarkerCommand(Frame oldFrame, std::string name, Frame newFrame)
        : fOldFrame(oldFrame), fName(std::move(name)), fNewFrame(newFrame) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Move Marker"; }
private:
    Frame       fOldFrame;
    std::string fName;
    Frame       fNewFrame;
    Marker      fMoved;             // the marker as it was, old frame and all
    int         fOldIndex = -1;     // where it sat before the move
    int         fNewIndex = -1;     // where Do() put it
};

// Add a MIDI region (clip) to a track. Allocates a clip id in Do() if unset;
// Undo() removes it. CreatedId() gives the id after Do() (for the UI).
class AddMidiClipCommand : public Command {
public:
    AddMidiClipCommand(TrackId track, MidiClip clip)
        : fTrack(track), fClip(std::move(clip)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Add MIDI Clip"; }
    ClipId CreatedId() const { return fClip.id; }

private:
    TrackId  fTrack;
    MidiClip fClip;
};

// Add a clip to a track. Allocates a clip id in Do(); Undo() removes it.
class AddClipCommand : public Command {
public:
    AddClipCommand(TrackId track, Clip clip)
        : fTrack(track), fClip(std::move(clip)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Add Clip"; }

    ClipId CreatedId() const { return fClip.id; }

private:
    TrackId fTrack;
    Clip    fClip;   // fClip.id is filled in during Do()
};

// Append an effect to a track's chain. Undo removes the one it added.
class AddEffectCommand : public Command {
public:
    AddEffectCommand(TrackId track, EffectDesc desc)
        : fTrack(track), fDesc(desc) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Add Effect"; }

private:
    TrackId    fTrack;
    EffectDesc fDesc;
};

// Remove all effects from a track. Stores the old chain for Undo().
class ClearEffectsCommand : public Command {
public:
    explicit ClearEffectsCommand(TrackId track) : fTrack(track) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Clear Effects"; }

private:
    TrackId                 fTrack;
    std::vector<EffectDesc> fOld;
    std::vector<MidiBinding> fOldLearn;   // bindings for inserts that went away
};

// Remove a clip from a track. Stores the removed clip for Undo().
class RemoveClipCommand : public Command {
public:
    RemoveClipCommand(TrackId track, ClipId clip)
        : fTrack(track), fClip(clip) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Remove Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Clip    fRemoved;   // saved in Do() for Undo()
};

// Split a clip at a timeline frame into two adjacent clips. The left keeps the
// clip's id (shortened, fade-out cleared); the right is a new clip covering the
// remainder (fade-in cleared, source offset advanced). No-op unless the split
// falls strictly inside the clip.
class SplitClipCommand : public Command {
public:
    SplitClipCommand(TrackId track, ClipId clip, Frame at)
        : fTrack(track), fClip(clip), fAt(at) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Split Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fAt;
    ClipId  fNewClip     = kInvalidClipId;   // right half (allocated in Do)
    Frame   fOldLen      = 0;                 // left clip's original length
    Frame   fOldFadeOut  = 0;                 // left clip's original fade-out
};

// Remove a MIDI region from a track. Stores it for Undo().
class RemoveMidiClipCommand : public Command {
public:
    RemoveMidiClipCommand(TrackId track, ClipId clip)
        : fTrack(track), fClip(clip) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Remove MIDI Clip"; }

private:
    TrackId  fTrack;
    ClipId   fClip;
    MidiClip fRemoved;
};

// Move a clip to a new start position. Stores the old position for Undo().
class MoveClipCommand : public Command {
public:
    MoveClipCommand(TrackId track, ClipId clip, Frame newStart)
        : fTrack(track), fClip(clip), fNewStart(newStart) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Move Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fNewStart;
    Frame   fOldStart = 0;
};

// Move a clip to a different track (and new start). Stores enough to reverse.
class MoveClipToTrackCommand : public Command {
public:
    MoveClipToTrackCommand(TrackId srcTrack, ClipId clip, TrackId dstTrack,
                           Frame newStart)
        : fSrc(srcTrack), fClip(clip), fDst(dstTrack), fNewStart(newStart) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Move Clip To Track"; }

private:
    TrackId fSrc, fDst;
    ClipId  fClip;
    Frame   fNewStart;
    Clip    fMoved;      // the clip as it was on the source track (saved in Do)
};

// Change a clip's length (right-edge trim/extend). Stores old for Undo().
class ResizeClipCommand : public Command {
public:
    ResizeClipCommand(TrackId track, ClipId clip, Frame newLength)
        : fTrack(track), fClip(clip), fNewLength(newLength) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Resize Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fNewLength;
    Frame   fOldLength = 0;
};

// Set a clip's fade-in / fade-out lengths (frames). Stores old for Undo().
class SetClipFadeCommand : public Command {
public:
    SetClipFadeCommand(TrackId track, ClipId clip, Frame fadeIn, Frame fadeOut)
        : fTrack(track), fClip(clip), fIn(fadeIn), fOut(fadeOut) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Clip Fade"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fIn, fOut;
    Frame   fOldIn = 0, fOldOut = 0;
};

// Make one clip the active take in its take group (others in the group go
// inactive). No-op for an ordinary clip (takeGroup 0). Stores prior states.
class SetActiveTakeCommand : public Command {
public:
    SetActiveTakeCommand(TrackId track, ClipId clip)
        : fTrack(track), fClip(clip) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Select Take"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    std::vector<std::pair<ClipId, bool>> fOld;   // group members' prior active
};

// Make one MIDI region the active take in its take group (others go inactive).
// The MIDI analogue of SetActiveTakeCommand. No-op for an ordinary region.
class SetActiveMidiTakeCommand : public Command {
public:
    SetActiveMidiTakeCommand(TrackId track, ClipId clip)
        : fTrack(track), fClip(clip) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Select Take"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    std::vector<std::pair<ClipId, bool>> fOld;
};

// Set a clip's per-clip linear gain. Stores the old value for Undo().
class SetClipGainCommand : public Command {
public:
    SetClipGainCommand(TrackId track, ClipId clip, float gain)
        : fTrack(track), fClip(clip), fGain(gain) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Clip Gain"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    float   fGain;
    float   fOld = 1.0f;
};

// Move a MIDI region to a new start position (and optionally another track).
// Stores the old track+position for Undo(). Coalesces during a drag.
class MoveMidiClipCommand : public Command {
public:
    MoveMidiClipCommand(TrackId track, ClipId clip, Frame newStart,
                        TrackId newTrack = kInvalidTrackId)
        : fTrack(track), fClip(clip), fNewStart(newStart),
          fNewTrack(newTrack == kInvalidTrackId ? track : newTrack) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Move MIDI Clip"; }
    // No coalescing: the timeline commits one command per drag gesture (on
    // mouse-up), so coalescing would merge two separate drags into one undo.

private:
    TrackId fTrack, fNewTrack;
    ClipId  fClip;
    Frame   fNewStart;
    TrackId fOldTrack = kInvalidTrackId;
    Frame   fOldStart = 0;
};

// Resize a MIDI region's window length (non-destructive: notes outside are kept
// but silent). Stores the old length for Undo(). Coalesces during a drag.
// Trim a region's FRONT: dragging its left edge moves the start and adjusts the
// length so the right edge stays put. One command rather than a move plus a
// resize, so the gesture is a single undo step and the region can never be
// caught mid-trim in a half-applied state.
//
// For an AUDIO clip the read offset into the source moves by the same delta --
// that is what makes it a trim rather than a slide, and forgetting it is how a
// front-trim ends up shifting the audio against the timeline. MIDI regions have
// no source offset and pass 0; their equivalent is the note/controller rebase
// below, since MIDI content is stored clip-relative.
class TrimClipFrontCommand : public Command {
public:
    TrimClipFrontCommand(TrackId track, ClipId clip, bool midi,
                         Frame newStart, Frame newLength, Frame newSourceOffset)
        : fTrack(track), fClip(clip), fMidi(midi), fNewStart(newStart),
          fNewLen(newLength), fNewSrc(newSourceOffset) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Trim Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    bool    fMidi;
    Frame   fNewStart, fNewLen, fNewSrc;
    Frame   fOldStart = 0, fOldLen = 0, fOldSrc = 0;
    // MIDI only. Do() rebases every note/controller by the inverse of the
    // start delta so the music keeps its absolute timeline position; content
    // pushed outside the window keeps its (possibly negative) offset, because
    // the region is a non-destructive window and widening it must bring the
    // content back. Rebasing is not reversible by arithmetic alone once the
    // content can leave the window, so Undo restores these snapshots verbatim
    // (same pattern as SplitMidiClipCommand::fOldNotes).
    std::vector<MidiNote>      fOldNotes;
    std::vector<MidiClipEvent> fOldEvents;
};

class ResizeMidiClipCommand : public Command {
public:
    ResizeMidiClipCommand(TrackId track, ClipId clip, Frame newLength)
        : fTrack(track), fClip(clip), fNewLen(newLength) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Resize MIDI Clip"; }
    // No coalescing (one command per drag gesture; see MoveMidiClipCommand).

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fNewLen;
    Frame   fOldLen = 0;
};

// Set a MIDI region's velocity fade-in / fade-out (clip-relative frames).
// Coalesces during a drag; stores the old fades for Undo.
class SetMidiClipFadeCommand : public Command {
public:
    SetMidiClipFadeCommand(TrackId track, ClipId clip, Frame fadeIn, Frame fadeOut)
        : fTrack(track), fClip(clip), fIn(fadeIn), fOut(fadeOut) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set MIDI Fade"; }
    // No coalescing (one command per drag gesture; see MoveMidiClipCommand).
private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fIn, fOut;
    Frame   fOldIn = 0, fOldOut = 0;
};

// Split a MIDI region at absolute frame `at` into two regions: the left half
// keeps notes starting before the cut, the right half (new id) gets the rest,
// re-based to its own start. Undo restores the original region (length + notes)
// and removes the right half.
class SplitMidiClipCommand : public Command {
public:
    SplitMidiClipCommand(TrackId track, ClipId clip, Frame at)
        : fTrack(track), fClip(clip), fAt(at) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Split MIDI Clip"; }

private:
    TrackId               fTrack;
    ClipId                fClip;
    Frame                 fAt;
    Frame                 fOldLen = 0;
    std::vector<MidiNote> fOldNotes;             // for undo
    ClipId                fRightId = kInvalidClipId;
};

// Join the clicked clip with the NEXT clip on the same track when the two meet
// -- adjacent or overlapping, the geometry SplitClipCommand leaves behind. The
// left clip keeps its id, source and read offset and grows to cover the right
// one's end; the interior fade-out is cleared (it was a seam, not a fade). This
// is the Glue tool's whole behaviour.
//
// Do() refuses when there is no next clip, when the next one does not meet the
// left one, when either belongs to a take group (comp takes are alternatives,
// not halves) or when an inactive take is involved -- the user glued what they
// can see.
class JoinClipsCommand : public Command {
public:
    JoinClipsCommand(TrackId track, ClipId left)
        : fTrack(track), fLeft(left) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Join Clips"; }

private:
    TrackId fTrack;
    ClipId  fLeft;
    Frame   fOldLen       = 0;   // left clip's length before the join
    Frame   fOldFadeOut   = 0;
    Clip    fRight;              // the absorbed clip, saved for Undo()
    bool    fHaveRight    = false;
};

// The MIDI-region twin of the above: the left region grows to the right one's
// end and the right region's notes and events move into it, rebased by the
// start delta (a note the right region held mid-way lands mid-way in the joined
// one). Do() refuses on the same conditions.
class JoinMidiClipsCommand : public Command {
public:
    JoinMidiClipsCommand(TrackId track, ClipId left)
        : fTrack(track), fLeft(left) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Join MIDI Clips"; }

private:
    TrackId               fTrack;
    ClipId                fLeft;
    Frame                 fOldLen     = 0;
    Frame                 fOldFadeOut = 0;
    std::vector<MidiNote>      fOldNotes;   // left region's notes before the join
    std::vector<MidiClipEvent> fOldEvents;
    MidiClip              fRight;            // the absorbed region
    bool                  fHaveRight  = false;
};

// Slip: move the audio inside a clip without moving the clip. The clip's
// position, length and fades are untouched; `sourceOffset` moves by the delta,
// so the material under the clip's window shifts. Clamped at 0 (there is no
// audio before the file's start). Audio only -- a MIDI region has no source to
// slip, its notes live in the region and are edited in the piano roll.
class SlipClipCommand : public Command {
public:
    SlipClipCommand(TrackId track, ClipId clip, Frame newSourceOffset)
        : fTrack(track), fClip(clip), fNewOffset(newSourceOffset) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Slip Clip"; }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fNewOffset = 0;
    Frame   fOldOffset = 0;
};

// Freeze or unfreeze a track. Freezing bakes the track's clips/notes through
// its fader + effect chain into one rendered audio clip (supplied by the UI,
// which does the offline render) and stashes the pre-freeze content on the
// track; unfreezing restores it. Either direction snapshots every field it
// touches so Undo reverses exactly. `freeze=false` requires the track to be
// frozen (else Do fails and nothing is pushed).
class FreezeTrackCommand : public Command {
public:
    // Freeze: pass freeze=true + the rendered clip (path/length filled in).
    // Unfreeze: pass freeze=false; frozenClip is ignored.
    FreezeTrackCommand(TrackId track, bool freeze, Clip frozenClip = Clip{})
        : fTrack(track), fFreeze(freeze), fFrozenClip(std::move(frozenClip)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return fFreeze ? "Freeze Track"
                                                       : "Unfreeze Track"; }

private:
    TrackId   fTrack;
    bool      fFreeze;
    Clip      fFrozenClip;
    bool      fCaptured = false;   // is the snapshot below valid (Do ran)?
    // Full snapshot of the mutated fields, for exact Undo.
    TrackType               fSType = TrackType::Audio;
    std::vector<Clip>       fSClips;
    std::vector<MidiClip>   fSMidi;
    std::vector<EffectDesc> fSFx;
    float                   fSGain = 1.0f, fSPan = 0.0f;
    bool                    fSFrozen = false;
    std::vector<Clip>       fSFreezeClips;
    std::vector<MidiClip>   fSFreezeMidi;
    std::vector<EffectDesc> fSFreezeFx;
    float                   fSFreezeGain = 1.0f, fSFreezePan = 0.0f;
    TrackType               fSFreezeType = TrackType::Audio;
    std::vector<MidiBinding> fOldLearn;    // restored on Undo
};

// The project tempo, set from the transport bar's field. Do mirrors what that
// handler always did (frame-0 tempo, step change); Undo also restores the ramp
// flag it flattens and the tempoBPM mirror the engine and the meters read.
class SetTempoCommand : public Command {
public:
    explicit SetTempoCommand(double bpm) : fBpm(bpm) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Tempo"; }

private:
    double      fBpm;
    double      fOldBpm     = 120.0;
    double      fOldMapBpm  = 120.0;
    bool        fOldRamp    = false;
    bool        fCaptured   = false;
};

// The master fader. Coalesces: a drag posts continuously and has to be ONE
// undo step, exactly like a send-level drag (SetSendsCommand).
class SetMasterGainCommand : public Command {
public:
    explicit SetMasterGainCommand(float gain, uint32_t coalesceKey = 0)
        : fGain(gain), fCoalesceKey(coalesceKey) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Master Gain"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetMasterGainCommand*>(prev);
        if (!p) return false;
        // A learned controller folds only into its own pulses; a fader drag
        // (both keys 0) keeps coalescing as it always has.
        if (fCoalesceKey != 0 || p->fCoalesceKey != 0) {
            if (fCoalesceKey == 0 || p->fCoalesceKey != fCoalesceKey)
                return false;
        }
        p->fGain = fGain;   // absorb the latest position of the drag
        return true;
    }

private:
    float    fGain;
    float    fOld      = 1.0f;
    bool     fCaptured = false;
    uint32_t fCoalesceKey = 0;
};

// Solo-safe: project state (it serializes) that used to be written directly
// from the track menu and could not be undone.
class SetSoloSafeCommand : public Command {
public:
    SetSoloSafeCommand(TrackId track, bool safe)
        : fTrack(track), fSafe(safe) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Solo Safe"; }

private:
    TrackId fTrack;
    bool    fSafe;
    bool    fOld = false;
};

// Point clips at new source files: the Locate flow for media that was moved
// while the project was closed. One command for the whole walk, so the whole
// repair is one undo step. An entry whose clip (or track) is gone by the time
// it runs is skipped, not a failure -- the command's job is repair, and a
// partly-repairable project is still worth repairing.
struct RelinkEntry {
    TrackId     track = kInvalidTrackId;
    ClipId      clip  = kInvalidClipId;
    std::string newPath;
};

class RelinkMediaCommand : public Command {
public:
    explicit RelinkMediaCommand(std::vector<RelinkEntry> relinks)
        : fNew(std::move(relinks)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Locate Missing Media"; }

private:
    std::vector<RelinkEntry> fNew;
    // What Do actually changed: (track, clip, the path it had). Undo restores
    // exactly these, so a skipped entry is never "undone" to a wrong path.
    std::vector<RelinkEntry> fOld;
};

// Move a track up (-1) or down (+1) in the track list. Clamped; a no-op move
// (already at the edge) reports failure so it doesn't hit the undo stack.
class MoveTrackCommand : public Command {
public:
    MoveTrackCommand(TrackId track, int delta)
        : fTrack(track), fDelta(delta) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Move Track"; }

private:
    TrackId fTrack;
    int     fDelta;
    size_t  fFrom = 0, fTo = 0;   // resolved indices (for undo)
};

// Replace a track's whole aux-send list. The sends editor edits a snapshot and
// applies it wholesale (same pattern as the effects/mixer windows). Stores the
// old list for Undo().
class SetSendsCommand : public Command {
public:
    SetSendsCommand(TrackId track, std::vector<Send> sends)
        : fTrack(track), fNew(std::move(sends)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Sends"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetSendsCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        p->fNew = fNew;   // absorb latest (its editor posts continuously)
        return true;
    }

private:
    TrackId           fTrack;
    std::vector<Send> fNew;
    std::vector<Send> fOld;
};

// Replace a track's effect chain, or the master chain (master == true). One
// undo step per editor gesture (the effects editor posts on mouse-up).
class SetFxCommand : public Command {
public:
    SetFxCommand(TrackId track, bool master, std::vector<EffectDesc> fx)
        : fTrack(track), fMaster(master), fNew(std::move(fx)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Effects"; }
private:
    TrackId                 fTrack;
    bool                    fMaster;
    std::vector<EffectDesc> fNew, fOld;
    std::vector<MidiBinding> fOldLearn;   // restored on Undo (track chains)
};

// Toggle one insert's bypass on a track chain. SetFxCommand already carries
// bypass/mix (it replaces the whole chain of descriptors), but a bypass click
// is not a chain edit: this keeps the Edit menu reading "Bypass Effect" instead
// of "Edit Effects", and keeps the undo entry small. Deliberately does NOT
// coalesce — each toggle is a discrete decision the user undoes one at a time,
// unlike a knob drag.
class SetFxBypassCommand : public Command {
public:
    SetFxBypassCommand(TrackId track, int fxIndex, bool bypassed)
        : fTrack(track), fIndex(fxIndex), fNew(bypassed) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override {
        return fNew ? "Bypass Effect" : "Enable Effect";
    }
private:
    TrackId fTrack;
    int     fIndex;
    bool    fNew;
    bool    fOld = false;
};

// Set parameter values on ONE insert of a track chain, or of the master chain
// (master == true).
//
// A native LV2 editor commits through this: its control-port writes go live to
// the audio through kMsgFxLive while the knob moves, and one of these lands
// once the gesture goes quiet so the model keeps what is already audible --
// without it the next engine rebuild (any structural edit, and every play)
// would restore the stale value and the GUI's edit would silently undo itself.
//
// Narrow on purpose: SetFxCommand replaces the whole chain, so routing a knob
// through it would make every gesture an "Edit Effects" undo step carrying a
// full-chain payload. One command can carry several slots, because a plugin's
// own preset load writes many at once.
class SetFxParamCommand : public Command {
public:
    struct SlotValue {
        int   slot  = 0;
        float value = 0.0f;
    };

    SetFxParamCommand(TrackId track, bool master, int fxIndex,
                      std::vector<SlotValue> values, uint32_t coalesceKey = 0)
        : fTrack(track), fMaster(master), fIndex(fxIndex),
          fNew(std::move(values)), fCoalesceKey(coalesceKey) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Effect Parameter"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetFxParamCommand*>(prev);
        if (!p || p->fTrack != fTrack || p->fMaster != fMaster
            || p->fIndex != fIndex)
            return false;
        if (fCoalesceKey == 0 || p->fCoalesceKey != fCoalesceKey) return false;
        // One key names one target (track + insert + slot + channel + CC), so
        // the slot set is the same; refuse rather than lose a slot's old value.
        if (p->fNew.size() != fNew.size()) return false;
        for (size_t i = 0; i < fNew.size(); i++)
            if (p->fNew[i].slot != fNew[i].slot) return false;
        p->fNew = fNew;   // fOld stays the gesture's original values
        return true;
    }
private:
    TrackId                fTrack;
    bool                   fMaster;
    int                    fIndex;
    std::vector<SlotValue> fNew;
    std::vector<SlotValue> fOld;   // only the slots fNew actually touched
    uint32_t               fCoalesceKey = 0;
};

// Replace the project's whole MIDI-learn list. Insert, replace and forget all
// capture the old list here, so one undo restores the exact previous bindings.
class SetMidiLearnCommand : public Command {
public:
    explicit SetMidiLearnCommand(std::vector<MidiBinding> list)
        : fNew(std::move(list)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "MIDI Learn"; }
private:
    std::vector<MidiBinding> fNew, fOld;
};

// Set a MIDI track's voice. Coalesces (its editor's native sliders post
// continuously) so a slider drag is one undo step.
class SetInstrumentCommand : public Command {
public:
    SetInstrumentCommand(TrackId track, InstrumentDesc inst)
        : fTrack(track), fNew(std::move(inst)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Instrument"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetInstrumentCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        // Don't fold a change of voice KIND (or of soundfont file) into a
        // slider drag: swapping the instrument is a deliberate step the user
        // expects to undo on its own, not part of the tweak before it.
        if (p->fNew.type != fNew.type || p->fNew.path != fNew.path
            || p->fNew.sf2Preset != fNew.sf2Preset)
            return false;
        p->fNew = fNew;
        return true;
    }
private:
    TrackId        fTrack;
    InstrumentDesc fNew, fOld;
};

// Replace one MIDI region's note list (piano-roll edits). One step per gesture
// (the piano roll posts on mouse-up / add / delete). Notes are clip-relative.
class SetMidiClipNotesCommand : public Command {
public:
    SetMidiClipNotesCommand(TrackId track, ClipId clip,
                            std::vector<MidiNote> notes)
        : fTrack(track), fClip(clip), fNew(std::move(notes)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Notes"; }
private:
    TrackId               fTrack;
    ClipId                fClip;
    std::vector<MidiNote> fNew, fOld;
    // The region GROWS to cover notes drawn past its end. A note outside the
    // region is not played (the engine renders within region bounds), so
    // leaving the length alone silently discards what the user just drew. The
    // SMF importer already does exactly this; the interactive path did not.
    // Saved so Undo restores the old length as well as the old notes.
    Frame                 fOldLen = 0;
};

// Replace one MIDI region's note list with the result of a named piano-roll
// transform (quantize / humanize / legato / transpose / velocity). The
// transform runs in the roll, on its snapshot, and the RESULT is what travels
// (see MidiOps.h for why the parameters do not); this records it. `name` is
// carried so Undo reads "Undo Quantize" rather than "Undo Edit Notes".
//
// Unlike SetMidiClipNotesCommand this does NOT grow the region. A transform
// clamps its own output to the window, so growth could only come from content
// that was already outside it — and a transform must not resize the region as
// a side effect. Its Undo therefore restores notes only, never a length.
class ApplyMidiOpCommand : public Command {
public:
    ApplyMidiOpCommand(TrackId track, ClipId clip, std::vector<MidiNote> notes,
                       std::string name)
        : fTrack(track), fClip(clip), fNew(std::move(notes)),
          fName(std::move(name)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return fName; }
private:
    TrackId               fTrack;
    ClipId                fClip;
    std::vector<MidiNote> fNew, fOld;
    std::string           fName;
};

// Replace a MIDI region's controller events (CC / pitch-bend / program /
// pressure), leaving its notes untouched — the mirror of
// SetMidiClipNotesCommand, which touches only `notes`. The piano roll's CC lane
// edits a snapshot and posts it wholesale; one undo step per gesture.
class SetMidiClipEventsCommand : public Command {
public:
    SetMidiClipEventsCommand(TrackId track, ClipId clip,
                             std::vector<MidiClipEvent> events)
        : fTrack(track), fClip(clip), fNew(std::move(events)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Controllers"; }
private:
    TrackId                    fTrack;
    ClipId                     fClip;
    std::vector<MidiClipEvent> fNew, fOld;
};

// Fold a track's lane to a title strip (M2.6). A persisted track property
// (`trackfold`), so it is an ordinary undoable edit; stores the old flag.
class SetTrackCollapsedCommand : public Command {
public:
    SetTrackCollapsedCommand(TrackId track, bool collapsed)
        : fTrack(track), fNew(collapsed) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override {
        return fNew ? "Collapse Track" : "Expand Track";
    }
private:
    TrackId fTrack; bool fNew; bool fOld = false;
};

// Duplicate a track: a copy of EVERYTHING it carries (name + " copy", gain,
// pan, mute/solo/arm flags, colour, height, fold, fx, sends, automation,
// instrument, input, routing, and the freeze stash), placed directly after the
// source, with FRESH clip/region ids (ids are project-unique; a copy sharing
// them would make every id-addressed edit hit two clips). The created id is
// allocated once in Do() and reused on redo, the AddTrackCommand pattern.
class DuplicateTrackCommand : public Command {
public:
    explicit DuplicateTrackCommand(TrackId track) : fTrack(track) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Duplicate Track"; }

    TrackId CreatedId() const { return fCreatedId; }
    int     NewIndex()  const { return fIndex; }   // where the copy landed
    // Give every clip/region in `t` a fresh id (the freeze stash's too). Static
    // so the id allocation is one definition; callable only with the project.
    static void FreshenClipIds(Project& p, Track& t);

private:
    TrackId fTrack;
    TrackId fCreatedId = kInvalidTrackId;
    int     fIndex = -1;      // index the copy was inserted at (for undo)
    Track   fCopy;            // built once in Do(), reused on redo (stable ids)
    bool    fBuilt = false;
};

// Set a track's color index / lane height (view props; discrete, undoable).
class SetTrackColorCommand : public Command {
public:
    SetTrackColorCommand(TrackId track, int colorIndex)
        : fTrack(track), fNew(colorIndex) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Color"; }
private:
    TrackId fTrack; int fNew; int fOld = 0;
};
class SetTrackHeightCommand : public Command {
public:
    SetTrackHeightCommand(TrackId track, int height)
        : fTrack(track), fNew(height) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Track Height"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetTrackHeightCommand*>(prev);
        if (!p || p->fTrack != fTrack) return false;
        p->fNew = fNew;
        return true;
    }
private:
    TrackId fTrack; int fNew; int fOld = 72;
};

// Replace a track's whole gain or pan automation lane. The timeline edits a
// local copy during a drag gesture and applies the result on mouse-up (one
// undo entry per gesture; avoids breakpoint-index churn). Stores the old lane.
class SetAutoLaneCommand : public Command {
public:
    SetAutoLaneCommand(TrackId track, AutoLaneKind kind, AutomationLane lane)
        : fTrack(track), fKind(kind), fNew(std::move(lane)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Automation"; }

private:
    TrackId        fTrack;
    AutoLaneKind   fKind;
    AutomationLane fNew;
    AutomationLane fOld;
};

// Replace one effect-parameter automation lane (Track.fxAuto[index].lane). One
// undo step per timeline gesture (same restore-on-mouse-up pattern).
class SetFxAutoLaneCommand : public Command {
public:
    SetFxAutoLaneCommand(TrackId track, int fxAutoIndex, AutomationLane lane)
        : fTrack(track), fIdx(fxAutoIndex), fNew(std::move(lane)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Edit Fx Automation"; }
private:
    TrackId        fTrack;
    int            fIdx;
    AutomationLane fNew, fOld;
};

// Set a track's automation write mode (Read/Write/Touch/Latch). A persisted
// track property (`trackauto`), so it is an ordinary undoable edit that marks
// the project dirty; stores the old mode for Undo.
class SetAutoModeCommand : public Command {
public:
    SetAutoModeCommand(TrackId track, AutoMode mode)
        : fTrack(track), fNew(mode) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Automation Mode"; }
private:
    TrackId  fTrack;
    AutoMode fNew;
    AutoMode fOld = AutoMode::Read;
};

// --- clip depth (M2.5) --------------------------------------------------

// Rename an audio clip (its display name; "" = the source file's base name).
class SetClipNameCommand : public Command {
public:
    SetClipNameCommand(TrackId track, ClipId clip, std::string name)
        : fTrack(track), fClip(clip), fNew(std::move(name)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Rename Clip"; }
private:
    TrackId     fTrack;
    ClipId      fClip;
    std::string fNew, fOld;
};

// Set a clip's colour index (0 = inherit the track's, like a MIDI region's).
class SetClipColorCommand : public Command {
public:
    SetClipColorCommand(TrackId track, ClipId clip, int colorIndex)
        : fTrack(track), fClip(clip), fNew(colorIndex) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Clip Color"; }
private:
    TrackId fTrack;
    ClipId  fClip;
    int     fNew = 0;
    int     fOld = 0;
};

// Mute one clip or MIDI region (`midi` selects which list) — the Mute tool's
// per-clip meaning, and what the engine/exporter/CollectNotes honour.
class SetClipMuteCommand : public Command {
public:
    SetClipMuteCommand(TrackId track, ClipId clip, bool midi, bool muted)
        : fTrack(track), fClip(clip), fMidi(midi), fNew(muted) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return fNew ? "Mute Clip" : "Unmute Clip"; }
private:
    TrackId fTrack;
    ClipId  fClip;
    bool    fMidi;
    bool    fNew;
    bool    fOld = false;
};

// Set the shape an audio clip's OWN fades render with (an auto-crossfade's
// contribution renders equal-power regardless — see model/Crossfade.h).
class SetClipFadeShapeCommand : public Command {
public:
    SetClipFadeShapeCommand(TrackId track, ClipId clip, FadeShape shape)
        : fTrack(track), fClip(clip), fNew(shape) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Fade Shape"; }
private:
    TrackId   fTrack;
    ClipId    fClip;
    FadeShape fNew = FadeShape::Linear;
    FadeShape fOld = FadeShape::Linear;
};

// --- time-stretch (M7.2) ------------------------------------------------

// Set a clip's stretch to fit a new timeline length: the right-edge
// stretch-to-fit drag (Cmd/Alt) lands here, and it is the ONE edit that moves
// `lengthFrames` and `stretchRatio` together — they are derived from each other
// (see model/ClipStretch.h: StretchRatioForDrag), and letting them be set
// apart would leave the clip playing material it no longer references.
//
// `ratio` is clamped into [kMinStretchRatio, kMaxStretchRatio]; `pitchSemis`
// rides along (clamped into [kMinPitchSemis, kMaxPitchSemis]) so a stretch
// drag does not lose the clip's transposition. Stores the old
// length/ratio/pitch for Undo, and coalesces like SetTrackHeightCommand so a
// drag that pushes per motion event collapses into one undo step.
class SetClipStretchCommand : public Command {
public:
    SetClipStretchCommand(TrackId track, ClipId clip, Frame newLength,
                          double ratio, int pitchSemis = 0)
        : fTrack(track), fClip(clip), fNewLength(newLength),
          fNewRatio(ratio), fNewPitch(ClampPitchSemis(pitchSemis)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Stretch Clip"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetClipStretchCommand*>(prev);
        if (!p || p->fTrack != fTrack || p->fClip != fClip) return false;
        p->fNewLength = fNewLength;
        p->fNewRatio  = fNewRatio;
        p->fNewPitch  = fNewPitch;
        return true;
    }

private:
    TrackId fTrack;
    ClipId  fClip;
    Frame   fNewLength;
    double  fNewRatio;
    int     fNewPitch = 0;
    Frame   fOldLength = 0;
    double  fOldRatio  = 1.0;
    int     fOldPitch  = 0;
};

// --- clip pitch-shift (package 64) --------------------------------------

// Narrow on purpose (the SetFxParamCommand pattern): a pitch edit touches
// ONLY `pitchSemis` — position, length and stretch stay exactly as they are,
// and the clip is transposed at the same timeline length (see
// model/ClipStretch.h for the composed stage). The value is clamped in the
// constructor, so no caller can push the DSP outside [-12, +12]. Coalesces
// consecutive edits of the same clip into one undo step, the way a wheel sweep
// or a drag should undo as one action (SetTrackHeightCommand's rule).
class SetClipPitchCommand : public Command {
public:
    SetClipPitchCommand(TrackId track, ClipId clip, int semis)
        : fTrack(track), fClip(clip), fNew(ClampPitchSemis(semis)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Pitch Shift Clip"; }
    bool CoalesceInto(Command* prev) override {
        auto* p = dynamic_cast<SetClipPitchCommand*>(prev);
        if (!p || p->fTrack != fTrack || p->fClip != fClip) return false;
        p->fNew = fNew;
        return true;
    }

private:
    TrackId fTrack;
    ClipId  fClip;
    int     fNew = 0;
    int     fOld = 0;
};

// --- time-range edits (M2.4) --------------------------------------------
//
// The range commands address EVERY track (the range is project-wide; no
// per-track selection exists until M2.6) and every clip, hidden loop-record
// takes included — a range edit that skipped a take would desync the group the
// next time the user cycles takes. They snapshot the affected tracks' clip
// lists and restore them verbatim, which is exact for edits that can split
// clips, allocate ids and trim fades.

// Clear the content of [a,b): clips wholly inside are removed, straddling ones
// are trimmed or split so nothing sounds inside the range and everything
// outside it is untouched. Do() fails (nothing is pushed) when no clip
// intersects the range.
class RangeDeleteCommand : public Command {
public:
    RangeDeleteCommand(Frame a, Frame b)
        : fA(std::min(a, b)), fB(std::max(a, b)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Delete Range"; }

private:
    Frame fA = 0, fB = 0;
    struct Saved {
        TrackId               track = kInvalidTrackId;
        std::vector<Clip>     clips;
        std::vector<MidiClip> midi;
    };
    std::vector<Saved> fSaved;
};

// Insert (b-a) frames of silence at `a`: everything that starts at or after
// `a` moves right by that much, and a clip straddling `a` is split there so its
// right half moves with the rest. The ripple is over clips only — the playhead,
// the loop and the markers stay put (markers are M2.7's to move).
class RangeInsertSilenceCommand : public Command {
public:
    RangeInsertSilenceCommand(Frame a, Frame b)
        : fA(std::min(a, b)), fB(std::max(a, b)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Insert Silence"; }

private:
    Frame fA = 0, fB = 0;
    struct Saved {
        TrackId               track = kInvalidTrackId;
        std::vector<Clip>     clips;
        std::vector<MidiClip> midi;
    };
    std::vector<Saved> fSaved;
};

// Ripple delete: clear [a,b) exactly as Delete Range does, then close the gap
// by moving every clip that starts at or after `b` left by (b-a) — the mirror
// of Insert Silence's rule with the sign reversed, so the right half of a clip
// straddling `b` lands on `a` and a clip that started inside the range (already
// trimmed or split by the clear) never goes negative. Like Insert Silence the
// ripple is over clips only: the playhead, the loop, the markers and the tempo
// map stay put. Do() fails (nothing is pushed) when no clip intersects the
// range, as Delete Range does — the ripple of clips that merely sit after it
// must not turn that refusal into an edit.
class RangeRippleDeleteCommand : public Command {
public:
    RangeRippleDeleteCommand(Frame a, Frame b)
        : fA(std::min(a, b)), fB(std::max(a, b)) {}
    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Ripple Delete"; }

private:
    Frame fA = 0, fB = 0;
    struct Saved {
        TrackId               track = kInvalidTrackId;
        std::vector<Clip>     clips;
        std::vector<MidiClip> midi;
    };
    std::vector<Saved> fSaved;
};

// Group several commands into one undoable step (multi-select edits: delete /
// move / paste many clips at once). Do() applies them in order; Undo() reverses
// in the opposite order. Do() fails only if the group is empty or the first
// sub-command fails (so a wholly no-op group isn't pushed).
class MacroCommand : public Command {
public:
    explicit MacroCommand(std::string name) : fName(std::move(name)) {}

    void Add(std::unique_ptr<Command> c) { fCmds.push_back(std::move(c)); }
    bool Empty() const { return fCmds.empty(); }

    bool Do(Project& p) override {
        if (fCmds.empty()) return false;
        fDone.assign(fCmds.size(), false);
        bool any = false;
        for (size_t i = 0; i < fCmds.size(); i++) {
            fDone[i] = fCmds[i]->Do(p);
            any |= fDone[i];
        }
        return any;
    }
    void Undo(Project& p) override {
        // Reverse only the sub-commands whose Do() actually succeeded — a
        // failed Do() captured no rollback state, so its Undo() must not run.
        for (size_t i = fCmds.size(); i-- > 0; )
            if (i < fDone.size() && fDone[i])
                fCmds[i]->Undo(p);
    }
    std::string Name() const override { return fName; }

private:
    std::string                           fName;
    std::vector<std::unique_ptr<Command>> fCmds;
    std::vector<bool>                     fDone;   // which sub-Do()s succeeded
};

// --- the Project Settings window's edits (M3.6) -----------------------------

// The meter: `timeSig` and the tempo map's frame-0 meter together -- they are
// the same fact stored twice (Project::Clear resets both), so a change that
// wrote only one of them would leave the ruler and the transport disagreeing.
// Undo restores both.
class SetMeterCommand : public Command {
public:
    SetMeterCommand(int numerator, int denominator)
        : fNum(numerator), fDenom(denominator) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Meter"; }

private:
    int  fNum, fDenom;
    int  fOldNum = 4, fOldDenom = 4;         // the project's time signature
    int  fOldMapNum = 4, fOldMapDenom = 4;   // the map's frame-0 meter
    bool fCaptured = false;
};

// The project's own notes (free text, saved with the project). An edit like any
// other: it dirties the project and undoes cleanly.
class SetProjectNotesCommand : public Command {
public:
    explicit SetProjectNotesCommand(std::string notes)
        : fNotes(std::move(notes)) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Project Notes"; }

private:
    std::string fNotes;
    std::string fOld;
    bool        fCaptured = false;
};

// The project's sample rate. Frames are samples at the project's own rate, so
// this rescales the whole timeline by the ratio (src/model/ProjectTimebase.h)
// and, when asked, rewrites the media at the new rate first
// (src/model/ProjectResample.h) and repoints every clip at it.
//
// Undo restores the project exactly (a copy taken on the first Do: the model is
// plain data and this runs on the window thread). The FILES a resample wrote
// stay on disk -- they are new files beside the originals, and a redo overwrites
// them rather than making more.
class SetSampleRateCommand : public Command {
public:
    SetSampleRateCommand(double newRate, bool resampleMedia)
        : fNewRate(newRate), fResample(resampleMedia) {}

    bool Do(Project& p) override;
    void Undo(Project& p) override;
    std::string Name() const override { return "Set Sample Rate"; }

    // The rewrite the last Do() performed, old path -> new path (empty when
    // the media was not resampled, or when a file could not be converted).
    const std::vector<std::pair<std::string, std::string>>& Resampled() const {
        return fResampled;
    }

private:
    double  fNewRate;
    bool    fResample;
    Project fBefore;              // the exact state to go back to
    bool    fCaptured = false;
    std::vector<std::pair<std::string, std::string>> fResampled;
};

} // namespace daw
