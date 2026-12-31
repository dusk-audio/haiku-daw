// MidiLearn — bind a MIDI controller to a project parameter.
//
// A binding names a TARGET (a track's gain or pan, the master gain, or one
// parameter of one insert on a track) and a SELECTOR (a MIDI channel, -1 =
// any, and a CC number 0..127). The model owns the list on the Project; the
// engine only publishes the latest controller positions, and the UI pulse
// turns a moved controller into the ordinary undoable parameter command.
//
// Kit-free and host-testable: the mapping arithmetic, the list rules and the
// learn session are all here so the UI and the tests cannot disagree about
// what a CC means.
#pragma once

#include "types.h"
#include "Effect.h"

#include "../dsp/MeterMath.h"   // FaderFracToGain (the fader's own ceiling)

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace daw {

class Project;

// Selector limits. -1 is "any channel"; a real channel is 0..15 (the MIDI
// wire's zero-based channel, NOT the 1-based routing filter elsewhere).
constexpr int kMidiLearnAnyChannel = -1;
constexpr int kMidiLearnMaxChannel = 15;
constexpr int kMidiLearnMaxCc      = 127;

enum class MidiTarget : uint8_t {
    TrackGain = 0,
    TrackPan  = 1,
    MasterGain = 2,
    FxParam   = 3,
};

// One learned binding. `minValue`/`maxValue` are the parameter's own units;
// an empty range (max <= min) means "the target's full range", which is what
// every binding learned today carries. The fields exist now so a later
// limited-range item can fill them without changing the line format.
struct MidiBinding {
    MidiTarget target   = MidiTarget::TrackGain;
    TrackId    track    = kInvalidTrackId;   // TrackGain/TrackPan/FxParam
    int        fxIndex  = 0;                 // FxParam: index into Track::fx
    int        slot     = 0;                 // FxParam: parameter slot
    int        channel  = kMidiLearnAnyChannel;
    int        cc       = 0;
    float      minValue = 0.0f;
    float      maxValue = 0.0f;

    bool HasRange() const { return maxValue > minValue; }
};

inline bool MidiLearnValidChannel(int channel) {
    return channel >= kMidiLearnAnyChannel && channel <= kMidiLearnMaxChannel;
}

inline bool MidiLearnValidCc(int cc) {
    return cc >= 0 && cc <= kMidiLearnMaxCc;
}

// Structural validity only (no model lookup): the target's own fields and the
// selector are in range. `ValidMidiLearnTarget` below adds "and it exists".
inline bool MidiBindingValid(const MidiBinding& b) {
    if (!MidiLearnValidChannel(b.channel) || !MidiLearnValidCc(b.cc))
        return false;
    switch (b.target) {
        case MidiTarget::TrackGain:
        case MidiTarget::TrackPan:
            return b.track != kInvalidTrackId;
        case MidiTarget::MasterGain:
            return true;
        case MidiTarget::FxParam:
            return b.track != kInvalidTrackId && b.fxIndex >= 0 && b.slot >= 0;
    }
    return false;
}

// Same control/parameter, ignoring the selector: what "latest CC wins for a
// target" and "forget this control" both mean.
inline bool SameMidiTarget(const MidiBinding& a, const MidiBinding& b) {
    if (a.target != b.target) return false;
    switch (a.target) {
        case MidiTarget::TrackGain:
        case MidiTarget::TrackPan:
            return a.track == b.track;
        case MidiTarget::MasterGain:
            return true;
        case MidiTarget::FxParam:
            return a.track == b.track && a.fxIndex == b.fxIndex
                && a.slot == b.slot;
    }
    return false;
}

// Does this binding listen to (channel, cc)? An any-channel binding matches
// every channel; a specific one only its own.
inline bool MidiBindingMatches(const MidiBinding& b, int channel, int cc) {
    if (b.cc != cc) return false;
    if (b.channel == kMidiLearnAnyChannel) return true;
    return b.channel == channel;
}

inline const MidiBinding* FindMidiBinding(const std::vector<MidiBinding>& list,
                                          const MidiBinding& target) {
    for (const MidiBinding& b : list)
        if (SameMidiTarget(b, target)) return &b;
    return nullptr;
}

// Bind `b` to its target: an existing binding for the SAME target is replaced
// (the latest CC wins, as hardware surfaces do). One CC may drive several
// different targets. Invalid bindings are refused, never clamped in.
inline bool UpsertMidiBinding(std::vector<MidiBinding>& list,
                              const MidiBinding& b) {
    if (!MidiBindingValid(b)) return false;
    for (size_t i = list.size(); i > 0; --i)
        if (SameMidiTarget(list[i - 1], b))
            list.erase(list.begin() + (std::ptrdiff_t)(i - 1));
    list.push_back(b);
    return true;
}

// Remove every binding for `target`; true when something was removed.
inline bool RemoveMidiBinding(std::vector<MidiBinding>& list,
                              const MidiBinding& target) {
    bool removed = false;
    for (size_t i = list.size(); i > 0; --i)
        if (SameMidiTarget(list[i - 1], target)) {
            list.erase(list.begin() + (std::ptrdiff_t)(i - 1));
            removed = true;
        }
    return removed;
}

// Drop every binding whose target names `track` (track removal).
inline bool RemoveMidiBindingsForTrack(std::vector<MidiBinding>& list,
                                       TrackId track) {
    bool removed = false;
    for (size_t i = list.size(); i > 0; --i)
        if (list[i - 1].target != MidiTarget::MasterGain
            && list[i - 1].track == track) {
            list.erase(list.begin() + (std::ptrdiff_t)(i - 1));
            removed = true;
        }
    return removed;
}

// --- the value mapping ----------------------------------------------------

// Map a 7-bit controller value linearly into [lo, hi]. A binding with its own
// stored range uses that instead of the caller's full range. This is the ONLY
// place the 0..127 -> parameter-value mapping lives, so the preview, the
// command and the tests all agree.
inline float ApplyCc(const MidiBinding& b, int ccValue, float lo, float hi) {
    if (b.HasRange()) { lo = b.minValue; hi = b.maxValue; }
    if (ccValue < 0) ccValue = 0;
    if (ccValue > kMidiLearnMaxCc) ccValue = kMidiLearnMaxCc;
    const float t = (float)ccValue / (float)kMidiLearnMaxCc;
    return lo + (hi - lo) * t;
}

// The gain targets' own units are linear amplitude; their full range is the
// fader's, silence to the +12 dB ceiling. Pan is the model's -1..+1.
inline void MidiLearnGainRange(float* lo, float* hi) {
    if (lo) *lo = 0.0f;
    if (hi) *hi = FaderFracToGain(1.0f);
}
inline void MidiLearnPanRange(float* lo, float* hi) {
    if (lo) *lo = -1.0f;
    if (hi) *hi = 1.0f;
}

// Non-zero key that makes the command's CoalesceInto fold successive pulses of
// ONE binding's controller into a single undo step, and nothing else.
inline uint32_t MidiLearnCoalesceKey(const MidiBinding& b) {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t v) {
        h ^= v;
        h *= 16777619u;
    };
    mix((uint32_t)b.target);
    mix((uint32_t)(b.track & 0xffffffffu));
    mix((uint32_t)(b.track >> 32));
    mix((uint32_t)b.fxIndex);
    mix((uint32_t)b.slot);
    mix((uint32_t)(b.channel + 1));
    mix((uint32_t)b.cc);
    return h ? h : 1u;
}

// --- the learn session ----------------------------------------------------

// The armed control waiting for its first controller move. Keep it UI-side:
// the model only ever sees the finished binding.
class LearnSession {
public:
    void Arm(const MidiBinding& target) {
        fBinding = target;
        fBinding.channel = kMidiLearnAnyChannel;
        fBinding.cc = 0;
        fArmed = true;
    }
    void Cancel() { fArmed = false; }
    bool Armed() const { return fArmed; }
    const MidiBinding& Target() const { return fBinding; }

    // The first controller change after arming becomes the binding. Returns
    // true once, then disarms. `value` is accepted for the caller's symmetry
    // but deliberately unused: the binding is about the controller, not its
    // position when it happened to move.
    bool Offer(int cc, int channel, int value) {
        (void)value;
        if (!fArmed) return false;
        if (!MidiLearnValidCc(cc) || channel < 0 || channel > 15) return false;
        fBinding.cc = cc;
        fBinding.channel = channel;
        fArmed = false;
        return true;
    }

private:
    bool        fArmed = false;
    MidiBinding fBinding;
};

// --- the published snapshot's change gate ---------------------------------

struct CcChange {
    int cc      = 0;
    int channel = 0;
    int value   = 0;
};

// Tracks one controller snapshot. `channels` carry the MIDI channel + 1 (0 =
// "never moved"), so the very first move of a controller whose value is 0 is
// still a change. The counter is the gate: when it has not moved, no value is
// consulted at all -- what "the counter never bumped" must do.
class CcSnapshotTracker {
public:
    void Reset() {
        fHave = false;
        fCounter = 0;
        for (int i = 0; i < 128; i++) { fValues[i] = 0; fChannels[i] = 0; }
    }

    void Seed(uint32_t counter, const uint8_t* values,
              const uint8_t* channels) {
        fHave = true;
        fCounter = counter;
        for (int i = 0; i < 128; i++) {
            fValues[i]   = values ? values[i] : 0;
            fChannels[i] = channels ? channels[i] : 0;
        }
    }

    // True when the counter moved since the last Take(). `out` receives every
    // controller whose value or channel changed (possibly none: a repeated
    // controller value still bumps the counter).
    bool Take(uint32_t counter, const uint8_t* values,
              const uint8_t* channels, std::vector<CcChange>* out) {
        if (out) out->clear();
        if (!fHave) { Seed(counter, values, channels); return false; }
        if (counter == fCounter) return false;
        fCounter = counter;
        for (int cc = 0; cc < 128; cc++) {
            const uint8_t v  = values ? values[cc] : 0;
            const uint8_t ch = channels ? channels[cc] : 0;
            if (v == fValues[cc] && ch == fChannels[cc]) continue;
            fValues[cc] = v;
            fChannels[cc] = ch;
            if (!out) continue;
            CcChange c;
            c.cc = cc;
            c.value = (int)v;
            c.channel = ch > 0 ? (int)ch - 1 : 0;
            out->push_back(c);
        }
        return true;
    }

private:
    bool     fHave = false;
    uint32_t fCounter = 0;
    uint8_t  fValues[128] = {};
    uint8_t  fChannels[128] = {};
};

// --- model-aware helpers (MidiLearn.cpp) ----------------------------------

// The binding's target still exists in the project and its index is addressable.
bool ValidMidiLearnTarget(const Project& p, const MidiBinding& b);

// Drop every binding whose target is gone or out of range (a hand-edited file,
// a track or insert removed by a path outside a command).
void PruneMidiBindings(Project& p);

// Reconcile a track's insert bindings after `oldChain` became `newChain`: a
// binding whose insert is gone is dropped; one whose insert moved follows it
// when the identity (type + plugin) is unambiguous in both chains.
void ReconcileFxMidiBindings(Project& p, TrackId track,
                             const std::vector<EffectDesc>& oldChain,
                             const std::vector<EffectDesc>& newChain);

} // namespace daw
