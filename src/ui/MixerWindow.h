// MixerWindow — a horizontal rack of channel strips + a master strip.
//
// Native vector drawings (a single MixerStripsView) share the application's
// System and optional Dark tokens. The view can run in a floating console or
// in MainWindow's editor dock; it holds a snapshot of the mix state, edits the local copy on mouse
// input, and posts changes to the main window (kMsgApplyMix / kMsgApplyMaster).
// The main window pushes live per-track peaks via kMsgMixPeaks.
//
// Geometry (package 52): the rack scrolls horizontally under a real BScrollBar
// and the MASTER strip is pinned to the view's right edge, outside the scrolling
// content — on a small screen the master used to be at the far end of the rack,
// off-window, with nothing saying so.
#pragma once


#include "Theme.h"   // ThemeAware (T1)
#include "../model/MidiLearn.h"
#include "../dsp/MeterMath.h"   // PeakHold / ClipLatch (the strip meters)
#include <Messenger.h>
#include <ScrollBar.h>
#include <View.h>
#include <Window.h>

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace daw {

// One insert, as much of it as a mixer strip has to draw. The strip shows a
// label and a bypass dot, so the snapshot carries a label and a bypass flag --
// not an EffectDesc. Deliberate: the mixer runs on its own looper and must not
// hold model structures it could then be tempted to edit, and the label for an
// LV2 insert needs a host lookup that only the main thread does safely.
//
// The consequence is that the mixer cannot post a chain-replace the way the
// inspector does (it has no descriptors to replace it WITH), so every insert
// edit here posts an intent -- bypass this index, move this index -- and the
// main window turns it into a command against the real chain.
struct MixerInsertInfo {
    std::string name;
    bool        bypassed = false;
};

// One aux send, as much of it as the strip draws: where it goes and how loud
// it is. Same rule as MixerInsertInfo -- a label, not a model structure.
struct MixerSendInfo {
    std::string label;    // the destination's short name
    float       level = 1.0f;
};

struct MixerStripInfo {
    uint64      trackId;
    std::string name;
    float       gain;    // linear, shared MeterMath fader range (1.0 == unity)
    float       pan;     // -1..+1 (0 == center)
    bool        muted;
    bool        soloed;
    bool        armed = false;
    bool        inputMonitor = false;
    int         colorIndex = 0;
    int         type = 0;        // 0 audio, 1 midi, 2 bus
    std::vector<MixerInsertInfo> fx;   // the insert chain, in order
    // Mixer strip extras (M3.4).
    float       trim = 1.0f;           // input trim (linear; kTrackTrimMax ceiling)
    bool        phaseInvert = false;   // polarity flip
    int         soloGroup = 0;         // >0 = the strip's solo group
    std::vector<MixerSendInfo> sends;  // the aux sends, in the model's order
    bool        hasInput = false;
    std::string inputLabel;      // readable input route, supplied by main window
    std::string outLabel;        // "Mst" or a bus name
    // The track's automation-lane mode (0 Off / 1 Gain / 2 Pan / 3+ an fx lane),
    // which the strip's Auto button cycles. The MODE lives in the timeline's view
    // state, so it travels here or the lamp could not be lit at all.
    int         autoMode = 0;
};

// One strip's edited state -> the model. Fields: int64 "track", float "gain",
// float "pan", bool "mute", bool "solo", and (M3.4) float "trim", bool
// "phase", int32 "sgroup".
constexpr uint32 kMsgApplyMix    = 'mxap';
// One send's level (M3.4): int64 "track", int32 "index", float "level". A knob
// drag posts continuously and the window coalesces it into one undo step.
constexpr uint32 kMsgMixSend     = 'mxsl';
// The inline level field's commit, handled INSIDE the strips view (the field
// is its child): string "text" is the dB figure.
constexpr uint32 kMsgMixLevelCommit = 'mxlc';
// Master gain -> the model. Field: float "gain".
constexpr uint32 kMsgApplyMaster = 'mmst';
// Live peaks pushed from the main window. Per track: int64 "tid", float "pl",
// "pr"; plus master float "mpl","mpr" and — for the master strip's RMS line —
// "mrl"/"mrr". Per-TRACK RMS is deliberately absent: the engine meters stereo
// RMS on the master only, so a strip has no RMS to draw and does not fake one.
constexpr uint32 kMsgMixPeaks    = 'mpks';
// Refreshed strip STATE pushed from the main window when the model changes
// elsewhere (mute/solo/arm/fx/routing). Per strip the same fields the mixer
// snapshot uses; master gain in float "mg".
//
// The insert chains travel as ONE flat run of int32 "fx" (this strip's insert
// count), string "fxn" and bool "fxb" across all strips, sliced by the counts in
// strip order -- the same shape kMsgApplyFx already uses for its parameters,
// because a BMessage cannot nest an array per strip.
constexpr uint32 kMsgMixStrips   = 'mstr';
// Strip section buttons -> the main window (which owns the model + editors).
// All carry int64 "track".
constexpr uint32 kMsgMixArm      = 'mxar';   // toggle record-enable
constexpr uint32 kMsgMixMon      = 'mxmn';   // toggle input monitor
constexpr uint32 kMsgMixFx       = 'mxfx';   // open the effects editor; optional
                                             // int32 "slot" opens on one insert
constexpr uint32 kMsgMixSends    = 'mxsn';   // open the sends editor
constexpr uint32 kMsgMixInst     = 'mxis';   // open the instrument editor
constexpr uint32 kMsgMixSelect   = 'mxse';   // select the track (inspector focus)
// The routing pair the strip's In and ->Bus buttons open, and the automation
// mode the Auto button cycles. They carry int64 "track" plus, for the two
// pickers, float "x"/"y" — the SCREEN point to open the popup at, taken from the
// button that was clicked, so the menu appears where the user pointed. The
// pickers are the inspector's own (InspectorView::PickInput / PickOutput): one
// code path, so the strip's choice and the inspector's choice cannot diverge.
constexpr uint32 kMsgMixInput    = 'mxin';
constexpr uint32 kMsgMixOutput   = 'mxou';
constexpr uint32 kMsgMixAuto     = 'mxau';
// Insert-slot edits. The mixer holds a snapshot, not descriptors, so these name
// what to do and the main window does it to the real chain (see MixerInsertInfo).
constexpr uint32 kMsgMixFxBypass = 'mxfb';   // + int32 "fx": toggle that insert
constexpr uint32 kMsgMixFxMove   = 'mxfm';   // + int32 "from","to": reorder
constexpr uint32 kMsgMixFxAdd    = 'mxfa';   // open the plugin browser for it

// Bring the (already open) mixer to the front. The main window sends this
// instead of opening a second rack (M1.4).
constexpr uint32 kMsgMixerActivate = 'mxac';

// A BScrollBar that reports its value instead of scrolling a target view: the
// rack is panned by a pixel offset (StripX subtracts it), not by moving the
// view's bounds, so the default behaviour (ScrollBy on a target) is the wrong
// mechanism. With no target set, BScrollBar only updates itself and calls this
// virtual, which is the hook. (The same shape TimelineView uses for the same
// reason; kept separate because the two views' scrolling are independent.)
class MixerScrollBar : public BScrollBar {
public:
    MixerScrollBar(const char* name, orientation dir, float min, float max,
                   std::function<void(float)> onValue);
    void ValueChanged(float newValue) override;

private:
    std::function<void(float)> fOnValue;
};

class MixerStripsView : public BView, public ThemeAware {
public:
    void ApplyTheme() override;   // T1: the cached lane colour
public:
    MixerStripsView(BRect frame, std::vector<MixerStripInfo> strips,
                    float masterGain, BMessenger apply);

    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MouseUp(BPoint where) override;
    void MessageReceived(BMessage* msg) override;   // wheel + scrollbar
    void KeyDown(const char* bytes, int32 numBytes) override;
    void AttachedToWindow() override;
    void FrameResized(float w, float h) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;

    // The rack uses one geometry definition for drawing, interaction and UI
    // tests. A compact dock folds the long lists into editor buttons while
    // keeping the channel's level, pan and trim directly usable.
    enum class Control {
        Input, Output, Inserts, InsertSlot, InsertBypass, Sends, SendKnob,
        Trim, Pan, Level, Fader, Clip, Monitor, Arm, Mute, Solo, SoloGroup,
        Automation, Instrument, Phase, Name
    };
    BRect ControlRect(int strip, Control control, int slot = 0) const;
    bool CompactLayout() const;
    float StripWidth() const;
    bool GestureActive() const { return fDrag != Drag::None; }
    uint64 FullPaintCount() const { return fFullPaintCount; }
    uint64 MeterPaintCount() const { return fMeterPaintCount; }

    void SetPeaks(const std::map<uint64_t, std::pair<float, float>>& peaks,
                  float masterL, float masterR,
                  float masterRmsL = -1.0f, float masterRmsR = -1.0f);
    // Replace the strip state from a refresh (ignored mid-drag so it doesn't
    // disrupt a fader/pan gesture).
    void SetStrips(std::vector<MixerStripInfo> strips, float masterGain);
    // New/Open replaces the session even while this persistent dock is in a
    // gesture. Discard all transient state before pushing the new snapshot;
    // reused track ids must not retain meters or receive the old gesture.
    void ResetSession();
    // MIDI learn (spec 63): the bindings for the strip badges and the armed
    // target for the highlight. Pushed by MainWindow.
    void SetMidiLearnState(bool armed, const MidiBinding& armedTarget,
                           const std::vector<MidiBinding>& bindings);
    void SetProjectGeneration(int64 generation) { fProjectGeneration = generation; }
    int64 ProjectGeneration() const { return fProjectGeneration; }

    // The strip state this rack is showing. Read by the functional test to
    // prove a drag elsewhere (the timeline's header fader) has ALREADY reached
    // it mid-gesture -- the rack's snapshot is the observable the inspector,
    // which draws straight from the model, cannot offer.
    const std::vector<MixerStripInfo>& Strips() const { return fStrips; }
    // The master gain the rack is showing (the same observable for the master
    // fader: the model's value, as this window last heard it).
    float MasterGain() const { return fMasterGain; }
    // The same snapshot and latch state DrawStrip consumes. Readers hold the
    // host window's lock, just as for Strips() and MasterGain().
    std::pair<float, float> PeakFor(uint64 track) const {
        const auto it = fPeaks.find(track);
        return it == fPeaks.end() ? std::pair<float, float>{0.0f, 0.0f}
                                 : it->second;
    }
    std::pair<float, float> MasterPeaks() const { return {fMasterL, fMasterR}; }
    std::pair<float, float> MasterRms() const { return {fMasterRmsL, fMasterRmsR}; }
    std::pair<float, float> HeldPeakFor(uint64 track) const {
        const auto it = fMeter.find(track);
        return it == fMeter.end() ? std::pair<float, float>{0.0f, 0.0f}
                                 : std::pair<float, float>{it->second.holdL.Frac(),
                                                           it->second.holdR.Frac()};
    }
    bool ClipLatched(int strip) const {
        if (strip == (int)fStrips.size())
            return fMasterMeter.clipL.Clipped() || fMasterMeter.clipR.Clipped();
        if (strip < 0 || strip >= (int)fStrips.size()) return false;
        const auto it = fMeter.find(fStrips[(size_t)strip].trackId);
        return it != fMeter.end()
            && (it->second.clipL.Clipped() || it->second.clipR.Clipped());
    }

    // The strip the keyboard drives: 0..Strips().size(), the last being the
    // master. Set by a click (with the selection it implies) and by Left/Right.
    int  CurrentStrip() const { return fCurStrip; }
    void SetCurrentStrip(int i);

    float ScrollX() const { return fScrollX; }
    void  SetScrollX(float x, bool moveBar = true);
    float MaxScroll() const;

private:
    float StripX(int i) const;       // left x of strip i (i == count -> master)
    // The master is pinned to the right edge OUTSIDE the scrolled content, so
    // it is always in front of the user however far the rack is panned.
    float MasterX() const;
    // Every strip, the master, and the margins -- what the rack needs to be
    // shown whole. Used to clamp the horizontal pan.
    float ContentWidth() const;
    // The height the strips and the master are laid out in: the view minus the
    // horizontal scroll bar reserved along the bottom.
    float StripAreaHeight() const;
    float BarThickness() const;

    void  DrawStrip(int i, const MixerStripInfo* info, float gain,
                    float peakL, float peakR, bool master);
    void  DrawStripMeters(int strip, float peakL, float peakR, bool master);
    BRect MeterPaintRect(int strip) const;
    uint64 fFullPaintCount = 0, fMeterPaintCount = 0;
    int   StripAt(BPoint where) const;   // -1 none, count == master
    void  ApplyStrip(int i);
    void  PostSendLevel(int i, int index, float level);   // one send (M3.4)
    void  Post(uint32 what, uint64 track);   // section-button message helper
    void  SendIntent(BMessage& message);     // stamps the snapshot's session
    // The strip-level edit funnel: post the changed gain, then repaint. Shared
    // by the fader drag, the wheel and the keyboard so all three land the same
    // one undoable edit.
    void  NudgeStripGain(int i, float deltaDb);
    // The control under the pointer, if any, and its wheel nudge. False = the
    // pointer is over bare panel, so the wheel pans the rack.
    bool  WheelAdjust(BPoint where, float dy);
    void  ClearClipLamps(int i);     // a click on a strip's lamp
    void  LayoutBar();
    void  UpdatePointer(BPoint where);
    std::string fPointerHelp;
    int fPointerCursor = -1;

    // Rows the insert block reserves. Every strip reserves the SAME number --
    // the largest any strip needs -- so the pan knobs, faders and meters stay on
    // one line across the rack, the way a console reads. A strip draws only its
    // own rows into that block; the master strip draws none.
    int   FxRows() const { return fFxRows; }
    void  RecomputeFxRows();
    // Rows strip `s` actually draws: one per insert plus a trailing empty slot,
    // or the cap with the last row standing in for the remainder.
    static int  FxRowsFor(const MixerStripInfo& s);
    // ... and how many aux-send rows it needs (M3.4), capped at kMaxSendRows.
    static int  SendRowsFor(const MixerStripInfo& s);
    int   SendRows() const { return fSendRows; }
    // The strip's trim as a knob value (kTrackTrimMax..unity..0 mapped to
    // -1..0..+1) and back. Unity at 12 o'clock, which is what a trim knob is.
    static float TrimToKnob(float trim);
    static float KnobToTrim(float knob);

    // The inline dB entry (M3.4): a real text field, placed over the strip's
    // value row on a double-click. Built once and hidden until then.
    void BeginLevelEntry(int strip);
    void CommitLevelEntry();
    void CancelLevelEntry();
    class DawTextField* fLevelField = nullptr;
    int   fLevelStrip = -1;

    float fScrollX = 0.0f;           // horizontal pan (pixels)
    MixerScrollBar* fHBar = nullptr;

    // Per-strip METER state: a peak hold and a clip latch per channel, keyed by
    // track id so a refresh that rebuilds the strip list (or reorders it) does
    // not hand one track's hold to another. The master's is its own -- it is not
    // a track. Clip lamps latch until clicked, exactly like the master meter's.
    struct MeterState {
        PeakHold  holdL, holdR;
        ClipLatch clipL, clipR;
    };
    std::map<uint64, MeterState> fMeter;
    MeterState fMasterMeter;

    std::vector<MixerStripInfo> fStrips;
    std::map<uint64, std::pair<float, float>> fPeaks;
    float      fMasterGain;
    float      fMasterL = 0.0f, fMasterR = 0.0f;
    float      fMasterRmsL = -1.0f, fMasterRmsR = -1.0f;
    BMessenger fApply;
    int64      fProjectGeneration = 0;  // 0 preserves unstamped legacy callers
    int        fFxRows = 1;
    int        fSendRows = 0;
    int        fCurStrip = 0;        // the keyboard's strip (count == master)

    enum class Drag { None, Fader, Pan, FxSlot, Trim, Send };
    Drag  fDrag = Drag::None;
    int   fDragStrip = -1;   // count == master
    // Fader: grab-relative, like the effects view's knobs -- a click that
    // captured the value absolutely made the fader jump to wherever the pointer
    // landed, which is not a gesture anyone means.
    float fFaderGrabY = 0.0f;
    float fFaderOrig  = 1.0f;
    float fPanGrabY = 0.0f;  // pan knob drags vertically
    float fPanOrig  = 0.0f;
    float fTrimGrabY = 0.0f; // trim knob: vertical drag, like the pan knob
    float fTrimOrig  = 1.0f;
    float fSendGrabY = 0.0f; // send knob: the same gesture
    float fSendOrig  = 1.0f;
    int   fSendIndex = -1;
    // Insert reorder: the row grabbed, the row it would land on, and the track
    // it started on. The id is what the move is posted against, so a strip list
    // that has been rebuilt underneath cannot redirect the edit at another track.
    int     fDragFxFrom  = -1;
    int     fDragFxTo    = -1;
    uint64  fDragFxTrack = 0;
    // MIDI learn (spec 63): pushed bindings + the armed target.
    bool                     fLearnArmed = false;
    MidiBinding              fLearnTarget;
    std::vector<MidiBinding> fMidiLearn;
};

class MixerWindow : public BWindow {
public:
    MixerWindow(BRect frame, std::vector<MixerStripInfo> strips,
                float masterGain, BMessenger apply, int64 projectGeneration = 0);
    void MessageReceived(BMessage* msg) override;
    void DispatchMessage(BMessage* msg, BHandler* h) override;  // spacebar -> transport
    // Fit the frame to the screen: a rack wider than the display used to put
    // the master fader and meter off-window with nothing saying so.
    void FitToScreen();
private:
    MixerStripsView* fView;
    BMessenger       fApply;
};

} // namespace daw
