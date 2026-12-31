// Shared layout constants and the messages the UI's pieces send each other.
// Kept in one header so the ruler, lanes and headers agree on geometry; the
// colours, type and meter thresholds live in Theme.h (which this includes, so
// every existing include of this file keeps working).
#pragma once

#include "Theme.h"

#include <AppDefs.h>
#include <InterfaceDefs.h>
#include <Message.h>
#include <Messenger.h>
#include <TypeConstants.h>

namespace daw {

// Vertical layout. The values are DESIGN pixels, authored at
// kDesignFontSize (Theme.h); every accessor goes through Themed(), so the
// user's font size scales the whole arrangement view. Accessors, not
// constants: an unscaled copy is the bug this exists to prevent.
constexpr float kDesignRulerHeight = 28.0f;  // top time-ruler strip
constexpr float kDesignTrackHeight = 74.0f;  // one track lane
constexpr float kDesignTrackGap    = 1.0f;   // divider between lanes
constexpr float kDesignHeaderWidth = 196.0f; // name and controls remain legible
constexpr float kDesignHdrMeterW   = 16.0f;  // per-track meter strip (right edge)
constexpr float kDesignInspectorW  = 200.0f; // left inspector column
// The transport strip (M3.1): two rows — the transport buttons and the LCD on
// top, the status line under them (MainWindow::LayoutTransportBar pins the
// bar's children to this height).
constexpr float kDesignTransportH  = 62.0f;
// The arrange tool strip (M2.3), above the ruler: six tool buttons at the
// piano roll's button pitch, then the snap field and the zoom pair.
constexpr float kDesignToolbarHeight = 28.0f;
// The strip's own width: what the timeline must be able to show without
// clipping a button (MainWindow's minimum for the pane).
constexpr float kDesignArrToolStripW = 288.0f;
// The marker lane (M2.7): a flag strip between the ruler and the lanes,
// toggled from the View menu / Shift-M. Its height is part of ContentTop()
// whenever it is on, so the lanes and the ruler move down with it (and the
// ruler keeps its own band: TimelineContentTop() is still where the ruler
// ends).
constexpr float kDesignMarkerLaneH = 20.0f;
// A collapsed lane (M2.6): the header folds to a title strip.
constexpr float kDesignCollapsedH = 22.0f;

inline float RulerHeight()    { return Themed(kDesignRulerHeight); }
inline float ToolbarHeight()  { return Themed(kDesignToolbarHeight); }
inline float TrackHeight()    { return Themed(kDesignTrackHeight); }
inline float TrackGap()       { return Themed(kDesignTrackGap); }
inline float HeaderWidth()    { return Themed(kDesignHeaderWidth); }
inline float HdrMeterW()      { return Themed(kDesignHdrMeterW); }
inline float InspectorWidth() { return Themed(kDesignInspectorW); }
inline float ArrToolStripWidth() { return Themed(kDesignArrToolStripW); }

// Top of the arrange view's lane area: the tool strip, then the ruler. The
// timeline's own ContentTop() and every test that computes a lane's y use this
// one, so a click target and the drawn lane cannot disagree.
inline float TimelineContentTop() { return ToolbarHeight() + RulerHeight(); }

inline float MarkerLaneHeight()      { return Themed(kDesignMarkerLaneH); }
inline float CollapsedTrackHeight()  { return Themed(kDesignCollapsedH); }

// Horizontal zoom default: frames represented by one pixel. 48000/px ~= 1s/px.
constexpr double kDefaultFramesPerPixel = 512.0;

// The modifier state for the event being handled. Mouse and key messages carry
// "modifiers" (the input server adds it); a mouse WHEEL message does not, so the
// live keyboard state is the fallback -- and a synthetic event from the
// functional test can set the field to drive either path.
inline uint32 EventModifiers(const BMessage* msg) {
    int32 mods = 0;
    if (msg && msg->FindInt32("modifiers", &mods) == B_OK)
        return (uint32)mods;
    return modifiers();
}

// TimelineView -> MainWindow: user clicked the ruler to move the playhead.
constexpr uint32 kMsgSeek = 'seek';

// TimelineView -> MainWindow: the transport's loop range or its on/off state
// changed (M4.2). The running graph walks the range it was BUILT with, so this
// is a re-position like a seek and not a structural edit: the window starts
// playback again from the current position, and the new graph walks the new
// range. (An edit that leaves the range alone — a clip moved, an insert added —
// keeps its in-place join: that one IS exact, because both graphs walk the same
// loop.) int64 fields, none: the model already holds the range.
constexpr uint32 kMsgTransportRange = 'xprg';

// TimelineView -> MainWindow: arming or a track's input changed; re-evaluate
// idle MIDI monitoring (start/stop the monitor engine).
constexpr uint32 kMsgMonitorRefresh = 'mon?';

// TimelineView -> MainWindow: spacebar pressed; toggle play/stop.
constexpr uint32 kMsgTransportToggle = 'xptg';

// TimelineView -> MainWindow: the keyboard map's transport keys (M3.2). The
// timeline owns the view-local keys; these three change state the window
// holds (the record controller, the click's menu mark + engine, the meter's
// clip flags), so they are posted, exactly as the transport bar's own
// controls post the same actions.
constexpr uint32 kMsgTransportRecord = 'xprc';   // R
constexpr uint32 kMsgClickToggle     = 'xpcl';   // C (metronome)
// MeterView -> MainWindow: the master meter was clicked, so the engine's (and
// the recorder's) latched clip flags can go back to clear.
constexpr uint32 kMsgMeterClipReset  = 'xpcr';
// TransportBar -> MainWindow: the bar's width changed (a pane re-layout can do
// that without the window resizing), so re-place its pinned children.
constexpr uint32 kMsgTransportLayout = 'xtly';

// --- M3.1: the transport bar's own controls ---------------------------------
// The bar's buttons, the time display's format cycle and its typed entry. The
// MainWindow handles all of them; the functional tests post exactly these.
// (Play/Stop/Rec use MainWindow's own MSG_PLAY/MSG_STOP/MSG_REC, and the
// metronome shares kMsgClickToggle above — the button and the C key are one
// action.)
constexpr uint32 kMsgTransportRtz     = 'xprz';   // return to zero
constexpr uint32 kMsgTransportRewind  = 'xprw';   // back one bar
constexpr uint32 kMsgTransportForward = 'xpfw';   // forward one bar
constexpr uint32 kMsgTransportLoop    = 'xplp';   // loop on/off (the timeline's own)
constexpr uint32 kMsgTransportPunch   = 'xppc';   // punch on/off
// The time display: a click cycles BBT -> min:sec -> samples -> timecode, and
// a typed entry arrives as a string to parse in the mode it was typed in.
constexpr uint32 kMsgTimeCycle        = 'xptm';   // no fields
constexpr uint32 kMsgTimeEntry        = 'xpte';   // string "text", int32 "mode"
// MainWindow -> TransportBar: the strings it draws (status left, readouts in
// the LCD's info line). Public because the tests post the same ones to prove a
// finished job (or a bad time entry) reaches the screen.
constexpr uint32 kMsgTransportStatus  = 'xpts';   // string "s"
constexpr uint32 kMsgTransportInfo    = 'xpti';   // string "s"

// Forward a spacebar key-down to the main window as a transport toggle, so any
// child window (FX, Mixer, piano roll, ...) can start/stop playback. Call from a
// window's DispatchMessage; returns true if it consumed the event.
inline bool ForwardSpaceToTransport(BMessage* msg, const BMessenger& main) {
    if (!msg || msg->what != B_KEY_DOWN) return false;
    int32 repeat = 0;   // ignore auto-repeat so holding space doesn't spam toggle
    if (msg->FindInt32("be:key_repeat", &repeat) == B_OK && repeat > 1) return false;
    const char* bytes = nullptr;
    ssize_t len = 0;
    if (msg->FindData("bytes", B_STRING_TYPE, (const void**)&bytes, &len) == B_OK
        && len >= 1 && bytes[0] == ' ') {   // space
        main.SendMessage(kMsgTransportToggle);
        return true;
    }
    return false;
}

// Child window -> MainWindow: Cmd-Z / Cmd-Shift-Z (the same fourccs as
// MainWindow's own Edit menu messages, MSG_UNDO/MSG_REDO). ForwardUndoRedo
// below sends them, so a focused child window's Cmd-Z reaches the one undo
// stack instead of dying in that window.
constexpr uint32 kMsgEditUndo = 'undo';
constexpr uint32 kMsgEditRedo = 'redo';

// Forward Cmd-Z / Cmd-Shift-Z to the main window (M2.4: "child windows
// forward Cmd-Z"). Call from a window's DispatchMessage beside
// ForwardSpaceToTransport; returns true if it consumed the event.
inline bool ForwardUndoRedo(BMessage* msg, const BMessenger& main) {
    if (!msg || msg->what != B_KEY_DOWN) return false;
    int32 mods = 0;
    if (msg->FindInt32("modifiers", &mods) != B_OK) return false;
    if ((mods & B_COMMAND_KEY) == 0) return false;
    const char* bytes = nullptr;
    ssize_t len = 0;
    if (msg->FindData("bytes", B_STRING_TYPE, (const void**)&bytes, &len) != B_OK
        || len < 1)
        return false;
    if (bytes[0] != 'z' && bytes[0] != 'Z') return false;
    main.SendMessage((mods & B_SHIFT_KEY) ? kMsgEditRedo : kMsgEditUndo);
    return true;
}

// TimelineView -> MainWindow: a track was selected (int64 "track"); the main
// window points the inspector at it.
constexpr uint32 kMsgTrackSelected = 'tsel';

// Either view -> MainWindow: a track edit happened; refresh both the timeline
// and the inspector so they stay consistent.
constexpr uint32 kMsgUiRefresh = 'uref';

// A channel strip -> MainWindow: an insert chain changed (added, reordered,
// bypassed) and the command has ALREADY run. This is what pushes the edit into
// the RUNNING engine.
//
// Not folded into kMsgUiRefresh, which is only a repaint: the timeline posts it
// for clip moves, gain writes and selection changes, and syncing the effect
// graph on each of those would rebuild the engine at the playhead for edits
// that have nothing to do with effects. The editor window does not need it
// either -- kMsgApplyFx carries a chain and syncs on the way past.
constexpr uint32 kMsgFxChanged = 'fxch';

// Inspector -> MainWindow: toggle the global input monitor (same as the View
// menu item; shares the fourcc so the existing handler catches it).
constexpr uint32 kMsgInputMon = 'moni';

// Inspector -> MainWindow: cycle the selected track's automation lane mode
// (Off -> Gain -> Pan -> fx lanes). The timeline owns the mode + curve editing.
constexpr uint32 kMsgCycleAuto = 'caut';

// --- automation write / touch / latch (package 62) --------------------------
// The target kinds mirror AutoWriteTarget::Kind in the kit-free model.
constexpr int kAutoTargetGain = 0;
constexpr int kAutoTargetPan  = 1;
constexpr int kAutoTargetFx   = 2;

// Any view -> MainWindow: a control that can be automation-written was
// grabbed, dragged or released. Fields: int64 "track", int32 "target" (0 gain,
// 1 pan, 2 fx), int32 "fx" (effect index), int32 "slot" (parameter slot),
// bool "down", float "value" (the control's current value, in the lane's own
// units). The main window samples this at the UI pulse — never per sample.
constexpr uint32 kMsgAutoTouch = 'awtt';

// Inspector -> MainWindow: set a track's automation write mode. Fields:
// int64 "track", int32 "mode" (AutoMode 0..3). The window executes
// SetAutoModeCommand so the mode is undoable and marks the project dirty.
constexpr uint32 kMsgSetAutoMode = 'awmd';

// The kMsgAutoTouch payload, built once so every view's touch messages have
// the same shape.
inline BMessage MakeAutoTouchMessage(int64_t track, int target, int fxIndex,
                                     int slot, bool down, float value) {
    BMessage m(kMsgAutoTouch);
    m.AddInt64("track", track);
    m.AddInt32("target", target);
    m.AddInt32("fx", fxIndex);
    m.AddInt32("slot", slot);
    m.AddBool("down", down);
    m.AddFloat("value", value);
    return m;
}

inline void PostAutoTouch(BWindow* win, int64_t track, int target, int fxIndex,
                          int slot, bool down, float value) {
    if (win == nullptr) return;
    BMessage m = MakeAutoTouchMessage(track, target, fxIndex, slot, down, value);
    win->PostMessage(&m);
}

inline void SendAutoTouch(const BMessenger& to, int64_t track, int target,
                          int fxIndex, int slot, bool down, float value) {
    if (!to.IsValid()) return;
    BMessage m = MakeAutoTouchMessage(track, target, fxIndex, slot, down, value);
    to.SendMessage(&m);
}

// TimelineView -> MainWindow: open the MIDI editor on a region (M1.4). The
// editor lives in the docked bottom pane; the main window decides whether it
// is docked or popped out into its own window.
// int64 "track", int64 "clip".
constexpr uint32 kMsgOpenEditor = 'oped';

// Any view -> MainWindow: show the (single) effects window on a track's chain
// (T2). Fields: int64 "track" (the master chain for the master sentinel),
// int32 "focus" (insert index, or -1 for the whole chain). It lives here, with
// the other cross-view messages, because the inspector and the channel strip
// send it and neither includes MainWindow.h.
constexpr uint32 kMsgShowFx = 'shfx';

// TimelineView -> MainWindow: a clip/region edit (move/resize/fade/gain/split)
// committed; rebuild the running engine at the playhead so it takes effect live
// (clip fades, positions, etc. are otherwise only read at Load).
constexpr uint32 kMsgReloadEngine = 'reld';

// --- MIDI learn (spec 63) -------------------------------------------------
// Any control -> MainWindow: arm learn for this target / forget its binding.
// The target descriptor travels as int32 "kind" (MidiTarget), int64 "track",
// int32 "fx", int32 "slot" (and optional float "min"/"max"); see
// MidiLearnUi.h for the one encoder/decoder.
constexpr uint32 kMsgMidiLearnArm    = 'mlar';
constexpr uint32 kMsgMidiLearnForget = 'mlfg';
// MainWindow -> the views that draw a badge: the armed target and the whole
// binding list, encoded by MidiLearnUi.h. Sent on opening a window, on every
// arm/forget, and after a CC changed a value.
constexpr uint32 kMsgMidiLearnState  = 'mlst';

} // namespace daw
