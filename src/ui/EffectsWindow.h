// EffectsWindow — custom-drawn editor for one track's effect chain.
//
// Separate looper thread (like the mixer): holds a local snapshot of the chain,
// edits it on mouse input, and posts the whole updated chain to the main window
// (kMsgApplyFx). Fully custom-drawn (dark knobs, EQ response graph, compressor
// transfer curve) so it matches the timeline/mixer theme instead of light OS
// sliders.
#pragma once


#include "Theme.h"   // ThemeAware (T1)
#include "../model/Effect.h"
#include "../model/MidiLearn.h"
#include "../model/types.h"

#include <Messenger.h>
#include <ScrollView.h>
#include <View.h>
#include <Window.h>

#include <string>
#include <utility>
#include <vector>

class BMessageRunner;

namespace daw {

// What to call an insert in the UI: the plugin's own name for plugin-backed
// effects, the effect type otherwise. Shared so the channel strip's slot list
// and the editor's panel headers cannot drift apart -- and because getting it
// right for LV2 needs a host lookup (pluginName holds the URI, which is
// unreadable as a label), which is not worth writing twice.
std::string EffectDisplayName(const EffectDesc& d);

// A fresh insert descriptor for `type` (`pluginId` is the add-on name or LV2 URI
// for plugin-backed types, ignored otherwise). Shared with the channel strip so
// there is ONE place that knows a plugin must be seeded with its host's port
// defaults rather than zeros -- zeros switch off the `Enabled` port that LV2
// plugins routinely expose, and the plugin renders silence.
EffectDesc MakeInsertDesc(EffectType type, const std::string& pluginId);

// Fields: int64 "track"; per effect int32 "et" (type), int32 "ec" (param count),
// string "en" (plugin id/URI), int32 "eb" (bypassed), float "em" (wet/dry mix),
// string "es" (the plugin's own saved state), int64 "esrc" (external sidechain
// source track, 0 = none), float[] "ep" (all params concatenated).
// ("esrc", not "es": the state field already used that name when the two
// features were merged; both must travel on every chain commit or the next
// knob move silently drops one of them.)
constexpr uint32 kMsgApplyFx = 'fxap';

// Live single-param preview during a knob/handle drag (int64 "track",
// int32 "fx","slot", float "val"): applied straight to the running engine so
// the effect responds while you drag; the undoable commit is kMsgApplyFx on
// mouse-up.
constexpr uint32 kMsgFxLive = 'fxlv';
// Live WET/DRY preview during a mix-slider drag: int64 "track", int32 "fx",
// float "mix". The mix is a per-insert atomic the engine's RT thread reads
// (not a numbered param slot), so it needs its own message -- and without one
// the slider was the only control in this panel that stayed silent until the
// mouse came up (package 52). The commit is still the ordinary kMsgApplyFx.
constexpr uint32 kMsgFxLiveMix = 'fxlm';
// A native plugin editor's COMMITTED parameter writes: what kMsgFxLive previewed
// while the control moved, made permanent in the model once the gesture goes
// quiet (one undo step per gesture). Sent by Lv2UiWindow on a debounce; fields
// are int64 "track", int32 "fx", then one int32 "slot" and one float "val" per
// changed parameter, in matching order, plus string "uri" naming the plugin
// they belong to -- the address alone is not identity enough, since the commit
// is applied asynchronously and the editor's insert may be gone (or replaced by
// a different plugin at the same index) by the time it arrives.
constexpr uint32 kMsgFxParamCommit = 'fxpc';
// Point the (single-instance) window at a different chain: the whole chain,
// the track it belongs to, which insert to focus (-1 = the whole chain) and the
// title to show. Fields are those of kMsgFxChain plus int64 "track", int32
// "focus" and string "title".
constexpr uint32 kMsgFxRetarget = 'fxrt';

// Right-click a knob to toggle automation of that param. Fields: int64 "track",
// int32 "fx" (effect index), int32 "slot", float "val" (current value).
constexpr uint32 kMsgToggleFxAuto = 'fxat';
// EffectsWindow -> MainWindow: this editor opened/closed for a track. Fields:
// int64 "track", messenger "msgr" (open only). MainWindow sets the engine meter
// focus and pushes kMsgFxMeter here while playing.
constexpr uint32 kMsgFxWinOpen   = 'fxwo';
constexpr uint32 kMsgFxWinClosed = 'fxwc';
// MainWindow -> EffectsWindow: the track's chain as the MODEL now has it. A
// panel holds a copy taken when it opened, and it commits by sending that whole
// copy back (see EffectsView::Apply), so without this its next knob move
// rewrites every OTHER insert from a stale snapshot -- reverting, for instance,
// what a native plugin editor committed in the meantime. Fields are the same
// ones kMsgApplyFx carries, encoded by EncodeFxChain.
constexpr uint32 kMsgFxChain = 'fxch';
// MainWindow -> EffectsWindow: live effect meters. Fields: float[] "gr" (per-fx
// gain reduction dB), float[] "spec" (EQ spectrum dB), int32 "specfx" (which fx
// the spectrum belongs to), int32 "specn" (bin count).
constexpr uint32 kMsgFxMeter     = 'fxmt';
// An editor view -> MainWindow: "open the plugin's own editor for the insert at
// this address". Fields: int64 "track", int32 "fx". It is a request rather than
// a direct call because the view's copy of the chain can be stale, and a live
// editor addresses its insert by INDEX -- only MainWindow sees the model, so
// only it can say what is at that index now.
constexpr uint32 kMsgOpenFxEditor = 'fxoe';
// MainWindow -> Lv2UiWindow: "hand me the values you have written but not yet
// committed" (sent before a save). Answered with the REPLY message itself, one
// int32 "slot" and one float "val" per pending change.
constexpr uint32 kMsgLv2UiFlush   = 'fxfl';
// MainWindow -> EffectsWindow: "drop the edit you are holding". Sent when the
// project is about to be REPLACED: the panel flushes a pending wheel edit when
// it quits, and a commit arriving after the load would carry a track id that
// now belongs to a different track -- the stale-address write this package
// exists to stop. Dropping is honest: the edit belongs to the project the user
// chose to leave.
constexpr uint32 kMsgFxDropPending = 'fxdp';
// MainWindow -> EffectsWindow: "hand me the chain you have edited but not yet
// committed" (sent before a save/export/autosave, next to the editor flush
// above). This panel folds wheel notches into one undo step behind a 400 ms
// timer, and its commit is an ASYNC post to MainWindow -- which the caller
// cannot wait for, because it renders as soon as the flush returns. So the
// reply carries the payload kMsgApplyFx would have (int64 "track" + the same
// EncodeFxChain layout, plus bool "pending" = false when there is nothing
// uncommitted), and MainWindow applies it synchronously itself.
constexpr uint32 kMsgFxPanelFlush = 'fxpf';
// Lv2UiWindow -> MainWindow: "this native editor is open on this insert, publish
// its control values to me". Fields: int64 "track", int32 "fx", messenger
// "msgr". The SAME message with no messenger means the editor closed and the
// engine must stop watching -- MainWindow also clears the watch by itself if the
// messenger dies, so a crash in an editor cannot leave the engine publishing to
// nothing.
constexpr uint32 kMsgFxWatch     = 'fxpw';
// MainWindow -> Lv2UiWindow: the watched insert's values, one float "v" per
// parameter in slot order. Absolute, not a delta, so a dropped frame costs
// nothing. Sent only while a watch is registered, on the same 60 Hz pulse that
// feeds the meters -- and only when the engine's change counter says something
// actually moved.
constexpr uint32 kMsgFxParams    = 'fxpv';
// MainWindow -> native editor: bounded pre-insert audio for its private DSP
// mirror. An epoch-only message resets the feed after a move/engine change;
// otherwise "audio" contains at most 16 FxAudioBlocks. Only one batch may be
// in flight per editor; the looper acknowledges it before another is sent.
// Never sent by the audio callback.
constexpr uint32 kMsgFxAudio     = 'fxau';
constexpr uint32 kMsgFxAudioAck  = 'fxak';

// EffectsView -> MainWindow: "ask for a preset name for this insert". Fields:
// int64 "track", int64 "aux" (the insert index). The view asks rather than
// opening the prompt itself for the same reason it asks for a native editor:
// windows belong to the main window's thread here, and only MainWindow can
// resolve the index against the model when the answer comes back.
constexpr uint32 kMsgFxPresetPrompt = 'fxpp';
// The prompt's answer, posted to MainWindow (the prompt knows nothing about
// inserts): int64 "track", int64 "aux" (the insert index), string "name".
// MainWindow applies it because only it can reach the live instance whose patch
// is being saved.
constexpr uint32 kMsgSaveFxPreset = 'fxps';

// Serialize / parse a chain of insert descriptors into a message: the same
// layout kMsgApplyFx and kMsgFxChain carry, in ONE place so the two ends of
// that conversation cannot drift apart.
void EncodeFxChain(BMessage& m, const std::vector<EffectDesc>& chain);
std::vector<EffectDesc> DecodeFxChain(const BMessage& m);

class EffectsView : public BView, public ThemeAware {
public:
    void ApplyTheme() override;   // T1: the cached panel colour
public:
    // `focusSlot` >= 0 shows ONLY that insert (the channel strip opens the
    // editor on the slot that was clicked). The view still holds the WHOLE
    // chain: Apply() posts every descriptor, so filtering the data instead of
    // the drawing would delete the other inserts on the first edit.
    //
    // `keySources` are the tracks an insert may take an external sidechain key
    // FROM (id + display name), snapshotted when the window opened — the same
    // contract SendsWindow has for its bus list. Empty offers only "None".
    EffectsView(BRect frame, std::vector<EffectDesc> chain, TrackId track,
                BMessenger apply, int focusSlot = -1,
                std::vector<std::pair<TrackId, std::string>> keySources = {},
                bool allowMidiLearn = true);
    ~EffectsView() override;

    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MouseUp(BPoint where) override;
    void MessageReceived(BMessage* msg) override;   // wheel-adjust + its commit

    float ContentHeight() const;    // total stacked height (for the scroll bar)
    void  UpdateScrollRange();      // re-fit the enclosing scroll bar to content

    // Live meters from the engine (per-fx gain reduction + one EQ spectrum).
    void SetMeters(const float* gr, int grN,
                   const float* spec, int specN, int specFx);

    // Replace the copy of the chain taken when this view opened with the model's
    // current one. Ignored while a drag is in flight: the indices the drag holds
    // would move under it, and its own mouse-up commit is the edit in progress.
    void SetChain(std::vector<EffectDesc> chain);
    // Point the view at another chain (T2, the single-instance window). Unlike
    // SetChain this is a deliberate retarget, so an in-flight drag and a pending
    // wheel commit are SETTLED first: they belong to the chain that is going
    // away, and the engine has already heard them (kMsgFxLive), so dropping
    // them would leave the model -- and the file -- behind the audio.
    // `keySources` re-snapshots the tracks the sidechain picker offers for the
    // NEW track: a retarget changes which source would be a self-key, so the
    // list the window opened with is stale here (see the constructor).
    void Retarget(std::vector<EffectDesc> chain, TrackId track, int focusSlot,
                  std::vector<std::pair<TrackId, std::string>> keySources = {},
                  bool allowMidiLearn = true);

    // MIDI learn (spec 63): the bindings MainWindow pushed for the drawing,
    // and the target that is currently armed.
    void SetMidiLearnState(bool armed, const MidiBinding& armedTarget,
                           const std::vector<MidiBinding>& bindings);

    // Commit a wheel edit whose debounce timer has not fired yet. The window
    // calls this on close: the engine already heard the change (kMsgFxLive), so
    // dropping the commit would leave the model behind the audio.
    void FlushPendingEdit();

    // The same edit, for a caller that will apply it itself (MainWindow's
    // kMsgFxPanelFlush handler): the chain is handed over and the timer is
    // dropped, so the panel's own commit cannot post the same edit a second
    // time as its own undo step.
    bool HasPendingEdit() const { return fCommit != nullptr; }
    const std::vector<EffectDesc>& Chain() const { return fChain; }
    void DropPendingEdit();

private:
    void  Apply();
    float PanelHeight(const EffectDesc& d) const;
    float PanelTop(size_t i) const;

    // A draggable knob/handle hit region discovered during a Draw pass.
    // kind identifies what was hit. Every value here is dispatched by number in
    // MouseDown/WheelAdjust, so a duplicate silently routes one control to
    // another's handler and still compiles -- keep this list complete.
    //   0 knob        1 move up      2 move down   3 remove     4 add
    //   5 eq handle   6 FFT toggle   7 reverb type 8 delay sync
    //   9 plugin parameter slider (vertical generic list)
    //  10 open the plugin's own (native) editor
    //  11 per-insert bypass toggle  12 per-insert wet/dry slider
    //  13 preset dropdown (LV2 inserts)  14 external sidechain source picker
    struct Hit { int effect; int kind; int slot; BRect rect;
                 float min; float max; };
    // Name of the insert's current key source, for the picker row.
    const char* KeySourceName(TrackId id) const;
    void  PickKeySource(int effect, BPoint where);
    void  OpenMidiLearnMenu(MidiBinding target, BPoint screenAt);
    void  DrawKnob(BRect r, const char* label, float value, float mn, float mx,
                   const char* badge = nullptr, bool armed = false);
    void  DrawEqGraph(BRect r, const EffectDesc& d, int effIdx);
    void  DrawCompCurve(BRect r, const EffectDesc& d, int effIdx);
    int   HitTest(BPoint where, Hit* out) const;
    void  OpenBrowser();      // "Add Effect..." -> searchable plugin browser

    // Mouse-wheel parameter edit. Returns false when the pointer is not over a
    // control, so the wheel keeps scrolling the panel list.
    bool  WheelAdjust(BPoint where, float dy);
    void  ScheduleCommit();   // debounce wheel notches into one undo step
    // The absolute x a drag across a track means, with the Shift fine rate:
    // `atGrab` is where the pointer started, so the value moves by the
    // pointer's own DELTA (times the rate) instead of jumping to wherever the
    // gesture is. At the coarse rate (fine == 1) this is exactly the old
    // absolute mapping, which is what the sliders have always done.
    static float DragFraction(float x, float left, float width,
                              float atGrab, float fine) {
        if (!(width > 0.0f)) return 0.0f;
        const float t0 = (atGrab - left) / width;
        const float t1 = (x - left) / width;
        float t = t0 + (t1 - t0) * fine;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return t;
    }

    std::vector<EffectDesc> fChain;
    TrackId    fTrack;
    BMessenger fApply;
    // Tracks a sidechain picker may offer (see the constructor).
    std::vector<std::pair<TrackId, std::string>> fKeySources;
    // MIDI learn (spec 63): whether a target here can be learned (false for
    // the master chain, whose parameters are outside the four targets), the
    // pushed bindings and the armed target.
    bool                     fMidiLearnAllowed = true;
    bool                     fLearnArmed = false;
    MidiBinding              fLearnTarget;
    std::vector<MidiBinding> fMidiLearn;
    // Show only this chain index, or -1 for the whole chain. The chain itself is
    // always complete -- see the constructor comment.
    int        fFocus = -1;

    // Rebuilt each Draw so hit-testing matches exactly what was drawn.
    mutable std::vector<Hit> fHits;

    // The EQ band whose handle the pointer is over, or -1: the graph prints the
    // band's freq/gain/Q while it is hovered or dragged (package 52), which is
    // the only way to read the numbers a 2D drag is setting. The effect index
    // travels with it: the band NUMBER alone is meaningless in a chain.
    int fHoverBand = -1;
    int fHoverEffect = -1;

    // Drag state.
    int   fDragEffect = -1;
    int   fDragSlot   = -1;
    int   fDragKind   = -1;   // 0 knob, 5 eq-handle, 9 param slider, 12 wet/dry
    float fDragMin = 0, fDragMax = 1;
    BPoint fDragStart;
    float fDragStartVal = 0;
    // The last value a knob/parameter-slider drag pushed (package 62): the
    // touch-up message reports it so a Latch can hold exactly that value.
    float fDragLastVal = 0;
    // The EQ handle drags TWO slots (freq by x, gain by y); fDragStartVal holds
    // the first (freq, for the band index) and this the second, so neither axis
    // has to re-read a value the other has already written this gesture.
    float fDragStartValY = 0;
    // The hit rect the drag started on. A knob drag is relative (delta from
    // where it began) so it needs no rect, but a parameter slider is absolute --
    // the value is wherever the pointer sits ALONG THE TRACK -- so the track has
    // to be remembered rather than recomputed from a layout that has since
    // scrolled.
    BRect fDragRect;
    // The dragged parameter's accepted domain, so the drag snaps to it instead
    // of writing a value the plugin does not define.
    bool  fDragInteger = false;
    bool  fDragToggled = false;
    std::vector<float> fDragScalePoints;   // empty unless an enumeration

    // Pending debounced commit of a wheel gesture (null when idle).
    BMessageRunner* fCommit = nullptr;

    // Live meters (set from the engine via SetMeters).
    static constexpr int kSpecMax = 256;
    float fGr[16] = {};       // per-fx gain reduction (dB, <= 0)
    int   fGrN = 0;
    float fSpec[kSpecMax] = {};
    int   fSpecN = 0;
    int   fSpecFx = -1;       // which effect the spectrum belongs to
    bool  fFftOn = true;      // EQ analyzer overlay toggle
};

class EffectsWindow : public BWindow {
public:
    // The title for a chain (the insert it opened on, plus the track it belongs
    // to) and the fit-to-content height: both are needed again on a retarget.
    static std::string WindowTitleFor(const std::vector<EffectDesc>& chain,
                                      int focusSlot, const char* trackName);
    void FitToContent();
    // focusSlot >= 0 opens on one insert alone; -1 shows the whole chain.
    // `trackName` goes into the title ("<insert> — <track>"), which is how two
    // chains are told apart when there is only ever one window (T2).
    // `keySources`: see EffectsView's constructor.
    EffectsWindow(BRect frame, std::vector<EffectDesc> chain, TrackId track,
                  BMessenger apply, int focusSlot = -1,
                  const char* trackName = nullptr,
                  std::vector<std::pair<TrackId, std::string>> keySources = {},
                  bool allowMidiLearn = true);
    void MessageReceived(BMessage* msg) override;
    void DispatchMessage(BMessage* msg, BHandler* h) override;  // spacebar -> transport
    bool QuitRequested() override;
private:
    EffectsView* fView;
    TrackId      fTrack;
    BMessenger   fApply;   // to MainWindow (open/close notices)
};

} // namespace daw
