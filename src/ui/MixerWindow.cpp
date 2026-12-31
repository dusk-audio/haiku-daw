#include "MixerWindow.h"

#include "UiMetrics.h"
#include "Widgets.h"
#include "MidiLearnUi.h"
#include "widgets/DawTextField.h"   // the inline dB entry (M3.4)
#include "../model/types.h"         // kTrackTrimMax (the trim knob's ceiling)

#include <OS.h>          // system_time() — the peak holds' clock
#include <Cursor.h>
#include <Region.h>
#include <LayoutUtils.h>
#include <Screen.h>
#include <String.h>
#include <TextView.h>   // the inline level field's SelectAll

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace daw {

// Design metrics. All drawing and hit geometry is scaled together.
static constexpr float kStripW  = 128.0f;
static constexpr float kGap     = 4.0f;

// The full console shows four insert rows and two send rows; a compact dock
// opens their existing editors from summary buttons instead.
static constexpr float kFxRowH  = 20.0f;
static constexpr int   kMaxFxRows = 4;
static constexpr float kFxDotW  = 11.0f;
// Aux sends drawn on the strip (M3.4): two fit before the strip stops reading
// like a console strip. A longer list goes through the Sends button.
static constexpr int   kMaxSendRows = 2;
static constexpr float kSendRowH = 22.0f;
// The trim knob and its two neighbours (the phase button and the value text).
static constexpr float kTrimRowH = 26.0f;
// The horizontal scroll bar along the bottom of the rack.
static constexpr float kBarH    = 13.0f;
// The clip lamp above the stereo meter pair.
static constexpr float kLampH   = 6.0f;

// All the sub-control rects of one strip, laid out top -> bottom.
struct StripLayout {
    bool compact = false;
    BRect fxTitle, panVal;
    BRect input, fx, sends, out, autob, inst;   // section buttons
    BRect send[2];                              // per-send rows (M3.4)
    BRect sendKnob[2], sendLabel[2], sendVal[2];
    BRect trim, trimKnob, trimVal, phase;       // input trim + polarity (M3.4)
    BRect pan, val, fader, meter, meterL, meterR, lamp;
    BRect mon, arm, mute, solo, sgroup, name;
};

// `fxRows`/`sendRows` are the blocks every strip reserves (see FxRows() and
// SendRows()), so the sections below them line up across the whole rack.
static StripLayout LayoutStrip(float x0, float h, int fxRows, int sendRows,
                               bool compact) {
    StripLayout s;
    s.compact = compact;
    const float L = x0 + Themed(6), R = x0 + Themed(kStripW - 6);
    const float cx = x0 + Themed(kStripW * 0.5f);
    const BRect hidden(0, 0, -1, -1);
    s.fxTitle = hidden;
    for (int k = 0; k < kMaxSendRows; k++)
        s.send[k] = s.sendLabel[k] = s.sendKnob[k] = s.sendVal[k] = hidden;
    // Identity stays at the top, so it remains visible while mixing.
    s.name = BRect(L, Themed(compact ? 4 : 6), R, Themed(compact ? 23 : 28));
    float y = Themed(compact ? 27 : 34);
    auto row = [&](float ht) {
        BRect r(L, y, R, y + Themed(ht));
        y += Themed(ht + 4);
        return r;
    };
    auto split = [&](BRect r, BRect& a, BRect& b) {
        a = BRect(r.left, r.top, cx - Themed(2), r.bottom);
        b = BRect(cx + Themed(2), r.top, r.right, r.bottom);
    };
    if (compact) {
        split(row(19), s.input, s.out);
        split(row(19), s.fx, s.sends);
        // Two small knobs, with individual numeric readouts. No gain text is
        // packed into the pan row; the dB field has its own row below the fader.
        const BRect knobs = row(28);
        s.trim = knobs;
        s.trimKnob = BRect(L, knobs.top + Themed(4), L + Themed(24),
                          knobs.bottom - Themed(4));
        s.trimVal = BRect(L + Themed(26), knobs.top, cx - Themed(3), knobs.bottom);
        s.pan = BRect(cx + Themed(1), knobs.top + Themed(4), cx + Themed(25),
                      knobs.bottom - Themed(4));
        s.panVal = BRect(cx + Themed(27), knobs.top, R, knobs.bottom);
        const BRect aux = row(19);
        s.phase = BRect(L, aux.top, L + Themed(22), aux.bottom);
        s.autob = BRect(L + Themed(26), aux.top, L + Themed(66), aux.bottom);
        s.inst = BRect(L + Themed(70), aux.top, R, aux.bottom);
    } else {
        s.input = row(20);
        s.trim = row(kTrimRowH);
        s.trimKnob = BRect(L, s.trim.top, L + Themed(26), s.trim.bottom);
        s.trimVal = BRect(L + Themed(30), s.trim.top, R - Themed(28), s.trim.bottom);
        s.phase = BRect(R - Themed(22), s.trim.top + Themed(3), R,
                       s.trim.bottom - Themed(3));
        y += Themed(3);
        s.fxTitle = row(13);
        s.fx = row(fxRows * kFxRowH - 2);
        y += Themed(3);
        s.sends = row(20);
        for (int k = 0; k < sendRows; k++) {
            s.send[k] = row(kSendRowH - 2);
            s.sendLabel[k] = BRect(L, s.send[k].top, R - Themed(62), s.send[k].bottom);
            s.sendKnob[k] = BRect(R - Themed(59), s.send[k].top,
                                  R - Themed(39), s.send[k].bottom);
            s.sendVal[k] = BRect(R - Themed(35), s.send[k].top, R, s.send[k].bottom);
        }
        y += Themed(3);
        s.out = row(20);
        split(row(20), s.autob, s.inst);
        y += Themed(2);
        const BRect panRow = row(34);
        s.pan = BRect(L + Themed(14), panRow.top, L + Themed(48), panRow.bottom);
        s.panVal = BRect(L + Themed(55), panRow.top, R, panRow.bottom);
    }
    // The bottom rows are anchored upward, with room for the cap at either
    // end of its travel. Compact layout's folded lists leave a usable fader
    // even in a 260-design-pixel dock.
    y += Themed(4);
    const float botTop = std::max(y + Themed(12), h - Themed(80));
    s.fader = BRect(cx - Themed(36), y, cx - Themed(8), botTop);
    // The meter block: the clip lamp over a stereo pair, one bar per channel.
    // Two bars rather than one for the louder channel -- a console strip meter
    // that cannot show which side is hot is not a stereo meter.
    s.lamp   = BRect(cx + Themed(8), y, cx + Themed(30), y + Themed(kLampH));
    s.meterL = BRect(cx + Themed(8), y + Themed(kLampH + 2), cx + Themed(17), botTop);
    s.meterR = BRect(cx + Themed(20), y + Themed(kLampH + 2), cx + Themed(29), botTop);
    s.meter  = BRect(cx + Themed(8), y, cx + Themed(30), botTop);
    s.val = BRect(L, h - Themed(70), R, h - Themed(52));
    float by = h - Themed(47);
    s.mon = BRect(L, by, cx - Themed(2), by + Themed(19));
    s.arm = BRect(cx + Themed(2), by, R, by + Themed(19));
    by += Themed(23);
    // Mute, Solo and the solo-group box share the row (M3.4): a solo group is
    // a per-strip choice, and the box says which one the strip is in.
    s.mute = BRect(L, by, L + Themed(40), by + Themed(19));
    s.solo = BRect(L + Themed(44), by, L + Themed(84), by + Themed(19));
    s.sgroup = BRect(L + Themed(88), by, R, by + Themed(19));
    return s;
}

// One row inside a strip's insert block. Drawing and hit-testing both come
// through here so they cannot disagree about where a row is.
static BRect FxRowRect(const StripLayout& L, int i) {
    if (L.compact) return BRect(0, 0, -1, -1);
    const float top = L.fx.top + Themed(i * kFxRowH);
    return BRect(L.fx.left, top, L.fx.right, top + Themed(kFxRowH - 2));
}

static void DrawFitText(BView* view, BRect r, const char* text,
                        rgb_color color, bool centered = false) {
    if (!r.IsValid()) return;
    BString label(text);
    view->TruncateString(&label, B_TRUNCATE_END,
                          std::max(0.0f, r.Width() - Themed(6)));
    font_height fh;
    view->GetFontHeight(&fh);
    const float x = centered ? (r.left + r.right - view->StringWidth(label.String())) * .5f
                             : r.left + Themed(3);
    const float y = (r.top + r.bottom - fh.ascent - fh.descent) * .5f + fh.ascent;
    view->SetHighColor(color);
    view->DrawString(label.String(), BPoint(x, y));
}

static void DrawMixerButton(BView* view, BRect r, const char* text,
                            bool on, rgb_color accent) {
    BString label(text);
    view->TruncateString(&label, B_TRUNCATE_END,
                          std::max(0.0f, r.Width() - Themed(6)));
    DrawButton(view, r, label.String(), on, accent);
}

static BRect BypassRect(const StripLayout& L, int slot) {
    const BRect row = FxRowRect(L, slot);
    if (!row.IsValid()) return row;
    return BRect(row.right - Themed(kFxDotW + 4), row.top,
                 row.right, row.bottom);
}

static float MixerFloatOr(const BMessage& message, const char* name,
                           int32 index, float fallback) {
    // BMessage's typed Find methods zero their output even on failure. Merely
    // initializing it to unity (or -1 for absent RMS) does not preserve that
    // default when an older sender omits the field.
    float value = 0.0f;
    return message.FindFloat(name, index, &value) == B_OK ? value : fallback;
}

BRect MixerStripsView::ControlRect(int strip, Control control, int slot) const {
    if (strip < 0 || strip > (int)fStrips.size()) return BRect(0, 0, -1, -1);
    const bool master = strip == (int)fStrips.size();
    const StripLayout L = LayoutStrip(StripX(strip), StripAreaHeight(), FxRows(),
                                      SendRows(), CompactLayout());
    if (master && control != Control::Level && control != Control::Fader
        && control != Control::Clip && control != Control::Name)
        return BRect(0, 0, -1, -1);
    switch (control) {
        case Control::Input: return L.input;
        case Control::Output: return L.out;
        case Control::Inserts: return L.fx;
        case Control::InsertSlot:
            return slot >= 0 && slot < FxRowsFor(fStrips[(size_t)strip])
                        ? FxRowRect(L, slot) : BRect(0, 0, -1, -1);
        case Control::InsertBypass:
            return slot >= 0 && slot < (int)fStrips[(size_t)strip].fx.size()
                        && slot < kMaxFxRows - 1
                        ? BypassRect(L, slot) : BRect(0, 0, -1, -1);
        case Control::Sends: return L.sends;
        case Control::SendKnob:
            return slot >= 0 && slot < SendRowsFor(fStrips[(size_t)strip])
                        ? L.sendKnob[slot] : BRect(0, 0, -1, -1);
        case Control::Trim: return L.trimKnob;
        case Control::Pan: return L.pan;
        case Control::Level: return L.val;
        case Control::Fader: return L.fader;
        case Control::Clip: return L.lamp;
        case Control::Monitor: return L.mon;
        case Control::Arm: return L.arm;
        case Control::Mute: return L.mute;
        case Control::Solo: return L.solo;
        case Control::SoloGroup: return L.sgroup;
        case Control::Automation: return L.autob;
        case Control::Instrument:
            return fStrips[(size_t)strip].type == 1 ? L.inst : BRect(0, 0, -1, -1);
        case Control::Phase: return L.phase;
        case Control::Name: return L.name;
    }
    return BRect(0, 0, -1, -1);
}

// The trim knob's mapping is the kit-free MeterMath one (M3.4), so the knob's
// arithmetic is host-tested with the rest of the meter maths.
float MixerStripsView::TrimToKnob(float trim) {
    return daw::TrimToKnob(trim, kTrackTrimMax);
}

float MixerStripsView::KnobToTrim(float knob) {
    return daw::KnobToTrim(knob, kTrackTrimMax);
}

int MixerStripsView::FxRowsFor(const MixerStripInfo& s) {
    const int n = (int)s.fx.size();
    // Under the cap: one row per insert plus a trailing empty slot to add into.
    // At or over it: the last row becomes "+N more", which opens the editor --
    // so a long chain has no empty row, and adding goes through the editor.
    return n < kMaxFxRows ? n + 1 : kMaxFxRows;
}

void MixerStripsView::RecomputeFxRows() {
    int rows = 1;                    // the master strip still reserves the block
    for (const MixerStripInfo& s : fStrips)
        rows = std::max(rows, FxRowsFor(s));
    fFxRows = rows;
    // The send rows are the same idea (M3.4): every strip reserves what the
    // deepest strip needs, so the pan knobs, faders and meters stay on one
    // line across the rack. 0 when nothing has a send, which is most projects.
    int srows = 0;
    for (const MixerStripInfo& s : fStrips)
        srows = std::max(srows, SendRowsFor(s));
    fSendRows = srows;
}

int MixerStripsView::SendRowsFor(const MixerStripInfo& s) {
    return std::min<int>((int)s.sends.size(), kMaxSendRows);
}

MixerScrollBar::MixerScrollBar(const char* name, orientation dir, float min,
                               float max, std::function<void(float)> onValue)
    : BScrollBar(name, nullptr, min, max, dir), fOnValue(std::move(onValue)) {}

void MixerScrollBar::ValueChanged(float newValue) {
    BScrollBar::ValueChanged(newValue);
    if (fOnValue) fOnValue(newValue);
}

MixerStripsView::MixerStripsView(BRect frame, std::vector<MixerStripInfo> strips,
                                 float masterGain, BMessenger apply)
    : BView(frame, "strips", B_FOLLOW_ALL_SIDES,
            B_WILL_DRAW | B_FRAME_EVENTS | B_NAVIGABLE | B_FULL_UPDATE_ON_RESIZE),
      fStrips(std::move(strips)), fMasterGain(masterGain), fApply(apply) {
    ApplyTheme();
    RecomputeFxRows();
    // Real scrollbar (package 52): the rack pans by pixel offset, so the bar
    // reports its value instead of scrolling a target (MixerScrollBar).
    fHBar = new MixerScrollBar("mixerh", B_HORIZONTAL, 0.0f, 1.0f,
                               [this](float v) { SetScrollX(v, false); });
    AddChild(fHBar);
    LayoutBar();
}

void MixerStripsView::ApplyTheme() {
    SetViewColor(ColBackground());
    SetLowColor(ColBackground());
    BFont font = ThemeFont();
    SetFont(&font);
    CancelLevelEntry();
    LayoutBar();
    SetScrollX(fScrollX, true);
    InvalidateLayout();
    Invalidate();
}

BSize MixerStripsView::MinSize() {
    return BLayoutUtils::ComposeSize(ExplicitMinSize(),
        BSize(Themed(2 * kStripW + 3 * 8 + kGap), Themed(260)));
}

BSize MixerStripsView::MaxSize() {
    return BLayoutUtils::ComposeSize(ExplicitMaxSize(),
                                     BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
}

BSize MixerStripsView::PreferredSize() {
    return BLayoutUtils::ComposeSize(ExplicitPreferredSize(),
        BSize(Themed(6 * (kStripW + kGap) + 16), Themed(520)));
}

float MixerStripsView::StripWidth() const { return Themed(kStripW); }

bool MixerStripsView::CompactLayout() const {
    // Choose the list layout only when there is room for a useful fader below
    // the largest insert/send block. All strips use the same choice and rows.
    const float fullHeight = 392 + (FxRows() - 1) * kFxRowH + SendRows() * 24;
    return StripAreaHeight() < Themed(fullHeight);
}

void MixerStripsView::AttachedToWindow() {
    BView::AttachedToWindow();
    // The keyboard drives the rack (package 52): Left/Right pick a strip and
    // Up/Down its gain, so a mixer is usable without a mouse at all.
    MakeFocus(true);
    LayoutBar();
    SetScrollX(fScrollX, true);
}

float MixerStripsView::BarThickness() const { return Themed(kBarH); }

float MixerStripsView::StripAreaHeight() const {
    return std::max(Themed(240), Bounds().Height() - BarThickness() - Themed(2));
}

void MixerStripsView::LayoutBar() {
    if (fHBar == nullptr) return;
    const float b = BarThickness();
    fHBar->MoveTo(Themed(1), Bounds().bottom - b + Themed(1));
    fHBar->ResizeTo(std::max(Themed(1), Bounds().Width() - Themed(2)), b - Themed(1));
}

void MixerStripsView::FrameResized(float, float) {
    CancelLevelEntry();
    LayoutBar();
    SetScrollX(fScrollX, true);   // the range changed with the width
    Invalidate();
}

float MixerStripsView::StripX(int i) const {
    // i == count is the MASTER, and the master is pinned to the view's right
    // edge instead of travelling with the pan (see MasterX). Every caller --
    // drawing, hit-testing, the level field, the drag maths -- asks for a
    // strip's left edge through here, so this is the one place that has to know.
    if (i == (int)fStrips.size()) return MasterX();
    return Themed(8 + i * (kStripW + kGap)) - fScrollX;
}

// The master does NOT scroll: it is pinned to the view's right edge, outside the
// panned content, so it is always in front of the user. It used to be drawn at
// StripX(fStrips.size()), the far right end of the rack, which on a screen
// narrower than the console put the master fader and meter off-window.
float MixerStripsView::MasterX() const {
    return std::max(Themed(8), Bounds().right - Themed(8 + kStripW));
}

float MixerStripsView::ContentWidth() const {
    return Themed((float)fStrips.size() * (kStripW + kGap));
}

// How far the rack can pan: everything left of the master's own column.
float MixerStripsView::MaxScroll() const {
    const float visible = std::max(0.0f, MasterX() - Themed(kGap + 8));
    const float max = ContentWidth() - visible;
    return max > 0.0f ? max : 0.0f;
}

void MixerStripsView::SetScrollX(float x, bool moveBar) {
    const float max = MaxScroll();
    if (x < 0.0f) x = 0.0f;
    if (x > max) x = max;
    const bool moved = (x != fScrollX);
    fScrollX = x;
    // The bar follows the pan (a wheel move); a pan that CAME from the bar must
    // not push the value back into it. BScrollBar's own SetValue calls our
    // ValueChanged, so the loop closes by itself: the callback re-enters here
    // with the value we just took and returns at the SetValue below.
    //
    // The RANGE and PROPORTION are refreshed whenever the caller asks for a bar
    // sync, even when the offset did not move: a resize changes them while the
    // clamped offset stays put, and the old early return left the thumb sized
    // for the previous width (a window dragged wider had a thumb that could not
    // reach the end of the rack).
    if (moveBar && fHBar != nullptr) {
        fHBar->SetRange(0.0f, std::max(1.0f, max));
        fHBar->SetProportion(max > 0.0f
                                 ? std::clamp((MasterX() - Themed(kGap + 8))
                                                  / ContentWidth(), 0.0f, 1.0f)
                                 : 1.0f);
        if (moved) fHBar->SetValue(fScrollX);
    }
    if (moved) Invalidate();
}

void MixerStripsView::SetPeaks(
        const std::map<uint64, std::pair<float, float>>& peaks,
        float masterL, float masterR, float masterRmsL, float masterRmsR) {
    const bool shown = !IsHidden() && (Window() == nullptr || !Window()->IsHidden());
    auto visible = [&](int strip) {
        const float x = StripX(strip);
        return x + StripWidth() >= 0 && x <= MasterX() - Themed(kGap);
    };
    const int64_t now = system_time();
    auto updateMeter = [&](MeterState& meter, float l, float r) {
        const float oldL = meter.holdL.Frac(), oldR = meter.holdR.Frac();
        const bool clipL = meter.clipL.Clipped(), clipR = meter.clipR.Clipped();
        meter.holdL.Update(LinToFrac(l), now);
        meter.holdR.Update(LinToFrac(r), now);
        meter.clipL.Latch(ReachesClipLevel(l));
        meter.clipR.Latch(ReachesClipLevel(r));
        return oldL != meter.holdL.Frac() || oldR != meter.holdR.Frac()
            || clipL != meter.clipL.Clipped() || clipR != meter.clipR.Clipped();
    };
    // The audio poll runs even when the floating console is hidden. Maintain
    // its holds/latches, but don't schedule paints for an invisible rack or
    // unchanged silence. A meter tick redraws meters, never static labels.
    for (size_t i = 0; i < fStrips.size(); i++) {
        const MixerStripInfo& s = fStrips[i];
        std::pair<float, float> current{0, 0}, previous{0, 0};
        if (auto it = peaks.find(s.trackId); it != peaks.end()) current = it->second;
        if (auto it = fPeaks.find(s.trackId); it != fPeaks.end()) previous = it->second;
        const bool changed = updateMeter(fMeter[s.trackId], current.first, current.second);
        if (shown && visible((int)i) && (changed || current != previous))
            Invalidate(MeterPaintRect((int)i));
    }
    fPeaks = peaks;
    const bool masterChanged = updateMeter(fMasterMeter, masterL, masterR)
                            || masterL != fMasterL || masterR != fMasterR
                            || masterRmsL != fMasterRmsL || masterRmsR != fMasterRmsR;
    fMasterL = masterL; fMasterR = masterR;
    fMasterRmsL = masterRmsL; fMasterRmsR = masterRmsR;
    if (shown && masterChanged) Invalidate(MeterPaintRect((int)fStrips.size()));
}

// The wheel adjusts the control under the pointer and pans the rack only from
// bare panel space (package 52): a wheel over a fader that scrolled the console
// sideways was the one gesture nobody expects.
bool MixerStripsView::WheelAdjust(BPoint where, float dy) {
    const int i = StripAt(where);
    if (i < 0) return false;
    const bool master = (i == (int)fStrips.size());
    const StripLayout L = LayoutStrip(StripX(i), StripAreaHeight(), FxRows(),
                                      SendRows(), CompactLayout());
    const bool fine = (modifiers() & B_SHIFT_KEY) != 0;
    if (L.fader.Contains(where)) {
        NudgeStripGain(i, -dy * (fine ? 0.1f : 0.5f));
        return true;
    }
    if (master) return false;
    MixerStripInfo& s = fStrips[i];
    if (L.pan.Contains(where) || L.panVal.Contains(where)) {
        float p = s.pan + -dy * (fine ? 0.005f : 0.02f);
        if (p < -1.0f) p = -1.0f; if (p > 1.0f) p = 1.0f;
        s.pan = p;
        ApplyStrip(i); Invalidate();
        return true;
    }
    if (L.trimKnob.Contains(where) || L.trimVal.Contains(where)) {
        const float knob = TrimToKnob(s.trim) + -dy * (fine ? 0.01f : 0.05f);
        s.trim = KnobToTrim(knob);
        ApplyStrip(i); Invalidate();
        return true;
    }
    for (int k = 0; k < SendRows() && k < (int)s.sends.size(); k++) {
        if (!L.sendKnob[k].Contains(where)) continue;
        float v = s.sends[(size_t)k].level + -dy * (fine ? 0.01f : 0.05f);
        if (v < 0.0f) v = 0.0f; if (v > 1.5f) v = 1.5f;
        s.sends[(size_t)k].level = v;
        PostSendLevel(i, k, v);
        Invalidate();
        return true;
    }
    if (L.meter.Contains(where)) {   // the lamp block: a click, not a wheel
        return false;
    }
    return false;                    // bare panel: the caller pans the rack
}

void MixerStripsView::ClearClipLamps(int i) {
    if (i == (int)fStrips.size()) {
        fMasterMeter.clipL.Reset();
        fMasterMeter.clipR.Reset();
    } else if (i >= 0 && i < (int)fStrips.size()) {
        MeterState& m = fMeter[fStrips[i].trackId];
        m.clipL.Reset();
        m.clipR.Reset();
    }
    Invalidate();
}

void MixerStripsView::NudgeStripGain(int i, float deltaDb) {
    if (i == (int)fStrips.size()) {
        fMasterGain = NudgeGainDb(fMasterGain, deltaDb);
    } else if (i >= 0 && i < (int)fStrips.size()) {
        fStrips[i].gain = NudgeGainDb(fStrips[i].gain, deltaDb);
    } else {
        return;
    }
    ApplyStrip(i);
    Invalidate();
}

void MixerStripsView::DrawStrip(int i, const MixerStripInfo* info, float gain,
                                float peakL, float peakR, bool master) {
    const float x0 = StripX(i);
    const float h = StripAreaHeight();
    BRect strip(x0, Themed(2), x0 + StripWidth(), h - Themed(2));
    const StripLayout L = LayoutStrip(x0, h, FxRows(), SendRows(), CompactLayout());
    const int type = info ? info->type : 0;
    const rgb_color accent = master ? PanelAccent(ColAccent())
                           : type == 1 ? PanelAccent(ColMidiAccent())
                                       : PanelAccent(ColAudioAccent());
    const rgb_color tc = info ? TrackColor(info->colorIndex) : ColAccent();
    BFont font = ThemeFont();
    BFont small = font;
    small.SetSize(std::max(Themed(9), font.Size() - Themed(2)));
    BFont bold = ThemeFontBold();
    SetFont(&font);
    SetHighColor(ColHeader());
    FillRect(strip);
    SetHighColor(ColGrid());
    StrokeRect(strip);

    // MIDI learn (spec 63): the strip's fader (track gain, or the master gain
    // on the last strip) and its pan knob. Looked up by target, from the
    // bindings MainWindow pushed.
    MidiBinding gainTarget;
    gainTarget.target = master ? MidiTarget::MasterGain : MidiTarget::TrackGain;
    gainTarget.track = master ? kInvalidTrackId
                              : (TrackId)(info ? info->trackId : 0);
    MidiBinding panTarget;
    panTarget.target = MidiTarget::TrackPan;
    panTarget.track = (TrackId)(info ? info->trackId : 0);
    const MidiBinding* gainBind = FindMidiBinding(fMidiLearn, gainTarget);
    const MidiBinding* panBind = info ? FindMidiBinding(fMidiLearn, panTarget)
                                      : nullptr;
    const bool gainArmed = fLearnArmed
        && SameMidiTarget(fLearnTarget, gainTarget);
    const bool panArmed = info && fLearnArmed
        && SameMidiTarget(fLearnTarget, panTarget);

    // Track identity is calm panel text, with its colour carried by one strip.
    // It does not turn an entire bank of names into a wall of saturated boxes.
    SetHighColor(ColChromeHi());
    FillRect(L.name);
    SetHighColor(tc);
    FillRect(BRect(L.name.left, L.name.top, L.name.left + Themed(3), L.name.bottom));
    SetFont(&bold);
    {
        BRect nameR = L.name.InsetByCopy(Themed(4), 0);
        if (gainBind || gainArmed) {
            const float bw = MidiLearnBadgeWidth();
            const BRect br(L.name.right - bw,
                           L.name.top + (L.name.Height() - MidiLearnBadgeHeight()) * 0.5f,
                           L.name.right,
                           L.name.top + (L.name.Height() + MidiLearnBadgeHeight()) * 0.5f);
            const std::string label = MidiLearnBadgeText(gainBind, gainArmed);
            DrawMidiLearnBadge(this, br, label.c_str(), gainArmed);
            nameR.right -= bw + 2.0f;
        }
        DrawFitText(this, nameR,
                    info ? info->name.c_str() : "Master", ColText());
    }
    SetFont(&small);

    if (info) {
        const std::string input = info->inputLabel.empty()
                                ? (info->hasInput ? "Routed" : "None")
                                : info->inputLabel;
        const std::string inText = (L.compact ? "In " : "Input: ") + input;
        DrawMixerButton(this, L.input, inText.c_str(), info->hasInput, ColMon());

        char text[64];
        const int nfx = (int)info->fx.size();
        const int rows = FxRowsFor(*info);
        if (L.compact) {
            std::snprintf(text, sizeof(text), "Inserts %d", nfx);
            DrawMixerButton(this, L.fx, text, false, accent);
        } else {
            std::snprintf(text, sizeof(text), "INSERTS  %d", nfx);
            DrawFitText(this, L.fxTitle, text, ColTextDim());
            for (int r = 0; r < rows; r++) {
                const BRect rr = FxRowRect(L, r);
                const bool overflow = nfx >= kMaxFxRows && r == kMaxFxRows - 1;
                const bool empty = !overflow && r >= nfx;
                SetHighColor(ColLcd());
                FillRect(rr);
                SetHighColor(ColGrid());
                StrokeRect(rr);
                if (overflow) {
                    std::snprintf(text, sizeof(text), "+%d more inserts", nfx - (kMaxFxRows - 1));
                    DrawFitText(this, rr, text, ColTextDim());
                    continue;
                }
                if (empty) {
                    DrawFitText(this, rr, "+ Add effect", ColTextDim());
                    continue;
                }
                const MixerInsertInfo& ins = info->fx[(size_t)r];
                BRect label(rr.left, rr.top, rr.right - Themed(kFxDotW + 5), rr.bottom);
                DrawFitText(this, label, ins.name.c_str(),
                            ins.bypassed ? ColTextDim() : ColText());
                const BRect dot = BypassRect(L, r).InsetByCopy(Themed(4), Themed(6));
                SetHighColor(ins.bypassed ? ColTextDim() : accent);
                if (ins.bypassed) StrokeEllipse(dot);
                else FillEllipse(dot);
            }
            if (fDrag == Drag::FxSlot && fDragStrip == i
                && fDragFxTo >= 0 && fDragFxTo < rows) {
                SetHighColor(accent);
                StrokeRect(FxRowRect(L, fDragFxTo));
            }
        }

        const int nsend = (int)info->sends.size();
        std::snprintf(text, sizeof(text), "Sends %d", nsend);
        DrawMixerButton(this, L.sends, text, false, accent);
        if (!L.compact) {
            for (int k = 0; k < SendRows() && k < nsend; k++) {
                const MixerSendInfo& send = info->sends[(size_t)k];
                DrawFitText(this, L.sendLabel[k], send.label.c_str(), ColText());
                const float frac = std::clamp(send.level / 1.5f, 0.0f, 1.0f);
                DrawKnob(this, L.sendKnob[k], frac * 2 - 1, accent, false);
                const float db = GainToDb(send.level);
                if (db <= -80) std::snprintf(text, sizeof(text), "-inf");
                else std::snprintf(text, sizeof(text), "%+.1f", db);
                DrawFitText(this, L.sendVal[k], text, ColTextDim(), true);
            }
        }
        const bool outMaster = info->outLabel.empty() || info->outLabel == "Mst"
                            || info->outLabel == "Master";
        const std::string out = outMaster ? "Master" : info->outLabel;
        const std::string outText = (L.compact ? "Out " : "Out: ") + out;
        DrawMixerButton(this, L.out, outText.c_str(), false, accent);
        DrawMixerButton(this, L.autob, "Auto", info->autoMode != 0, ColMidiAccent());
        if (type == 1)
            DrawMixerButton(this, L.inst, L.compact ? "Inst" : "Instrument", true, ColMidiAccent());
        DrawKnob(this, L.trimKnob, TrimToKnob(info->trim), accent);
        DrawMixerButton(this, L.phase, "Ø", info->phaseInvert, ColRec());
        const float trimDb = GainToDb(info->trim);
        if (trimDb <= -80) std::snprintf(text, sizeof(text), "-inf");
        else std::snprintf(text, sizeof(text), "%+.1f", trimDb);
        const float titleH = Themed(12);
        BRect title = L.trimVal; title.bottom = title.top + titleH;
        BRect value = L.trimVal; value.top = title.bottom;
        DrawFitText(this, title, "Trim", ColTextDim(), true);
        DrawFitText(this, value, text, ColText(), true);
        DrawKnob(this, L.pan, info->pan, accent);
        const int pan = (int)std::round(std::fabs(info->pan) * 100);
        if (pan == 0) std::snprintf(text, sizeof(text), "C");
        else std::snprintf(text, sizeof(text), "%c%d", info->pan < 0 ? 'L' : 'R', pan);
        title = L.panVal; title.bottom = title.top + titleH;
        value = L.panVal; value.top = title.bottom;
        if (panBind || panArmed) {
            const float bw = MidiLearnBadgeWidth();
            const BRect br(L.panVal.right - bw, L.panVal.top,
                           L.panVal.right, L.panVal.top + MidiLearnBadgeHeight());
            const std::string plabel = MidiLearnBadgeText(panBind, panArmed);
            DrawMidiLearnBadge(this, br, plabel.c_str(), panArmed);
            title.right = br.left - 2.0f;
            value.right = br.left - 2.0f;
        }
        DrawFitText(this, title, "Pan", ColTextDim(), true);
        DrawFitText(this, value, text, ColText(), true);
    } else {
        // The master still shares the bank's fader baseline; the space above
        // it names its destination and meter instead of implying dead controls.
        DrawFitText(this, L.compact ? L.input | L.out : L.input,
                    "MASTER OUTPUT", ColTextDim(), true);
        DrawFitText(this, L.pan | L.panVal, "Stereo", ColTextDim(), true);
    }

    DrawFader(this, L.fader, GainToFaderFrac(gain), FaderUnityFrac());
    if (gainArmed) {
        SetHighColor(ColAccent());
        StrokeRect(L.fader.InsetByCopy(-Themed(2.0f), -Themed(2.0f)));
    }
    if (panArmed) {
        SetHighColor(ColAccent());
        StrokeRect(L.pan.InsetByCopy(-Themed(2.0f), -Themed(2.0f)));
    }
    DrawStripMeters(i, peakL, peakR, master);
    // A dedicated level readout is the exact value a double-click edits.
    char db[32];
    if (gain <= 1e-4f) std::snprintf(db, sizeof(db), "-inf dB");
    else std::snprintf(db, sizeof(db), "%+.1f dB", GainToDb(gain));
    SetHighColor(ColLcd());
    FillRect(L.val);
    DrawFitText(this, L.val, db, ColLcdText(), true);
    SetFont(&font);
    if (info) {
        DrawMixerButton(this, L.mon, "I", info->inputMonitor, ColMon());
        DrawMixerButton(this, L.arm, "R", info->armed, ColRec());
        DrawMixerButton(this, L.mute, "M", info->muted, ColMute());
        DrawMixerButton(this, L.solo, "S", info->soloed, ColSolo());
        char group[12];
        if (info->soloGroup > 0) std::snprintf(group, sizeof(group), "G%d", info->soloGroup);
        else std::snprintf(group, sizeof(group), "G");
        SetFont(&small);
        DrawMixerButton(this, L.sgroup, group, info->soloGroup > 0, ColSolo());
    } else {
        DrawFitText(this, L.mon | L.arm, "Stereo mix", ColTextDim(), true);
    }
    SetFont(&font);
    if (i == fCurStrip && IsFocus()) {
        SetHighColor(ColAccent());
        StrokeRect(strip.InsetBySelf(Themed(1), Themed(1)));
    }
}

BRect MixerStripsView::MeterPaintRect(int strip) const {
    const StripLayout L = LayoutStrip(StripX(strip), StripAreaHeight(), FxRows(),
                                      SendRows(), CompactLayout());
    // app_server reports damage in whole device pixels. Round outward here
    // so the partial-paint test also agrees at 150% or a custom plain font.
    return BRect(std::floor(L.meter.left - Themed(1)),
                 std::floor(L.meter.top - Themed(1)),
                 std::ceil(L.meter.right + Themed(6)),
                 std::ceil(L.meter.bottom + Themed(1)));
}

void MixerStripsView::DrawStripMeters(int i, float peakL, float peakR, bool master) {
    const StripLayout L = LayoutStrip(StripX(i), StripAreaHeight(), FxRows(),
                                      SendRows(), CompactLayout());
    SetHighColor(ColHeader());
    FillRect(MeterPaintRect(i));
    const MeterState& ms = master ? fMasterMeter : fMeter[fStrips[(size_t)i].trackId];
    DrawMeterBar(this, L.meterL, peakL, false, master ? fMasterRmsL : -1, ms.holdL.Frac());
    DrawMeterBar(this, L.meterR, peakR, false, master ? fMasterRmsR : -1, ms.holdR.Frac());
    DrawClipLamp(this, L.lamp, ms.clipL.Clipped() || ms.clipR.Clipped());
    SetHighColor(ColTextDim());
    for (int t = 0; t < kMeterTickCount; t++) {
        const float yy = L.meterR.bottom - L.meterR.Height() * DbToFrac(kMeterTicksDb[t]);
        if (yy < L.meterR.top || yy > L.meterR.bottom) continue;
        StrokeLine(BPoint(L.meterR.right + Themed(2), yy),
                   BPoint(L.meterR.right + Themed(5), yy));
    }
}

void MixerStripsView::Draw(BRect update) {
    const BRect meterBand = MeterPaintRect((int)fStrips.size());
    const bool metersOnly = update.top >= meterBand.top && update.bottom <= meterBand.bottom;
    if (metersOnly) fMeterPaintCount++;
    else {
        fFullPaintCount++;
        SetHighColor(ColBackground());
        FillRect(update);
    }
    PushState();
    BRegion rack(BRect(0, 0, MasterX() - Themed(kGap), StripAreaHeight()));
    ConstrainClippingRegion(&rack);
    if (fStrips.empty() && !metersOnly) {
        BFont font = ThemeFont();
        SetFont(&font);
        const BRect text(Themed(16), Themed(24), MasterX() - Themed(16), Themed(50));
        DrawFitText(this, text, "No channels. Add a track from the Track menu.", ColTextDim());
    }
    for (size_t i = 0; i < fStrips.size(); i++) {
        // Cull strips panned out of view: a 40-strip console redraws what is on
        // screen, not the whole rack, on every meter tick.
        const float x0 = StripX((int)i);
        if (x0 + StripWidth() < 0.0f || x0 > MasterX() - Themed(kGap)) continue;
        const MixerStripInfo& s = fStrips[i];
        float pl = 0, pr = 0;
        if (auto it = fPeaks.find(s.trackId); it != fPeaks.end()) {
            pl = it->second.first; pr = it->second.second;
        }
        if (metersOnly) {
            if (update.Intersects(MeterPaintRect((int)i)))
                DrawStripMeters((int)i, pl, pr, false);
        } else {
            DrawStrip((int)i, &s, s.gain, pl, pr, false);
        }
    }
    PopState();
    if (metersOnly) {
        if (update.Intersects(meterBand))
            DrawStripMeters((int)fStrips.size(), fMasterL, fMasterR, true);
    } else {
        DrawStrip((int)fStrips.size(), nullptr, fMasterGain, fMasterL, fMasterR, true);
    }
}

int MixerStripsView::StripAt(BPoint where) const {
    if (where.y < 0 || where.y > StripAreaHeight()) return -1;
    // The master first: it is pinned over the panning content's right edge, so a
    // click there belongs to it even while a strip is panned underneath.
    const float mx = MasterX();
    if (where.x >= mx && where.x <= mx + StripWidth()) return (int)fStrips.size();
    if (where.x < 0 || where.x > mx - Themed(kGap)) return -1;
    for (int i = 0; i < (int)fStrips.size(); i++) {
        const float x0 = StripX(i);
        if (where.x >= x0 && where.x <= x0 + StripWidth()) return i;
    }
    return -1;
}

void MixerStripsView::SetCurrentStrip(int i) {
    if (i < 0) i = 0;
    if (i > (int)fStrips.size()) i = (int)fStrips.size();
    if (i == fCurStrip) return;
    fCurStrip = i;
    if (i < (int)fStrips.size()) {
        const float left = StripX(i);
        const float right = left + StripWidth();
        if (left < Themed(8)) SetScrollX(fScrollX + left - Themed(8));
        else if (right > MasterX() - Themed(kGap))
            SetScrollX(fScrollX + right - MasterX() + Themed(kGap));
    }
    Invalidate();
}

void MixerStripsView::ApplyStrip(int i) {
    if (i == (int)fStrips.size()) {   // master
        BMessage m(kMsgApplyMaster);
        m.AddFloat("gain", fMasterGain);
        SendIntent(m);
        return;
    }
    if (i < 0 || i >= (int)fStrips.size()) return;
    const MixerStripInfo& s = fStrips[i];
    BMessage m(kMsgApplyMix);
    m.AddInt64("track", (int64)s.trackId);
    m.AddFloat("gain", s.gain);
    m.AddFloat("pan", s.pan);
    m.AddBool("mute", s.muted);
    m.AddBool("solo", s.soloed);
    // The strip extras (M3.4). The window's handler diffs every field against
    // the model and only the changed ones become commands, so sending the
    // whole strip state on every gesture stays one clean undo step.
    m.AddFloat("trim", s.trim);
    m.AddBool("phase", s.phaseInvert);
    m.AddInt32("sgroup", s.soloGroup);
    SendIntent(m);
}

// One send's level (M3.4). The destination is addressed by INDEX into the
// track's send list — the strip drew that list, and a knob drag is one
// gesture, so an index that has moved under it is the same hazard the insert
// reorder already handles by naming the track in the message.
void MixerStripsView::PostSendLevel(int i, int index, float level) {
    if (i < 0 || i >= (int)fStrips.size()) return;
    BMessage m(kMsgMixSend);
    m.AddInt64("track", (int64)fStrips[i].trackId);
    m.AddInt32("index", index);
    m.AddFloat("level", level);
    SendIntent(m);
}

// --- the inline dB entry (M3.4) -------------------------------------------

void MixerStripsView::BeginLevelEntry(int strip) {
    if (strip < 0 || strip > (int)fStrips.size()) return;
    const float x0 = StripX(strip);
    const StripLayout L = LayoutStrip(x0, StripAreaHeight(), FxRows(),
                                      SendRows(), CompactLayout());
    // The field covers the strip's value row, so what is being typed is where
    // the value it replaces was.
    BRect r = L.val;
    r.top -= Themed(3); r.bottom += Themed(3);
    if (fLevelField == nullptr) {
        fLevelField = new DawTextField(r, "mixlevel", NULL, "",
                                       new BMessage(kMsgMixLevelCommit),
                                       B_FOLLOW_LEFT_TOP);
        fLevelField->SetDivider(0.0f);
        fLevelField->SetTarget(this);
        AddChild(fLevelField);
        // Born hidden: it appears over the strip it is editing, and only while
        // that edit is open.
        fLevelField->Hide();
    } else {
        fLevelField->MoveTo(r.left, r.top);
        fLevelField->ResizeTo(r.Width(), r.Height());
    }
    // The master strip can be typed into as well, so it is a value a level
    // field may hold -- the same field, the same parse, either way.
    const bool master = (strip == (int)fStrips.size());
    const float gain = master ? fMasterGain : fStrips[(size_t)strip].gain;
    char db[32];
    const float d = gain > 1e-4f ? 20.0f * std::log10(gain) : -80.0f;
    if (d <= -80.0f) std::snprintf(db, sizeof(db), "-inf");
    else             std::snprintf(db, sizeof(db), "%.1f", d);
    fLevelStrip = strip;
    fLevelField->SetText(db);
    // Show() and Hide() adjust a show LEVEL, so calling Show() twice and
    // Hide() once leaves the field on screen: the pair is balanced here, and
    // only ever moves when the state actually changes.
    if (fLevelField->IsHidden()) fLevelField->Show();
    fLevelField->MakeFocus(true);
    // Select what is there, so typing replaces the old figure instead of
    // appending to it.
    if (BTextView* tv = fLevelField->TextView()) {
        tv->SelectAll();
    }
}

void MixerStripsView::CommitLevelEntry() {
    if (fLevelStrip < 0 || fLevelField == nullptr) return;
    const int strip = fLevelStrip;
    const std::string typed = fLevelField->Text() ? fLevelField->Text() : "";
    float db = 0.0f;
    // ParseDecibels clamps to the fader's own range (kFaderMinDb..kFaderMaxDb),
    // which IS the fader's range now -- so a typed value is never clamped a
    // second time, silently, to a ceiling the field never advertised. What the
    // value row reads back is what the model gets.
    if (ParseDecibels(typed, &db)) {
        const float gain = GainFromDb(db);
        if (strip == (int)fStrips.size()) fMasterGain = gain;
        else                              fStrips[(size_t)strip].gain = gain;
        ApplyStrip(strip);
    }
    // A value that could not be read is simply not applied: the fader stays
    // where it was, which is the honest outcome for a mistyped level.
    CancelLevelEntry();
}

void MixerStripsView::CancelLevelEntry() {
    fLevelStrip = -1;
    // Only when it is showing: Hide() on an already hidden view would take the
    // level below zero and the next Show() would have to climb back.
    if (fLevelField != nullptr && !fLevelField->IsHidden()) fLevelField->Hide();
    Invalidate();
}

void MixerStripsView::SetStrips(std::vector<MixerStripInfo> strips, float masterGain) {
    if (fDrag != Drag::None) return;   // don't disrupt an in-progress gesture
    // ... nor an open typed-level field: the strip it is over may have moved.
    if (fLevelStrip >= 0) CancelLevelEntry();
    fStrips = std::move(strips);
    fMasterGain = masterGain;
    RecomputeFxRows();
    // A strip list that shrank (a track was deleted) must not leave the
    // keyboard's current strip past the end: it would then address the master.
    if (fCurStrip > (int)fStrips.size()) fCurStrip = (int)fStrips.size();
    LayoutBar();
    SetScrollX(fScrollX, true);        // the content width changed
    Invalidate();
}

void MixerStripsView::ResetSession() {
    // Called with this view's host window locked. In particular, do not finish
    // the old gesture through ApplyStrip/CommitLevelEntry: New/Open may reuse
    // its track id for an entirely different channel.
    if (fLevelField != nullptr) fLevelField->MakeFocus(false);
    CancelLevelEntry();
    fDrag = Drag::None;
    fDragStrip = -1;
    fDragFxFrom = fDragFxTo = -1;
    fDragFxTrack = 0;
    fSendIndex = -1;
    fFaderGrabY = fPanGrabY = fTrimGrabY = fSendGrabY = 0.0f;
    fFaderOrig = fTrimOrig = fSendOrig = 1.0f;
    fPanOrig = 0.0f;
    fStrips.clear();
    fPeaks.clear();
    fMeter.clear();
    fLearnArmed = false;
    fMidiLearn.clear();
    fMasterMeter = MeterState{};
    fMasterGain = 1.0f;
    fMasterL = fMasterR = 0.0f;
    fMasterRmsL = fMasterRmsR = -1.0f;
    fCurStrip = 0;
    RecomputeFxRows();
    LayoutBar();
    SetScrollX(0.0f, true);
    fPointerHelp.clear();
    SetToolTip(static_cast<const char*>(nullptr));
    const BCursor cursor(B_CURSOR_ID_SYSTEM_DEFAULT);
    SetViewCursor(&cursor);
    fPointerCursor = B_CURSOR_ID_SYSTEM_DEFAULT;
    Invalidate();
}

void MixerStripsView::SetMidiLearnState(bool armed,
                                        const MidiBinding& armedTarget,
                                        const std::vector<MidiBinding>& bindings) {
    fLearnArmed = armed;
    fLearnTarget = armedTarget;
    fMidiLearn = bindings;
    Invalidate();
}

void MixerStripsView::Post(uint32 what, uint64 track) {
    BMessage m(what);
    m.AddInt64("track", (int64)track);
    SendIntent(m);
}

void MixerStripsView::SendIntent(BMessage& message) {
    // A gesture can enqueue its intent behind an already queued New/Open.
    // Keep the generation of the snapshot it edited so MainWindow can reject
    // that intent after replacement, even when the new session reuses ids.
    if (fProjectGeneration != 0)
        message.AddInt64("ui_project", fProjectGeneration);
    fApply.SendMessage(&message);
}

void MixerStripsView::MouseDown(BPoint where) {
    // Any click outside the inline level field ends that gesture first: the
    // field is a child view, so a click on the strip behind it never reaches
    // it, and leaving it up would hide the value it is covering.
    if (fLevelStrip >= 0 && fLevelField != nullptr) CancelLevelEntry();

    MakeFocus(true);   // the keyboard drives the strip that was clicked (P)
    const int i = StripAt(where);
    if (i < 0) return;
    SetCurrentStrip(i);
    const float x0 = StripX(i);
    const float h  = StripAreaHeight();
    const bool master = (i == (int)fStrips.size());
    const StripLayout L = LayoutStrip(x0, h, FxRows(), SendRows(), CompactLayout());

    BMessage* msg = Window() ? Window()->CurrentMessage() : nullptr;
    int32 clicks = 1;
    if (msg) msg->FindInt32("clicks", &clicks);

    // The clip lamp: a click clears the latched clip (the master meter's own
    // gesture), and nothing else about the strip. Deliberately BEFORE the
    // double-click test below: a lamp is not a control you type into.
    if (L.lamp.Contains(where)) {
        ClearClipLamps(i);
        return;
    }

    // Right-click on the fader or the pan knob (spec 63) opens the MIDI-learn
    // menu instead of starting a drag or the inline dB entry.
    int32 buttons = 0;
    if (msg) msg->FindInt32("buttons", &buttons);
    if ((buttons & B_SECONDARY_MOUSE_BUTTON)
        && (L.fader.Contains(where)
            || (!master && (L.pan.Contains(where) || L.panVal.Contains(where))))) {
        MidiBinding target;
        if (L.fader.Contains(where)) {
            target.target = master ? MidiTarget::MasterGain
                                   : MidiTarget::TrackGain;
            target.track = master ? kInvalidTrackId
                                  : (TrackId)fStrips[(size_t)i].trackId;
        } else {
            target.target = MidiTarget::TrackPan;
            target.track = (TrackId)fStrips[(size_t)i].trackId;
        }
        const MidiBinding* bound = FindMidiBinding(fMidiLearn, target);
        const bool armed = fLearnArmed && SameMidiTarget(fLearnTarget, target);
        const int pick = ShowMidiLearnMenu(ConvertToScreen(where),
                                           bound ? bound->cc : -1, armed);
        if (pick == 0) {
            BMessage m(kMsgMidiLearnArm);
            EncodeMidiTarget(m, target);
            SendIntent(m);
        } else if (pick == 1) {
            BMessage m(kMsgMidiLearnForget);
            EncodeMidiTarget(m, target);
            SendIntent(m);
        }
        return;
    }

    // A double-click on the fader or on the value readout types a dB value
    // (M3.4) instead of dragging.
    if (clicks >= 2 && (L.fader.Contains(where) || L.val.Contains(where))) {
        BeginLevelEntry(i);
        return;
    }

    if (L.fader.Contains(where)) {
        fDrag = Drag::Fader; fDragStrip = i;
        fFaderGrabY = where.y;
        fFaderOrig  = master ? fMasterGain : fStrips[(size_t)i].gain;
        if (!master) {
            BMessage t = MakeAutoTouchMessage((int64)fStrips[(size_t)i].trackId,
                kAutoTargetGain, -1, -1, true, fStrips[(size_t)i].gain);
            SendIntent(t);
        }
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;   // nothing moves until the pointer does (grab-relative)
    }
    if (master) return;
    MixerStripInfo& s = fStrips[i];
    if (L.pan.Contains(where) || L.panVal.Contains(where)) {
        if (clicks >= 2) {
            s.pan = 0.0f; ApplyStrip(i); Invalidate(); return;
        }
        fDrag = Drag::Pan; fDragStrip = i; fPanGrabY = where.y; fPanOrig = s.pan;
        BMessage t = MakeAutoTouchMessage((int64)s.trackId, kAutoTargetPan,
                                          -1, -1, true, s.pan);
        SendIntent(t);
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;
    }
    // The input trim and the per-send levels: the same vertical-drag gesture
    // as the pan knob.
    if (L.trimKnob.Contains(where) || L.trimVal.Contains(where)) {
        if (clicks >= 2) {
            s.trim = 1.0f; ApplyStrip(i); Invalidate(); return;
        }
        fDrag = Drag::Trim; fDragStrip = i; fTrimGrabY = where.y;
        fTrimOrig = s.trim;
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;
    }
    for (int k = 0; k < SendRows() && k < (int)s.sends.size(); k++) {
        if (!L.sendKnob[k].Contains(where)) continue;
        if (clicks >= 2) {
            s.sends[(size_t)k].level = 1.0f;
            PostSendLevel(i, k, 1.0f); Invalidate(); return;
        }
        fDrag = Drag::Send; fDragStrip = i; fSendIndex = k;
        fSendGrabY = where.y; fSendOrig = s.sends[(size_t)k].level;
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;
    }
    // The routing pair and the automation mode: the three buttons that used to
    // fall through to "select track" and do nothing (package 52).
    if (L.input.Contains(where)) {
        BMessage m(kMsgMixInput);
        m.AddInt64("track", (int64)s.trackId);
        const BPoint sp = ConvertToScreen(where);
        m.AddFloat("x", sp.x); m.AddFloat("y", sp.y);
        SendIntent(m);
        return;
    }
    if (L.out.Contains(where)) {
        BMessage m(kMsgMixOutput);
        m.AddInt64("track", (int64)s.trackId);
        const BPoint sp = ConvertToScreen(where);
        m.AddFloat("x", sp.x); m.AddFloat("y", sp.y);
        SendIntent(m);
        return;
    }
    if (L.autob.Contains(where)) {
        Post(kMsgMixAuto, s.trackId);
        return;
    }
    if (L.phase.Contains(where)) {
        s.phaseInvert = !s.phaseInvert; ApplyStrip(i); Invalidate(); return;
    }
    // The solo group cycles none -> 1 -> 2 -> 3 -> none. A click is the whole
    // gesture, so it is one undo step each time.
    if (L.sgroup.Contains(where)) {
        s.soloGroup = (s.soloGroup >= 3) ? 0 : s.soloGroup + 1;
        ApplyStrip(i);
        Invalidate();
        return;
    }
    if (L.mute.Contains(where)) { s.muted = !s.muted; ApplyStrip(i); Invalidate(); return; }
    if (L.solo.Contains(where)) { s.soloed = !s.soloed; ApplyStrip(i); Invalidate(); return; }
    if (L.arm.Contains(where))  { s.armed = !s.armed; Post(kMsgMixArm, s.trackId); Invalidate(); return; }
    if (L.mon.Contains(where))  { s.inputMonitor = !s.inputMonitor; Post(kMsgMixMon, s.trackId); Invalidate(); return; }
    if (L.fx.Contains(where)) {
        if (L.compact) {
            Post(s.fx.empty() ? kMsgMixFxAdd : kMsgMixFx, s.trackId);
            return;
        }
        const int nfx  = (int)s.fx.size();
        const int rows = FxRowsFor(s);
        for (int r = 0; r < rows; r++) {
            if (!FxRowRect(L, r).Contains(where)) continue;
            const bool overflow = nfx >= kMaxFxRows && r == kMaxFxRows - 1;
            const bool empty    = !overflow && r >= nfx;

            if (overflow) { Post(kMsgMixFx, s.trackId); return; }
            if (empty)    { Post(kMsgMixFxAdd, s.trackId); return; }

            if (BypassRect(L, r).Contains(where)) {
                // Toggle the snapshot so the dot responds now, and post the
                // intent. The main window runs the command and pushes the whole
                // strip state back, which is what the drawing ends up on.
                s.fx[(size_t)r].bypassed = !s.fx[(size_t)r].bypassed;
                BMessage m(kMsgMixFxBypass);
                m.AddInt64("track", (int64)s.trackId);
                m.AddInt32("fx", r);
                SendIntent(m);
                Invalidate();
                return;
            }

            // Anywhere else: a possible reorder drag. A click that never moves
            // opens the editor on that insert (see MouseUp).
            fDrag = Drag::FxSlot;
            fDragStrip = i;
            fDragFxFrom = fDragFxTo = r;
            fDragFxTrack = s.trackId;
            SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
            return;
        }
        return;
    }
    if (L.sends.Contains(where)) { Post(kMsgMixSends, s.trackId); return; }
    if (s.type == 1 && L.inst.Contains(where)) { Post(kMsgMixInst, s.trackId); return; }
    // Any other click on the strip selects the track (edit in the inspector).
    Post(kMsgMixSelect, s.trackId);
}

void MixerStripsView::UpdatePointer(BPoint where) {
    BCursorID cursor = B_CURSOR_ID_SYSTEM_DEFAULT;
    std::string help;
    const int i = StripAt(where);
    if (i >= 0) {
        const bool master = i == (int)fStrips.size();
        const StripLayout L = LayoutStrip(StripX(i), StripAreaHeight(), FxRows(),
                                          SendRows(), CompactLayout());
        if (L.fader.Contains(where)) {
            cursor = B_CURSOR_ID_RESIZE_NORTH_SOUTH;
            help = "Level: drag or wheel; Shift for fine adjustment; double-click to enter dB";
        } else if (L.val.Contains(where)) {
            help = "Double-click to enter the channel level in dB";
        } else if (L.lamp.Contains(where)) {
            help = "Reset the latched clip indicator";
        } else if (!master) {
            const MixerStripInfo& s = fStrips[(size_t)i];
            if (L.pan.Contains(where) || L.panVal.Contains(where)) {
                cursor = B_CURSOR_ID_RESIZE_NORTH_SOUTH;
                help = "Pan: drag or wheel; Shift for fine adjustment; double-click to center";
            } else if (L.trimKnob.Contains(where) || L.trimVal.Contains(where)) {
                cursor = B_CURSOR_ID_RESIZE_NORTH_SOUTH;
                help = "Input trim: drag or wheel; Shift for fine adjustment; double-click for 0 dB";
            } else if (L.input.Contains(where)) {
                help = "Input: " + (s.inputLabel.empty()
                                  ? std::string(s.hasInput ? "Routed" : "None") : s.inputLabel)
                     + "; click to choose a source";
            } else if (L.out.Contains(where)) {
                help = "Output: " + (s.outLabel.empty() || s.outLabel == "Mst"
                                   ? std::string("Master") : s.outLabel)
                     + "; click to choose a destination";
            } else if (L.fx.Contains(where)) {
                help = "Inserts: open the effects editor";
                if (!L.compact) {
                    const int slot = (int)((where.y - L.fx.top) / Themed(kFxRowH));
                    if (slot >= 0 && slot < (int)s.fx.size() && slot < kMaxFxRows - 1) {
                        help = s.fx[(size_t)slot].name + (BypassRect(L, slot).Contains(where)
                                  ? ": toggle bypass" : ": click to edit; drag to reorder");
                        if (!BypassRect(L, slot).Contains(where)) cursor = B_CURSOR_ID_GRAB;
                    } else if (slot >= (int)s.fx.size()) {
                        help = "Add an insert effect";
                    }
                }
            } else if (L.sends.Contains(where)) help = "Open aux sends and their destinations";
            else if (L.autob.Contains(where)) help = "Cycle the automation lane shown for this track";
            else if (s.type == 1 && L.inst.Contains(where)) help = "Open this track's instrument";
            else if (L.phase.Contains(where)) help = "Invert input polarity";
            else if (L.mon.Contains(where)) help = "Toggle live input monitoring";
            else if (L.arm.Contains(where)) help = "Toggle record-enable";
            else if (L.mute.Contains(where)) help = "Mute this channel (M)";
            else if (L.solo.Contains(where)) help = "Solo this channel (S)";
            else if (L.sgroup.Contains(where)) help = "Cycle solo group: none, 1, 2, 3";
            else if (L.name.Contains(where)) help = "Select " + s.name + " in the inspector";
            for (int k = 0; k < SendRows() && k < (int)s.sends.size(); k++) {
                if (!L.sendKnob[k].Contains(where)) continue;
                cursor = B_CURSOR_ID_RESIZE_NORTH_SOUTH;
                help = "Send to " + s.sends[(size_t)k].label
                     + ": drag or wheel; double-click for 0 dB";
            }
        }
    }
    if (fPointerCursor != (int)cursor) {
        const BCursor pointer(cursor);
        SetViewCursor(&pointer, true);
        fPointerCursor = (int)cursor;
    }
    if (help != fPointerHelp) {
        SetToolTip(help.empty() ? nullptr : help.c_str());
        fPointerHelp = std::move(help);
    }
}

void MixerStripsView::MouseMoved(BPoint where, uint32 transit, const BMessage*) {
    if (fDrag == Drag::None || fDragStrip < 0) {
        UpdatePointer(transit == B_EXITED_VIEW ? BPoint(-1, -1) : where);
        return;
    }
    const float x0 = StripX(fDragStrip);
    const float h  = StripAreaHeight();
    const bool master = (fDragStrip == (int)fStrips.size());
    const StripLayout L = LayoutStrip(x0, h, FxRows(), SendRows(), CompactLayout());
    // Shift is the fine rate on every gesture here (package 52): the effects
    // view's knobs have had it since M1.3, and a mixer whose trim jumped in
    // 1/50 steps while the plugin's knob next to it did not was the odd one out.
    const float fine = (modifiers() & B_SHIFT_KEY) != 0 ? 0.1f : 1.0f;

    if (fDrag == Drag::FxSlot) {
        if (fDragStrip >= (int)fStrips.size()) return;
        // Clamped to the real inserts, so dragging onto the empty or overflow
        // row lands at the end of the chain rather than past it.
        const int nfx = (int)fStrips[fDragStrip].fx.size();
        int to = (int)((where.y - L.fx.top) / Themed(kFxRowH));
        if (to < 0) to = 0;
        if (to > nfx - 1) to = nfx - 1;
        if (to != fDragFxTo) { fDragFxTo = to; Invalidate(); }
        return;
    }
    if (fDrag == Drag::Fader) {
        // Grab-relative (the effects view's rule): the travel moves by the
        // pointer's own delta, so a fader never jumps to wherever the click
        // landed -- and Shift gives a fine rate on the same gesture.
        const float fh = L.fader.Height();
        float delta = fh > 0 ? (fFaderGrabY - where.y) / fh : 0.0f;
        delta *= fine;
        float frac = GainToFaderFrac(fFaderOrig) + delta;
        if (frac < 0.0f) frac = 0.0f; if (frac > 1.0f) frac = 1.0f;
        const float gain = FaderFracToGain(frac);
        if (master) fMasterGain = gain;
        else {
            fStrips[fDragStrip].gain = gain;
            BMessage t = MakeAutoTouchMessage((int64)fStrips[fDragStrip].trackId,
                kAutoTargetGain, -1, -1, true, gain);
            SendIntent(t);
        }
    } else if (fDrag == Drag::Trim) {
        // The trim knob: the pan knob's gesture, mapped over the trim scale
        // (unity at 12 o'clock), so a long drag down is silence and up is headroom.
        const float knob = TrimToKnob(fTrimOrig)
                         + (fTrimGrabY - where.y) / Themed(100) * fine;
        fStrips[fDragStrip].trim = KnobToTrim(knob);
    } else if (fDrag == Drag::Send) {
        if (fDragStrip >= (int)fStrips.size() || fSendIndex < 0) return;
        MixerStripInfo& s = fStrips[fDragStrip];
        if (fSendIndex >= (int)s.sends.size()) return;
        float v = fSendOrig + (fSendGrabY - where.y) / Themed(100) * 1.5f * fine;
        if (v < 0.0f) v = 0.0f;
        if (v > 1.5f) v = 1.5f;
        s.sends[(size_t)fSendIndex].level = v;
        // The sends editor's own message: one path into the model, not two.
        PostSendLevel(fDragStrip, fSendIndex, v);
        Invalidate();
        return;   // no ApplyStrip: a send is not part of the strip's own state
    } else {   // Pan knob: vertical drag (up = right) relative to grab.
        float p = fPanOrig + (fPanGrabY - where.y) / Themed(100) * fine;
        if (p < -1) p = -1; if (p > 1) p = 1;
        fStrips[fDragStrip].pan = p;
        BMessage t = MakeAutoTouchMessage((int64)fStrips[fDragStrip].trackId,
            kAutoTargetPan, -1, -1, true, p);
        SendIntent(t);
    }
    ApplyStrip(fDragStrip);
    Invalidate();
}

void MixerStripsView::MouseUp(BPoint) {
    const Drag mode = fDrag;
    const int  strip = fDragStrip;
    // Complete a fader / pan touch before the drag state goes (package 62):
    // the main window closes the Touch session or holds the Latch value.
    if ((mode == Drag::Fader || mode == Drag::Pan)
        && strip >= 0 && strip < (int)fStrips.size()) {
        const MixerStripInfo& s = fStrips[(size_t)strip];
        BMessage t = MakeAutoTouchMessage((int64)s.trackId,
            mode == Drag::Fader ? kAutoTargetGain : kAutoTargetPan,
            -1, -1, false, mode == Drag::Fader ? s.gain : s.pan);
        SendIntent(t);
    }
    fDrag = Drag::None;
    fDragStrip = -1;
    fSendIndex = -1;
    if (mode == Drag::Trim || mode == Drag::Send) { Invalidate(); return; }
    if (mode == Drag::Fader || mode == Drag::Pan) { Invalidate(); return; }
    if (mode != Drag::FxSlot) return;

    const int from = fDragFxFrom, to = fDragFxTo;
    const uint64 track = fDragFxTrack;
    fDragFxFrom = fDragFxTo = -1;
    fDragFxTrack = 0;
    if (strip < 0 || strip >= (int)fStrips.size()) { Invalidate(); return; }
    const int nfx = (int)fStrips[strip].fx.size();
    if (from < 0 || from >= nfx) { Invalidate(); return; }

    if (to < 0 || to >= nfx || to == from) {
        // Never moved: a click opens the editor on the insert that was clicked.
        BMessage m(kMsgMixFx);
        m.AddInt64("track", (int64)track);
        m.AddInt32("slot", from);
        SendIntent(m);
        Invalidate();
        return;
    }
    // The move goes to the main window, which owns the descriptors: the mixer's
    // snapshot has labels, not a chain it could reorder and post back.
    BMessage m(kMsgMixFxMove);
    m.AddInt64("track", (int64)track);
    m.AddInt32("from", from);
    m.AddInt32("to", to);
    SendIntent(m);
    Invalidate();
}

// The keyboard (package 52). There was none at all: no focus, no KeyDown, so
// the only way to move a fader was the mouse. The current strip is what
// kMsgMixSelect already names, so the click and the keyboard agree about which
// strip is "here" -- and the master is the last position, not a special case.
void MixerStripsView::KeyDown(const char* bytes, int32 numBytes) {
    if (numBytes < 1) return;
    const unsigned char c = (unsigned char)bytes[0];
    const int count = (int)fStrips.size();
    const bool master = (fCurStrip == count);
    switch (c) {
        case B_LEFT_ARROW:
            SetCurrentStrip(fCurStrip - 1);
            if (fCurStrip < count) Post(kMsgMixSelect, fStrips[(size_t)fCurStrip].trackId);
            return;
        case B_RIGHT_ARROW:
            SetCurrentStrip(fCurStrip + 1);
            if (fCurStrip < count) Post(kMsgMixSelect, fStrips[(size_t)fCurStrip].trackId);
            return;
        case B_UP_ARROW:   NudgeStripGain(fCurStrip, +0.5f); return;
        case B_DOWN_ARROW: NudgeStripGain(fCurStrip, -0.5f); return;
        case B_ESCAPE: CancelLevelEntry(); return;
        case 'm': case 'M': {
            if (master) return;
            MixerStripInfo& s = fStrips[(size_t)fCurStrip];
            s.muted = !s.muted; ApplyStrip(fCurStrip); Invalidate();
            return;
        }
        case 's': case 'S': {
            if (master) return;
            MixerStripInfo& s = fStrips[(size_t)fCurStrip];
            s.soloed = !s.soloed; ApplyStrip(fCurStrip); Invalidate();
            return;
        }
        case 'r': case 'R': {
            if (master) return;
            MixerStripInfo& s = fStrips[(size_t)fCurStrip];
            s.armed = !s.armed; Post(kMsgMixArm, s.trackId); Invalidate();
            return;
        }
        default: break;
    }
    BView::KeyDown(bytes, numBytes);
}

// The wheel pans the rack sideways when it is wider than the view (M1.4), and
// adjusts the control under the pointer when there is one (package 52).
void MixerStripsView::MessageReceived(BMessage* msg) {
    if (msg->what == kMsgMidiLearnState) {
        bool armed = false;
        MidiBinding armedTarget;
        std::vector<MidiBinding> bindings;
        DecodeMidiLearnState(*msg, &armed, &armedTarget, &bindings);
        SetMidiLearnState(armed, armedTarget, bindings);
        return;
    }
    if (msg->what == kMsgMixPeaks) {
        std::map<uint64, std::pair<float, float>> peaks;
        int64 tid = 0; float pl = 0, pr = 0;
        for (int32 i = 0; msg->FindInt64("tid", i, &tid) == B_OK; i++) {
            pl = pr = 0.0f;
            msg->FindFloat("pl", i, &pl);
            msg->FindFloat("pr", i, &pr);
            peaks[(uint64)tid] = { pl, pr };
        }
        float ml = 0, mr = 0;
        msg->FindFloat("mpl", &ml);
        msg->FindFloat("mpr", &mr);
        // The master's RMS, for its own bar: absent (an older sender) means the
        // bar simply has no RMS line.
        const float mrl = MixerFloatOr(*msg, "mrl", 0, -1.0f);
        const float mrr = MixerFloatOr(*msg, "mrr", 0, -1.0f);
        SetPeaks(peaks, ml, mr, mrl, mrr);
        return;
    }
    if (msg->what == kMsgMixStrips) {
        if (fDrag != Drag::None) return;  // don't retag an old active gesture
        int64 generation = 0;
        if (msg->FindInt64("ui_project", &generation) == B_OK)
            SetProjectGeneration(generation);
        std::vector<MixerStripInfo> strips;
        int64 tid = 0;
        // The insert chains and the sends arrive as one flat run each across
        // all strips, sliced by each strip's own count -- a BMessage has no
        // per-strip array to put them in.
        int32 fxIdx = 0, sendIdx = 0;
        for (int32 i = 0; msg->FindInt64("tid", i, &tid) == B_OK; i++) {
            MixerStripInfo s{};
            s.trackId = (uint64)tid;
            const char* nm = nullptr; msg->FindString("nm", i, &nm);
            s.name = nm ? nm : "";
            s.gain = MixerFloatOr(*msg, "g", i, 1.0f);
            msg->FindFloat("p", i, &s.pan);
            msg->FindBool("mu", i, &s.muted);
            msg->FindBool("so", i, &s.soloed);
            msg->FindBool("ar", i, &s.armed);
            msg->FindBool("mo", i, &s.inputMonitor);
            msg->FindInt32("ci", i, &s.colorIndex);
            msg->FindInt32("ty", i, &s.type);
            int32 v = 0;
            msg->FindInt32("fx", i, &v);
            for (int32 k = 0; k < v; k++, fxIdx++) {
                MixerInsertInfo ins;
                const char* fn = nullptr;
                msg->FindString("fxn", fxIdx, &fn);
                ins.name = fn ? fn : "";
                bool fb = false;
                msg->FindBool("fxb", fxIdx, &fb);
                ins.bypassed = fb;
                s.fx.push_back(std::move(ins));
            }
            v = 0;
            msg->FindInt32("sn", i, &v);
            for (int32 k = 0; k < v; k++, sendIdx++) {
                MixerSendInfo si;
                const char* sl = nullptr;
                msg->FindString("sdn", sendIdx, &sl);
                si.label = sl ? sl : "";
                si.level = MixerFloatOr(*msg, "slv", sendIdx, 1.0f);
                s.sends.push_back(std::move(si));
            }
            // The strip extras (M3.4); an older message without them leaves the
            // defaults, which are the model's own defaults.
            s.trim = MixerFloatOr(*msg, "tr", i, 1.0f);
            msg->FindBool("ph", i, &s.phaseInvert);
            msg->FindInt32("sg", i, &s.soloGroup);
            msg->FindBool("hi", i, &s.hasInput);
            const char* il = nullptr; msg->FindString("il", i, &il);
            s.inputLabel = il ? il : "";
            const char* ol = nullptr; msg->FindString("ol", i, &ol);
            s.outLabel = ol ? ol : "Mst";
            msg->FindInt32("am", i, &s.autoMode);   // the Auto lamp
            strips.push_back(std::move(s));
        }
        const float mg = MixerFloatOr(*msg, "mg", 0, 1.0f);
        SetStrips(std::move(strips), mg);
        return;
    }

    if (msg->what == kMsgMixLevelCommit) {   // the inline dB field's Enter
        CommitLevelEntry();
        return;
    }
    if (msg->what == B_MOUSE_WHEEL_CHANGED) {
        float dy = 0.0f, dx = 0.0f;
        msg->FindFloat("be:wheel_delta_y", &dy);
        msg->FindFloat("be:wheel_delta_x", &dx);
        const float move = (dx != 0.0f ? dx : dy);
        // The wheel message carries no position; ask for the pointer, as the
        // effects view does for the same reason. Never mid-drag: a wheel turned
        // during a fader gesture would move the value the gesture is holding.
        if (fDrag == Drag::None) {
            BPoint pt;
            uint32 buttons = 0;
            GetMouse(&pt, &buttons, false);
            if (WheelAdjust(pt, move)) return;
        }
        SetScrollX(fScrollX + move * Themed(40), true);
        return;
    }
    BView::MessageReceived(msg);
}

// --- window ---------------------------------------------------------------

MixerWindow::MixerWindow(BRect frame, std::vector<MixerStripInfo> strips,
                         float masterGain, BMessenger apply, int64 projectGeneration)
    : BWindow(frame, "Mixer", B_TITLED_WINDOW,
              B_NOT_MINIMIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS),
      fApply(apply) {
    const BRect screen = BScreen(this).Frame();
    SetSizeLimits(std::min(Themed(280), screen.Width() - Themed(24)), 100000,
                  std::min(Themed(320), screen.Height() - Themed(40)), 100000);
    fView = new MixerStripsView(Bounds(), std::move(strips), masterGain, apply);
    fView->SetProjectGeneration(projectGeneration);
    AddChild(fView);
    // A floating console opens with its detailed inserts and sends visible;
    // the dock uses the same view at a smaller, folded section height.
    ResizeTo(std::max(Bounds().Width(), fView->MinSize().Width()),
             std::max(Bounds().Height(), Themed(520)));
    FitToScreen();
}

// The frame the caller passes is a guess (a strip count times a strip width).
// Clamp it to the screen: a mixer wider than the display used to put the master
// fader and meter off-window with nothing saying so, and a taller-than-screen
// one put the M/S/G row and the name bars below the bezel. The rack scrolls
// horizontally and the master is pinned, so a narrower window is still usable.
void MixerWindow::FitToScreen() {
    const BRect sf = BScreen(this).Frame();
    float w = Bounds().Width(), h = Bounds().Height();
    const float maxW = std::max(Themed(240), sf.Width() - Themed(24));
    const float maxH = std::max(Themed(200), sf.Height() - Themed(40));
    if (w > maxW) w = maxW;
    if (h > maxH) h = maxH;
    if (w != Bounds().Width() || h != Bounds().Height())
        ResizeTo(w, h);
    // Keep it on screen even when the caller's origin was already near an edge.
    BRect f = Frame();
    if (f.right > sf.right - Themed(4)) f.OffsetTo(sf.right - Themed(4) - f.Width(), f.top);
    if (f.bottom > sf.bottom - Themed(4)) f.OffsetTo(f.left, sf.bottom - Themed(4) - f.Height());
    if (f.left < sf.left + Themed(4)) f.OffsetTo(sf.left + Themed(4), f.top);
    if (f.top < sf.top + Themed(4)) f.OffsetTo(f.left, sf.top + Themed(4));
    MoveTo(f.left, f.top);
}

void MixerWindow::DispatchMessage(BMessage* m, BHandler* h) {
    if (ForwardUndoRedo(m, fApply)) return;          // Cmd-Z from a child window
    if (ForwardSpaceToTransport(m, fApply)) return;
    BWindow::DispatchMessage(m, h);
}

void MixerWindow::MessageReceived(BMessage* msg) {
    if (msg->what == kMsgMixerActivate) {   // already open: come to the front
        Activate(true);
        SetWorkspaces(B_CURRENT_WORKSPACE);
        return;
    }
    if (msg->what == kMsgMixPeaks || msg->what == kMsgMixStrips
        || msg->what == kMsgMidiLearnState) {
        fView->MessageReceived(msg);
        return;
    }
    BWindow::MessageReceived(msg);
}

} // namespace daw
