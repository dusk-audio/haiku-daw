// The Project model: the single source of truth for a session.
//
// Pure data + lookup helpers. It knows nothing about audio buffers, the
// Media Kit, or the UI. All *mutation* goes through the command stack
// (see Command.h) so undo/redo and (later) serialization have one funnel.
#pragma once

#include "types.h"
#include "Effect.h"
#include "Automation.h"
#include "AutoWrite.h"
#include "TempoMap.h"
#include "Instrument.h"
#include "Fade.h"
#include "MidiLearn.h"

#include <string>
#include <vector>

namespace daw {

// A region of source material placed on a track's timeline. Non-destructive:
// a clip references a source file + an offset into it; it never owns audio.
struct Clip {
    ClipId      id           = kInvalidClipId;
    Frame       startFrame   = 0;   // position on the track timeline
    Frame       lengthFrames = 0;
    Frame       sourceOffset = 0;   // where in the source playback begins
    std::string sourcePath;         // audio/MIDI file this clip plays
    Frame       fadeInFrames  = 0;
    Frame       fadeOutFrames = 0;
    float       gain          = 1.0f;   // per-clip linear gain (1.0 = unity)
    // Loop-record take comping: clips sharing a takeGroup (>0) are stacked
    // alternatives; only the one with takeActive sounds. 0 = an ordinary clip.
    int         takeGroup     = 0;
    bool        takeActive    = true;
    // Clip depth (M2.5). `name` is the display name (empty = the file's base
    // name); `colorIndex` 0 = inherit the track's colour, like MidiClip's;
    // `muted` silences the clip without touching the track (the engine, the
    // exporter and the crossfade partner rule all honour it); `fadeShape` is
    // the curve the clip's own fades render with (an auto-crossfade's
    // contribution renders equal-power regardless -- see Crossfade.h).
    std::string name;
    int         colorIndex    = 0;
    bool        muted         = false;
    FadeShape   fadeShape     = FadeShape::Linear;
    // Time-stretch (M7.2) and pitch-shift (package 64). `stretchRatio` is an
    // OUTPUT DURATION MULTIPLIER: 1.0 = play as recorded, 2.0 = twice as long
    // (half speed), 0.5 = twice as fast; pitch is unchanged. `lengthFrames`
    // above stays the TIMELINE length, so the source frames consumed are
    // lengthFrames / stretchRatio (see model/ClipStretch.h for the pinned
    // convention and the range clamp). `pitchSemis` transposes the clip by
    // that many semitones (-12..+12, 0 = as recorded) at the SAME timeline
    // length: the source is read 2^(semis/12) times faster and the stretcher
    // is handed the composed ratio stretchRatio * factor, so position, trim
    // and stretch are untouched and the source span does not change.
    double      stretchRatio  = 1.0;
    int         pitchSemis    = 0;
};

// A single MIDI note. Its position is in frames RELATIVE to the containing
// MidiClip's start (see MidiClip). Pitch is a MIDI note number (60 = middle C).
struct MidiNote {
    int   pitch        = 60;    // 0..127
    int   velocity     = 100;   // 1..127
    Frame startFrame   = 0;     // relative to the clip start
    Frame lengthFrames = 0;
    // Render-only, never serialized, 0 for every note a user edits: the pitch
    // bend's phase advance (frames) up to this note's start, so a voice can keep
    // its oscillator phase continuous across a bend step without carrying any
    // history. Filled when the notes are flattened for playback (see
    // model/MidiExpression.h); ProjectIO neither writes nor reads it.
    double bendPhaseFrames = 0.0;
};

// A non-note MIDI channel event stored on a MIDI region: control change, pitch
// bend, program change, or channel aftertouch. Clip-relative like MidiNote; the
// track's channel is implicit (per-track synth), matching MidiNote. These feed
// CC lanes and are applied by the synth alongside notes. (Distinct from the
// live-transport daw::MidiEvent in midi/MidiEvent.h, which carries channel +
// arrival time; this is the placed, timeline model form.)
struct MidiClipEvent {
    enum Type { CC = 0, PitchBend = 1, Program = 2, ChannelPressure = 3 };
    int   type       = CC;
    Frame startFrame = 0;   // clip-relative
    int   data       = 0;   // CC: controller number (0..127); else unused
    int   value      = 0;   // CC / Program / ChannelPressure: 0..127;
                            // PitchBend: 0..16383 (8192 = center)
};

// A MIDI region on a MIDI track: a movable/copyable container of notes (and
// non-note events), the MIDI analogue of an audio Clip. Content is stored
// clip-relative so the whole region moves as a unit. The region is a
// non-destructive playback window: only content whose start lies within
// [0, lengthFrames) sounds; content outside is kept (e.g. after trimming) but
// silent. See Track::CollectNotes / CollectEvents.
struct MidiClip {
    ClipId                id           = kInvalidClipId;
    Frame                 startFrame   = 0;   // position on the track timeline
    Frame                 lengthFrames = 0;   // region length (the window)
    std::vector<MidiNote> notes;              // clip-relative
    std::vector<MidiClipEvent> events;        // CC/PB/PC/pressure, clip-relative
    int                   colorIndex   = 0;   // UI tint (0 = inherit track)
    // Velocity fades (in clip-relative frames): notes starting inside the
    // fade-in ramp up from silence; notes inside the fade-out ramp down. A MIDI
    // region "fade" scales note velocity by start position (Logic-style).
    Frame                 fadeInFrames  = 0;
    Frame                 fadeOutFrames = 0;
    // Loop-record take comping: regions sharing a takeGroup (>0) are stacked
    // alternatives; only the one with takeActive sounds/draws. 0 = ordinary.
    int                   takeGroup     = 0;
    bool                  takeActive    = true;
    // M2.5: a region mutes like an audio clip does, so the Mute tool means one
    // thing whichever block it is pointed at. CollectNotes/CollectEvents skip
    // a muted region; the timeline draws it dimmed.
    bool                  muted         = false;
};

// Shift a region's clip-relative content by `delta` frames, so it keeps its
// ABSOLUTE timeline position when the region's start moves by `delta`. Every
// edit that moves a region's start WITHOUT moving the region (a front trim) has
// to do this, or the music slides along with the edge.
//
// Content pushed outside [0, lengthFrames) keeps its (possibly negative)
// offset rather than being clamped or dropped: the region is a non-destructive
// window, so widening it again must bring the content back, and
// CollectNotes/CollectEvents already skip whatever falls outside.
inline void RebaseMidiContent(MidiClip& c, Frame delta) {
    for (MidiNote& n : c.notes)       n.startFrame -= delta;
    for (MidiClipEvent& e : c.events) e.startFrame -= delta;
}

// The input a track records from. A MIDI track records from a MIDI endpoint,
// matched by *name* (e.g. "/dev/midi/usb/0-0") so the assignment survives the
// endpoint-id reassignment that happens across sessions/reboots. An audio track
// records from an input DEVICE, also matched by name, and from a channel pair
// on it (M5): an 8-channel interface can therefore feed eight mono tracks, one
// device channel each. kNone = armed to nothing.
struct InputSource {
    enum Kind { kNone = 0, kAudioDefault = 1, kMidi = 2 };
    int         kind    = kNone;
    std::string name;          // MIDI endpoint name; "" for the default input
    int         channel = 0;   // MIDI channel filter (0 = all). Audio: the
                               // pre-M5 field, kept for older files; the audio
                               // address is device/channelL/channelR below.
    // --- multichannel audio addressing (M5) ---------------------------------
    std::string device;        // audio input node name; "" = system default
    int         channelL = 0;  // 0-based device channel: left, or the only one
    int         channelR = 1;  // 0-based device channel: right (stereo tracks)
};

// An aux send: taps a track's signal and adds `level` * signal into `dest`
// (an aux Bus). Post-fader (the default) taps after the track's fader+fx;
// pre-fader taps the raw pre-fader signal. `dest == kInvalidTrackId` is unused.
struct Send {
    TrackId dest     = kInvalidTrackId;
    float   level    = 1.0f;    // linear send gain
    bool    preFader = false;   // false = post-fader (typical for reverb/delay)
};

// Automation of one effect parameter: fxIndex into the track's fx chain, the
// parameter slot within that effect, and the breakpoint lane (absolute value).
struct FxAutoLane {
    int            fxIndex = 0;
    int            slot    = 0;
    AutomationLane lane;
};

// One region's notes, clip-relative: in-window content only, with the region's
// velocity fades applied and each note clamped to the window (a region trim or a
// loop-take boundary bounds a note — MidiOps.h relies on that). The shared body
// of CollectNotes() and CollectPlaybackNotes().
inline std::vector<MidiNote> FlattenMidiClip(const MidiClip& c) {
    std::vector<MidiNote> out;
    out.reserve(c.notes.size());
    for (const MidiNote& n : c.notes) {
        if (n.startFrame < 0 || n.startFrame >= c.lengthFrames)
            continue;
        // Velocity fade by the note's start position within the region.
        float f = 1.0f;
        if (c.fadeInFrames > 0 && n.startFrame < c.fadeInFrames)
            f = (float)n.startFrame / (float)c.fadeInFrames;
        if (c.fadeOutFrames > 0) {
            const Frame fo = c.lengthFrames - c.fadeOutFrames;
            if (n.startFrame > fo)
                f *= (float)(c.lengthFrames - n.startFrame)
                     / (float)c.fadeOutFrames;
        }
        int vel = (int)(n.velocity * f + 0.5f);
        if (vel < 1) vel = 1; if (vel > 127) vel = 127;
        // Clamp the note to the region window: a note must not sound past
        // its clip's end (a region trim / loop-take boundary bounds it).
        Frame len = n.lengthFrames;
        const Frame room = c.lengthFrames - n.startFrame;
        if (len > room) len = room;
        if (len < 1)    len = 1;
        out.push_back({ n.pitch, vel, n.startFrame, len });
    }
    return out;
}

// A track's channel width (M5). Stereo is the default so every project written
// before this field existed keeps behaving exactly as it did; a mono track
// records one device channel into a 1-channel take and pans as a mono source.
enum class TrackChannels { Mono = 0, Stereo = 1 };

struct Track {
    TrackId           id    = kInvalidTrackId;
    TrackType         type  = TrackType::Audio;
    std::string       name;
    float             gain  = 1.0f;   // linear, 1.0 = unity
    float             pan   = 0.0f;   // -1 = L, 0 = center, +1 = R
    bool              muted = false;
    bool              soloed = false;
    bool              armed  = false;
    bool              inputMonitor = false;  // hear the input live w/o record-enable
    bool              soloSafe = false;      // stays audible even when another solos
    int               muteGroup = 0;         // >0 = mute-group id; muting any member mutes all
    // Mixer strip extras (M3.4). `trim` is the INPUT trim: a gain applied to
    // the track's own material ahead of its fader and its inserts (the console
    // meaning of the word), `phaseInvert` flips that material's polarity, and
    // `soloGroup` is the solo analogue of `muteGroup`: soloing any member
    // solos every member. All three are separate from gain/pan so gain/pan
    // automation cannot drop them.
    float             trim = 1.0f;           // linear, 1.0 = unity (ceiling 4.0)
    bool              phaseInvert = false;   // polarity flip on this track
    int               soloGroup = 0;         // >0 = solo-group id
    TrackId           output = kInvalidTrackId;  // routing target; 0 = master
    int               colorIndex = 0;   // index into the UI track-color palette
    int               height     = 72;  // lane height in pixels (UI)
    // M2.6: the lane folds to a title strip (the header's fold triangle). A
    // property of the track, not of the view: it persists with the project
    // (`trackfold`), undoes, and the drawing/geometry read it in one place.
    bool              collapsed  = false;
    std::vector<Clip>       clips;      // audio clips, kept sorted by startFrame
    std::vector<MidiClip>   midiClips;  // MIDI regions (Midi tracks)
    std::vector<EffectDesc> fx;       // ordered per-track effect chain
    std::vector<Send>       sends;    // aux sends into buses
    AutomationLane          gainAuto; // volume envelope (absolute gain; empty = static)
    AutomationLane          panAuto;  // pan envelope (absolute pan; empty = static)
    std::vector<FxAutoLane> fxAuto;   // effect-parameter automation lanes
    // Automation write/touch/latch (62): the mode is a property of the pass,
    // not of one lane. Read is the default and the pre-62 behaviour; the other
    // modes are serialized on their own optional `trackauto` line.
    AutoMode                autoMode = AutoMode::Read;
    InstrumentDesc          instrument; // voice: synth or soundfont (MIDI tracks)
    InputSource             input;    // record input (MIDI endpoint / audio in)

    // Freeze (render-to-audio): when frozen, the track plays a single rendered
    // clip with its fx/fader baked in, and its pre-freeze content is stashed
    // below so Unfreeze can restore it exactly. The stash is runtime-only (not
    // serialized): a saved project stores the frozen clip as ordinary audio, so
    // reloading loses the ability to unfreeze (re-freeze instead).
    bool                    frozen = false;
    std::vector<Clip>       freezeClips;   // pre-freeze audio clips
    std::vector<MidiClip>   freezeMidi;    // pre-freeze MIDI regions
    std::vector<EffectDesc> freezeFx;      // pre-freeze effect chain
    float                   freezeGain = 1.0f;  // pre-freeze fader
    float                   freezePan  = 0.0f;  // pre-freeze pan
    TrackType               freezeType = TrackType::Audio;  // pre-freeze type

    // M5: how wide this track's audio is. Mono takes the single device channel
    // `input.channelL`; stereo takes `channelL`/`channelR` as a pair. Kept at
    // the end of the data members on purpose (Project.h is edited by several
    // packages at once); serialized as `trackchans` and written only for mono,
    // so a file without the line loads as stereo -- what every earlier build
    // did with every take.
    TrackChannels           channels = TrackChannels::Stereo;

    Clip*       FindClip(ClipId id);
    const Clip* FindClip(ClipId id) const;
    MidiClip*       FindMidiClip(ClipId id);
    const MidiClip* FindMidiClip(ClipId id) const;

    // Flatten all MIDI regions into absolute-timeline notes for playback:
    // each clip's in-window notes offset by the clip start. Off the RT thread
    // (the engine snapshots the result when building its graph).
    std::vector<MidiNote> CollectNotes() const {
        std::vector<MidiNote> out;
        for (const MidiClip& c : midiClips) {
            if (c.takeGroup > 0 && !c.takeActive)
                continue;   // inactive loop-record take: silent
            if (c.muted)
                continue;   // per-region mute (M2.5): nothing from it sounds
            for (MidiNote n : FlattenMidiClip(c)) {
                n.startFrame += c.startFrame;
                out.push_back(n);
            }
        }
        return out;
    }

    // Flatten all MIDI regions' non-note events into absolute-timeline events,
    // the CC/PB/PC/pressure analogue of CollectNotes: each in-window event of an
    // active take, offset by its clip start. Off the RT thread (snapshotted).
    std::vector<MidiClipEvent> CollectEvents() const {
        std::vector<MidiClipEvent> out;
        for (const MidiClip& c : midiClips) {
            if (c.takeGroup > 0 && !c.takeActive)
                continue;   // inactive loop-record take: silent
            if (c.muted)
                continue;   // per-region mute (M2.5)
            for (const MidiClipEvent& e : c.events) {
                if (e.startFrame < 0 || e.startFrame >= c.lengthFrames)
                    continue;   // outside the region window
                MidiClipEvent ev = e;
                ev.startFrame = c.startFrame + e.startFrame;
                out.push_back(ev);
            }
        }
        return out;
    }

    // The PLAYBACK form of CollectNotes(): the same notes with the CC64 pedal
    // applied per region, so a key-up that lands while the pedal is down keeps
    // the note sounding until the pedal lifts (or the key is struck again) —
    // bounded by the region window, exactly as the live input path behaves.
    // Editing, drawing and SMF export use the raw notes; the engine and the
    // Exporter render these. Defined in Project.cpp (model/Sustain.h and this
    // header include each other's types). See model/Sustain.h for the policy.
    std::vector<MidiNote> CollectPlaybackNotes() const;
};

// A named position marker on the timeline (absolute frames). Kept sorted by
// frame in Project::markers.
struct Marker {
    Frame       frame = 0;
    std::string name;
};

class Project {
public:
    double        sampleRate = 48000.0;
    double        tempoBPM   = 120.0;   // initial tempo (frame-0 of tempoMap)
    float         masterGain = 1.0f;   // linear, applied to the summed output
    std::vector<EffectDesc> masterFx;  // master bus effect chain (post-sum)
    TimeSignature timeSig;
    TempoMap      tempoMap;            // variable tempo + meter (authoritative)
    Transport     transport;
    std::vector<Marker> markers;      // named position markers (sorted by frame)
    // MIDI learn bindings (spec 63). Empty by default and written only when
    // non-empty, so a project that never learns a controller stays
    // byte-identical to the format before it.
    std::vector<MidiBinding> midiLearn;
    // The project's own notes (M3.6): free text the Project Settings window
    // edits, saved with the project. Empty writes no line at all, so a project
    // that never uses it stays byte-identical to the format before it.
    std::string   notes;

    const std::vector<Track>& Tracks() const { return fTracks; }
    std::vector<Track>&       Tracks()       { return fTracks; }

    Track*       FindTrack(TrackId id);
    const Track* FindTrack(TrackId id) const;

    // ID allocation. Commands call these so ids are unique across the
    // session lifetime (and never reused, which keeps undo history sane).
    TrackId NextTrackId() { return ++fLastTrackId; }
    ClipId  NextClipId()  { return ++fLastClipId; }

    // Reset to an empty session (used before loading a project from disk).
    // Resets ALL project state — otherwise reloading into a reused Project
    // instance would accumulate master effects and inherit stale scalars for
    // any line an older/partial file omits.
    void Clear() {
        fTracks.clear();
        masterFx.clear();
        sampleRate = 48000.0;
        tempoBPM   = 120.0;
        masterGain = 1.0f;
        timeSig    = TimeSignature{};
        tempoMap   = TempoMap{};
        transport  = Transport{};
        markers.clear();
        midiLearn.clear();
        notes.clear();
        fLastTrackId = kInvalidTrackId;
        fLastClipId  = kInvalidClipId;
    }

    // After loading tracks/clips with explicit ids, bump the allocators so
    // newly created tracks/clips never reuse a loaded id.
    void ReserveIds(TrackId maxTrack, ClipId maxClip) {
        if (maxTrack > fLastTrackId) fLastTrackId = maxTrack;
        if (maxClip  > fLastClipId)  fLastClipId  = maxClip;
    }

    // Direct mutators — intended to be called by Command objects, not by
    // the UI. Return success so commands can assert their preconditions.
    bool AddTrack(const Track& t);
    bool InsertTrack(size_t index, const Track& t);   // for faithful undo
    bool RemoveTrack(TrackId id);
    int  IndexOfTrack(TrackId id) const;              // -1 if not found
    bool MoveTrack(size_t from, size_t to);           // reorder within the list
    bool AddClip(TrackId track, const Clip& c);
    bool RemoveClip(TrackId track, ClipId clip);
    bool AddMidiClip(TrackId track, const MidiClip& c);
    bool RemoveMidiClip(TrackId track, ClipId clip);

private:
    std::vector<Track> fTracks;
    TrackId            fLastTrackId = kInvalidTrackId;
    ClipId             fLastClipId  = kInvalidClipId;
};

} // namespace daw
