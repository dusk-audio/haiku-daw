// MidiLearnUi — the wire shape and the small context menu the MIDI-learn UI
// pieces share. The kit-free rules (which targets exist, what a CC maps to)
// live in model/MidiLearn.h; this is only how a view and MainWindow talk about
// them.
#pragma once

#include "../model/MidiLearn.h"
#include "UiMetrics.h"
#include "Theme.h"

#include <Message.h>
#include <MenuItem.h>
#include <Messenger.h>
#include <PopUpMenu.h>

#include <cstdio>
#include <string>
#include <vector>

namespace daw {

// One control's descriptor on the wire: kind, track, insert/slot, and the
// optional stored range.
inline void EncodeMidiTarget(BMessage& m, const MidiBinding& b) {
    m.AddInt32("kind", (int32)b.target);
    m.AddInt64("track", (int64)b.track);
    m.AddInt32("fx", b.fxIndex);
    m.AddInt32("slot", b.slot);
    m.AddFloat("min", b.minValue);
    m.AddFloat("max", b.maxValue);
}

inline bool DecodeMidiTarget(const BMessage& m, MidiBinding* out) {
    if (!out) return false;
    MidiBinding b;
    int32 kind = -1;
    int64 track = 0;
    int32 fx = 0, slot = 0;
    float mn = 0.0f, mx = 0.0f;
    if (m.FindInt32("kind", &kind) != B_OK) return false;
    if (kind < 0 || kind > (int32)MidiTarget::FxParam) return false;
    m.FindInt64("track", &track);
    m.FindInt32("fx", &fx);
    m.FindInt32("slot", &slot);
    m.FindFloat("min", &mn);
    m.FindFloat("max", &mx);
    b.target = (MidiTarget)kind;
    b.track = (TrackId)track;
    b.fxIndex = fx;
    b.slot = slot;
    b.minValue = mn;
    b.maxValue = mx;
    if (!MidiBindingValid(b)) return false;
    *out = b;
    return true;
}

// The full binding list plus the armed target, for the views that draw
// badges. Arrays are indexed by binding (bk/bt/...), so BMessage's flat runs
// line up.
inline void EncodeMidiLearnState(BMessage& m, bool armed,
                                 const MidiBinding& armedTarget,
                                 const std::vector<MidiBinding>& bindings) {
    m.AddInt32("akind", armed ? (int32)armedTarget.target : (int32)-1);
    m.AddInt64("atrack", (int64)armedTarget.track);
    m.AddInt32("afx", armedTarget.fxIndex);
    m.AddInt32("aslot", armedTarget.slot);
    for (const MidiBinding& b : bindings) {
        m.AddInt32("bk", (int32)b.target);
        m.AddInt64("bt", (int64)b.track);
        m.AddInt32("bfx", b.fxIndex);
        m.AddInt32("bsl", b.slot);
        m.AddInt32("bch", b.channel);
        m.AddInt32("bcc", b.cc);
        m.AddFloat("bmin", b.minValue);
        m.AddFloat("bmax", b.maxValue);
    }
}

inline void DecodeMidiLearnState(const BMessage& m, bool* armed,
                                 MidiBinding* armedTarget,
                                 std::vector<MidiBinding>* bindings) {
    if (armed) *armed = false;
    if (bindings) bindings->clear();
    int32 ak = -1;
    if (armed && m.FindInt32("akind", &ak) == B_OK
        && ak >= 0 && ak <= (int32)MidiTarget::FxParam) {
        *armed = true;
        if (armedTarget) {
            MidiBinding t;
            int64 tr = 0;
            int32 fx = 0, sl = 0;
            m.FindInt64("atrack", &tr);
            m.FindInt32("afx", &fx);
            m.FindInt32("aslot", &sl);
            t.target = (MidiTarget)ak;
            t.track = (TrackId)tr;
            t.fxIndex = fx;
            t.slot = sl;
            *armedTarget = t;
        }
    }
    if (!bindings) return;
    for (int32 i = 0;; i++) {
        int32 kind = -1;
        if (m.FindInt32("bk", i, &kind) != B_OK) break;
        if (kind < 0 || kind > (int32)MidiTarget::FxParam) continue;
        MidiBinding b;
        int64 tr = 0;
        int32 fx = 0, sl = 0, ch = kMidiLearnAnyChannel, cc = 0;
        float mn = 0.0f, mx = 0.0f;
        m.FindInt64("bt", i, &tr);
        m.FindInt32("bfx", i, &fx);
        m.FindInt32("bsl", i, &sl);
        m.FindInt32("bch", i, &ch);
        m.FindInt32("bcc", i, &cc);
        m.FindFloat("bmin", i, &mn);
        m.FindFloat("bmax", i, &mx);
        b.target = (MidiTarget)kind;
        b.track = (TrackId)tr;
        b.fxIndex = fx;
        b.slot = sl;
        b.channel = ch;
        b.cc = cc;
        b.minValue = mn;
        b.maxValue = mx;
        if (MidiBindingValid(b)) bindings->push_back(b);
    }
}

inline void SendMidiLearnArm(const BMessenger& to, const MidiBinding& target) {
    BMessage m(kMsgMidiLearnArm);
    EncodeMidiTarget(m, target);
    to.SendMessage(&m);
}

inline void SendMidiLearnForget(const BMessenger& to, const MidiBinding& target) {
    BMessage m(kMsgMidiLearnForget);
    EncodeMidiTarget(m, target);
    to.SendMessage(&m);
}

inline std::string MidiLearnBadgeText(const MidiBinding* b, bool armed) {
    if (armed) return "Learn";
    if (!b) return std::string();
    char buf[16];
    std::snprintf(buf, sizeof(buf), "CC %d", b->cc);
    return std::string(buf);
}

// The two-item context menu a control opens. Returns 0 = learn, 1 = forget,
// -1 = dismissed. `boundCc` is the target's current CC (-1 = unbound).
inline int ShowMidiLearnMenu(BPoint screenAt, int boundCc, bool armed) {
    BPopUpMenu* menu = new BPopUpMenu("midilearn", false, false);
    BMenuItem* learn = new ThemedMenuItem(
        armed ? "MIDI Learn (listening)" : "MIDI Learn", nullptr);
    menu->AddItem(learn);
    BMenuItem* forget = new ThemedMenuItem("Forget MIDI Learn", nullptr);
    forget->SetEnabled(boundCc >= 0);
    menu->AddItem(forget);
    BMenuItem* sel = menu->Go(screenAt, false, true);
    int pick = -1;
    if (sel == learn) pick = 0;
    else if (sel == forget) pick = 1;
    delete menu;
    return pick;
}

} // namespace daw
