// ClipStretch — the model-side policy of time-stretch (M7.2), kit-free.
//
// A clip may play slower or faster than its source without changing pitch. The
// model stores that as `Clip::stretchRatio`, an OUTPUT DURATION MULTIPLIER:
// 1.0 = off, 2.0 = twice as long (half speed), 0.5 = twice as fast. The pinned
// convention (see docs/agent-prompts/06-timestretch.md) is:
//
//     lengthFrames is the TIMELINE length (unchanged by stretching);
//     source frames consumed = lengthFrames / stretchRatio
//     (in the source file's own frames: lengthFrames / ratio * srcRate/projRate)
//
// Fades, fades, crossfades, automation and the transport all stay in the
// timeline domain, which is why the ratio lives only where source material is
// read: the engine's disk path, the exporter, and the waveform drawing.
//
// The two policy decisions here are the clamp and the drag derivation; both are
// host-tested (tests/stretch_tests.cpp) because getting them wrong is silent —
// a clip that reads past its trimmed span still sounds like audio.
//
// Pitch-shift (package 64) composes the two stages that already exist rather
// than adding a DSP class: reading the source P times faster (`rateFactor`)
// transposes it by `semis`, and handing the Stretcher the ratio r * P restores
// the timeline length. Source frames consumed stay lengthFrames / r: the pitch
// cancels out of the span (read P times faster, stretched back by r * P).
#pragma once

#include "Project.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace daw {

// The ratio range the model accepts. Below 0.25 (4x) WSOLA smears transients
// audibly; above 4.0 (4x slower) the same. Both the command and the loader
// clamp into this range, so a hand-edited or damaged file cannot put the
// engine into a state the DSP was never designed for.
constexpr double kMinStretchRatio = 0.25;
constexpr double kMaxStretchRatio = 4.0;

// Clamp a ratio into the accepted range. Non-positive and NaN values (a
// hand-edited file, a division that went wrong) mean "no stretch" — 1.0 — not
// "the minimum", because a garbage value must never silently turn into a 4x
// stretch.
inline double ClampStretchRatio(double r) {
    if (!(r > 0.0)) return 1.0;                 // NaN, 0, negative
    if (r < kMinStretchRatio) return kMinStretchRatio;
    if (r > kMaxStretchRatio) return kMaxStretchRatio;
    return r;
}

// How close to 1.0 a ratio has to be to count as "not stretched". A value this
// near 1 is 1: routing it through the stretch stage would window the audio for
// nothing, and a file that rounds a ratio to 1.000000001 must not make the
// engine and the exporter take different paths.
constexpr double kStretchEpsilon = 1e-6;

// A clip's effective ratio: always in range, even for a model built without the
// command (a loaded file, a test fixture).
inline double ClipStretchRatio(const Clip& c) {
    return ClampStretchRatio(c.stretchRatio);
}

// True for a clip that actually needs the stretch stage. The engine, the
// exporter, the drawing and the serializer all key their stretch path off this,
// so a ratio of 1.0 keeps exactly the code path (and the exact bytes) it had
// before the feature existed.
inline bool ClipIsStretched(const Clip& c) {
    return std::fabs(ClipStretchRatio(c) - 1.0) > kStretchEpsilon;
}

// The clip's referenced source span, in SOURCE FILE frames: what playback reads
// from `sourceOffset` onward. (Timeline length divided by the ratio, then
// converted to the file's own rate.)
inline double ClipSourceSpanFrames(const Clip& c, double srcRate, double projRate) {
    const double rate = (srcRate > 0.0 && projRate > 0.0) ? srcRate / projRate : 1.0;
    return (double)c.lengthFrames * rate / ClipStretchRatio(c);
}

// The ratio a stretch-to-fit drag to `newTimelineLen` produces.
//
// It is derived from the clip's CURRENT SOURCE SPAN — the material the clip
// references today, lengthFrames / oldRatio — and never from the source file's
// whole length: a clip is a non-destructive window into its file (a loop
// dragged in from the browser is always trimmed), so the file length would both
// compute a wildly wrong ratio and drag material the user trimmed away into the
// clip.
//
// `fileFrames` is the source file's frame count (0 = unknown, no clamp). When
// it is known, the span is clamped to what the file actually holds from
// `sourceOffset`: a clip whose span already runs off the end of its file (a
// truncated take, a hand-edited project) still derives a finite ratio from the
// material that exists instead of asking for material that never did.
inline double StretchRatioForDrag(const Clip& c, Frame newTimelineLen,
                                  Frame fileFrames, double srcRate,
                                  double projRate) {
    const double rate = (srcRate > 0.0 && projRate > 0.0) ? srcRate / projRate : 1.0;
    double spanSrc = ClipSourceSpanFrames(c, srcRate, projRate);
    if (fileFrames > 0) {
        const double avail = (double)(fileFrames - c.sourceOffset);
        if (avail < spanSrc) spanSrc = avail;   // clamp to the file's real end
    }
    if (spanSrc < 1.0) spanSrc = 1.0;           // degenerate: keep it finite
    const double spanTimeline = spanSrc / rate; // that span, in timeline frames
    return ClampStretchRatio((double)newTimelineLen / spanTimeline);
}

// --- pitch-shift (package 64) -------------------------------------------
//
// The pinned range, in semitones. Widths beyond an octave in either direction
// push the composed stage (r * P) far enough past what WSOLA was tuned for
// that the smearing stops being musical; the command and the loader both clamp
// into this range, so a hand-edited file cannot put the DSP elsewhere.
constexpr int kMinPitchSemis = -12;
constexpr int kMaxPitchSemis = 12;

inline int ClampPitchSemis(int semis) {
    if (semis < kMinPitchSemis) return kMinPitchSemis;
    if (semis > kMaxPitchSemis) return kMaxPitchSemis;
    return semis;
}

// 2^(semis/12): the factor the source is read faster by to transpose it. The
// endpoints are exact in IEEE double (2.0, 0.5, 1.0), which is what lets the
// tests pin them with ==.
inline double PitchFactor(int semis) {
    return std::pow(2.0, (double)ClampPitchSemis(semis) / 12.0);
}

// A clip's pitch factor, read through the clamp like its stretch ratio.
inline double ClipPitchFactor(const Clip& c) {
    return PitchFactor(c.pitchSemis);
}

// What the stretch/pitch stage does for one clip. The engine, the exporter and
// the drawing all call ClipStretchStage() and nothing else, so they cannot
// disagree about WHEN the stage runs or what it is handed:
//
//   needed     true when the stage must run at all (stretched OR pitched); a
//              false stage is today's decode -> resample -> ring path, which
//              is what keeps a 0-semis, unstretched clip byte-identical;
//   ratio      what the Stretcher is prepared with: r * P (output duration per
//              resampled frame), which restores the timeline length;
//   rateFactor P: the resampler's input rate is the source's scaled by this.
struct StretchStage {
    bool   needed     = false;
    double ratio      = 1.0;
    double rateFactor = 1.0;
};

inline StretchStage ClipStretchStage(const Clip& c) {
    const double r = ClipStretchRatio(c);
    const double P = ClipPitchFactor(c);
    StretchStage s;
    s.needed     = ClipIsStretched(c) || ClampPitchSemis(c.pitchSemis) != 0;
    s.ratio      = r * P;
    s.rateFactor = P;
    return s;
}

// The clip's pitch readout, shared by the strip's field/badge and the tests:
// "0 st", "+3 st", "-2 st". The badge only shows a non-zero value; the field
// shows "0 st" dim so the control is discoverable before the first edit.
inline std::string ClipPitchLabel(int semis) {
    const int s = ClampPitchSemis(semis);
    char buf[16];
    if (s == 0) std::snprintf(buf, sizeof(buf), "0 st");
    else        std::snprintf(buf, sizeof(buf), "%+d st", s);
    return std::string(buf);
}

} // namespace daw
