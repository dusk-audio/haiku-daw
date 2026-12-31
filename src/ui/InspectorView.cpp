#include "InspectorView.h"

#include "UiMetrics.h"
#include "Widgets.h"
#include "MidiLearnUi.h"
#include "EffectsWindow.h"
#include "MixerWindow.h"   // kMsgMixFxAdd (the docked plugin page, T2)
#include "PluginBrowser.h"
#ifdef DAW_HAVE_LV2
#include "Lv2UiWindow.h"
#include "../plugin/Lv2Host.h"   // InsertAvailable's lookup (LV2 builds only)
#endif
#include "SendsWindow.h"
#include "InstrumentWindow.h"
#include "MainWindow.h"      // AutoWriteActive (the drag suppression rule)
#include "../model/Commands.h"
#include "../plugin/PluginHost.h"   // "is this insert loadable?" for the badge
#include "TrackInputs.h"   // the shared input-choice list (header + inspector)

#include <PopUpMenu.h>
#include <MenuItem.h>
#include <Region.h>
#include <ScrollBar.h>
#include <Window.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

namespace daw {

InspectorView::InspectorView(BRect frame, Project* project, CommandStack* stack)
    : BView(frame, "inspector", B_FOLLOW_LEFT | B_FOLLOW_TOP_BOTTOM,
            // Full update on resize: the bottom rows are anchored to the
            // bottom edge, so a pane resize moves everything below the pan
            // knob, not just the strip it exposes.
            B_WILL_DRAW | B_FRAME_EVENTS | B_SUPPORTS_LAYOUT
                | B_FULL_UPDATE_ON_RESIZE),
      fProject(project), fStack(stack) {
    // A real native scrollbar controls only the signal-flow rack. The channel
    // controls stay pinned, so an editor dock or a long insert chain cannot
    // push the fader through the record/mute rows.
    fSignalBar = new MixerScrollBar("inspector-signal-scroll", B_VERTICAL,
                                   0.0f, 0.0f,
                                   [this](float v) { SetSignalScroll(v); });
    fSignalBar->SetResizingMode(B_FOLLOW_NONE);
    AddChild(fSignalBar);
    ApplyTheme();
}

void InspectorView::ApplyTheme() {
    SetViewColor(ColHeader());
    SetLowColor(ColHeader());
    const BFont font = ThemeFont();
    SetFont(&font);
    if (fSignalBar) {
        fSignalBar->SetViewColor(ColHeader());
        fSignalBar->SetLowColor(ColHeader());
        fSignalBar->Invalidate();
    }
    Layout();
    Invalidate();
}

void InspectorView::SetTrack(TrackId id) {
    if (id != fTrack) {
        // A selection change finishes an in-flight level edit against its
        // original track. Insert drags are cancelled instead of opening an
        // editor unexpectedly while the selection is moving.
        if (fDrag == Drag::Fader || fDrag == Drag::Pan)
            MouseUp(BPoint());
        fDrag = Drag::None;
        fDragTrack = fDragFxTrack = kInvalidTrackId;
        fDragFxFrom = fDragFxTo = -1;
        fTrack = id;
        fSignalScroll = 0.0f;
        fPeakL = fPeakR = 0.0f;
        fHoldL.Reset(); fHoldR.Reset();
        fClipL.Reset(); fClipR.Reset();
        Layout();
    }
    Invalidate();
}

BSize InspectorView::MinSize() {
    return BSize(Themed(168.0f), Themed(264.0f));
}

void InspectorView::SetMidiLearnArmed(bool armed, const MidiBinding& target) {
    if (fLearnArmed == armed
        && (!armed || SameMidiTarget(fLearnTarget, target))) return;
    fLearnArmed = armed;
    fLearnTarget = target;
    Invalidate();
}

void InspectorView::OpenMidiLearnMenu(const MidiBinding& target,
                                      BPoint screenAt) {
    const MidiBinding* bound = fProject ? FindMidiBinding(fProject->midiLearn, target)
                                        : nullptr;
    const bool armed = fLearnArmed && SameMidiTarget(fLearnTarget, target);
    const int pick = ShowMidiLearnMenu(screenAt, bound ? bound->cc : -1, armed);
    if (pick < 0 || Window() == nullptr) return;
    BMessage m(pick == 0 ? kMsgMidiLearnArm : kMsgMidiLearnForget);
    EncodeMidiTarget(m, target);
    Window()->PostMessage(&m);
}

void InspectorView::FrameResized(float width, float height) {
    BView::FrameResized(width, height);
    Layout();
    Invalidate();
}

void InspectorView::SetSignalScroll(float offset) {
    offset = std::max(0.0f, std::min(offset, fSignalRange));
    if (offset == fSignalScroll) return;
    fSignalScroll = offset;
    Invalidate(fSignalViewport);
}

bool InspectorView::SignalHit(BRect rect, BPoint where) const {
    return rect.IsValid() && fSignalViewport.Contains(where)
        && rect.Contains(where);
}

const Track* InspectorView::CurrentTrack() const {
    return fProject ? fProject->FindTrack(fTrack) : nullptr;
}
Track* InspectorView::CurrentTrackMut() const {
    return fProject ? fProject->FindTrack(fTrack) : nullptr;
}

void InspectorView::Refresh() {
    Invalidate();
    if (BWindow* w = Window()) w->PostMessage(kMsgUiRefresh);
}

// Same, plus the engine. An insert edit made HERE runs its command directly, so
// nothing else pushes it into a running engine -- kMsgUiRefresh is a repaint.
// Without this, adding, reordering or bypassing an insert from the strip changes
// the model and the drawing while the audio carries on unaltered.
void InspectorView::RefreshFx() {
    Refresh();
    if (BWindow* w = Window()) w->PostMessage(kMsgFxChanged);
}


// Can this insert actually load right now? Built-ins are compiled in; an
// add-on resolves by its registered id; an LV2 by the scan's plugin list (and
// never in a build without LV2). A chain carrying a plugin that is not
// installed instantiates nothing, and without this the row looked ordinary --
// silence with no explanation.
static bool InsertAvailable(const EffectDesc& d) {
    if (d.type == EffectType::Plugin) {
        for (const PluginInfo& p : PluginHost::Instance().Plugins())
            if (p.name == d.pluginName) return true;
        return false;
    }
    if (d.type == EffectType::Lv2) {
#ifdef DAW_HAVE_LV2
        return Lv2Host::Instance().Find(d.pluginName) != nullptr;
#else
        return false;
#endif
    }
    return true;
}

// Insert rows share their geometry with their drag and bypass targets. Their
// height accommodates a scaled native font, including the empty/add row.
static constexpr float  kFxRowH = 23.0f;
static constexpr size_t kMaxFxRows = 6;
static constexpr float  kFxDotW = 16.0f;

BRect InspectorView::FxRowRect(int i) const {
    if (i < 0 || i >= fFxRows) return BRect();
    const float top = fFxSlotsR.top + i * Themed(kFxRowH);
    return BRect(fFxSlotsR.left, top, fFxSlotsR.right,
                 top + Themed(kFxRowH - 2.0f));
}

void InspectorView::Layout() {
    const BRect b = Bounds();
    const float pad = Themed(12.0f), gap = Themed(6.0f);
    const float left = b.left + pad, right = b.right - pad;
    const float half = (right - left - gap) * 0.5f;
    const float row = Themed(23.0f);
    fHeaderR = BRect(b.left, b.top, b.right, b.top + Themed(58.0f));

    // Footer is pinned and measured from the bottom, including the space for
    // the fader cap and its numeric readout above Record/Monitor.
    const float muteTop = b.bottom - Themed(8.0f) - row;
    const float armTop = muteTop - gap - row;
    fMuteR = BRect(left, muteTop, left + half, muteTop + row);
    fSoloR = BRect(left + half + gap, muteTop, right, muteTop + row);
    fArmR = BRect(left, armTop, left + half, armTop + row);
    fMonR = BRect(left + half + gap, armTop, right, armTop + row);
    fGainValueR = BRect(left, armTop - Themed(24.0f), right,
                       armTop - Themed(5.0f));
    const float faderBottom = fGainValueR.top - Themed(9.0f);

    // Leave at least one rack row visible in a short arrangement pane. The
    // minimum size guarantees a usable fader; tall panes devote the additional
    // space to routing and inserts rather than stretching the switches.
    const bool compact = b.Height() < Themed(340.0f);
    const float channelTop = std::max(fHeaderR.bottom + Themed(59.0f),
        faderBottom - Themed(compact ? 92.0f : 145.0f));
    fChannelR = BRect(b.left, channelTop, b.right, fGainValueR.bottom);
    fSignalViewport = BRect(left, fHeaderR.bottom + Themed(7.0f), right,
                             channelTop - Themed(8.0f));
    const float channelCx = (left + right) * 0.5f;
    fPanR = BRect(left + Themed(18.0f), channelTop + Themed(7.0f),
                  left + Themed(56.0f), channelTop + Themed(45.0f));
    if (compact)
        fPanR = BRect(left + Themed(3.0f), channelTop + Themed(19.0f),
                      left + Themed(35.0f), channelTop + Themed(51.0f));
    const float faderTop = compact ? channelTop + Themed(10.0f)
                                   : fPanR.bottom + Themed(14.0f);
    const float faderCx = compact ? channelCx + Themed(20.0f)
                                  : channelCx - Themed(19.0f);
    fFaderR = BRect(faderCx - Themed(17.0f), faderTop,
                    faderCx + Themed(17.0f), faderBottom);
    fLampR = BRect(fFaderR.right + Themed(12.0f), faderTop,
                   fFaderR.right + Themed(33.0f), faderTop + Themed(7.0f));
    const float meterTop = fLampR.bottom + Themed(3.0f);
    fMeterLR = BRect(fLampR.left, meterTop,
                     fLampR.left + Themed(9.0f), faderBottom);
    fMeterRR = BRect(fLampR.right - Themed(9.0f), meterTop,
                     fLampR.right, faderBottom);
    fMeterR = BRect(fLampR.left, faderTop, fLampR.right, faderBottom);

    const Track* t = CurrentTrack();
    const size_t nfx = t ? t->fx.size() : 0;
    fFxRows = (int)std::min(nfx + 1, kMaxFxRows);
    const bool midi = t && t->type == TrackType::Midi;
    const float titleH = Themed(18.0f), sectionGap = Themed(9.0f);
    // Measure once to decide whether to reserve the native scroll rail.
    // Five sections carry a title with an instrument (four without), and the
    // Group row below Output shares its gap without one of its own.
    const float contentH = titleH * (midi ? 5 : 4)
        + row * (midi ? 7 : 6) + Themed(kFxRowH) * fFxRows
        + sectionGap * (midi ? 7 : 6) + gap;
    fSignalRange = std::max(0.0f, contentH - fSignalViewport.Height());
    fSignalScroll = std::max(0.0f, std::min(fSignalScroll, fSignalRange));
    const bool scrolling = t && fSignalRange > 0.0f;
    const float barW = Themed(14.0f);
    const float fieldRight = scrolling ? right - barW - Themed(5.0f) : right;
    fSignalViewport.right = fieldRight;

    float y = fSignalViewport.top - fSignalScroll;
    auto title = [&](BRect& r) {
        r = BRect(left, y, fieldRight, y + titleH);
        y += titleH;
    };
    auto field = [&](BRect& r) {
        r = BRect(left, y, fieldRight, y + row);
        y += row + sectionGap;
    };
    title(fInputTitleR); field(fInputR);
    if (midi) { title(fInstTitleR); field(fInstR); }
    else { fInstR = BRect(); fInstTitleR = BRect(); }
    title(fFxTitleR);
    fFxSlotsR = BRect(left, y, fieldRight, y + Themed(kFxRowH) * fFxRows);
    y = fFxSlotsR.bottom + sectionGap;
    title(fSendsTitleR); field(fSendsR);
    title(fOutputTitleR); field(fOutR);
    // A group belongs to output control, rather than a seventh section.
    fGroupR = BRect(left, y - sectionGap + gap, fieldRight,
                    y - sectionGap + gap + row);
    y = fGroupR.bottom + sectionGap;
    title(fAutoTitleR); field(fAutoModeR); field(fAutoR);

    if (fSignalBar) {
        const BRect rail(right - barW, fSignalViewport.top, right,
                          fSignalViewport.bottom);
        if (fSignalBar->Frame() != rail) {
            fSignalBar->MoveTo(rail.LeftTop());
            fSignalBar->ResizeTo(rail.Width(), rail.Height());
        }
        fSignalBar->SetRange(0.0f, fSignalRange);
        fSignalBar->SetProportion(contentH > 0.0f
            ? std::min(1.0f, fSignalViewport.Height() / contentH) : 1.0f);
        fSignalBar->SetSteps(row, std::max(row, fSignalViewport.Height() - row));
        fSignalBar->SetValue(fSignalScroll);
        if (scrolling && fSignalBar->IsHidden()) fSignalBar->Show();
        else if (!scrolling && !fSignalBar->IsHidden()) fSignalBar->Hide();
    }
}

// The selected track's output peaks, with the holds and the lamp latches moved
// on every tick (the master meter's own two state machines).
void InspectorView::SetMeter(float l, float r) {
    fPeakL = l; fPeakR = r;
    const int64_t now = system_time();
    fHoldL.Update(LinToFrac(l), now);
    fHoldR.Update(LinToFrac(r), now);
    fClipL.Latch(ReachesClipLevel(l));
    fClipR.Latch(ReachesClipLevel(r));
    Invalidate(fMeterR);
    Invalidate(fLampR);
}

// Draw every string against its actual hit rectangle. Button labels and track
// names may come from the project, so even a very long routing name must stay
// inside the inspector's column.
static void InspectorText(BView* view, BRect rect, const char* text,
                          rgb_color color, bool centered = false) {
    if (!rect.IsValid()) return;
    BString label(text);
    view->TruncateString(&label, B_TRUNCATE_END,
                         std::max(0.0f, rect.Width() - Themed(4.0f)));
    font_height fh;
    view->GetFontHeight(&fh);
    const float x = centered
        ? (rect.left + rect.right - view->StringWidth(label.String())) * 0.5f
        : rect.left;
    const float y = (rect.top + rect.bottom + fh.ascent - fh.descent) * 0.5f;
    view->SetHighColor(color);
    view->DrawString(label.String(), BPoint(x, y));
}

static void InspectorField(BView* view, BRect rect, const char* text,
                           bool active = false, rgb_color accent = ColAccent()) {
    if (!rect.IsValid()) return;
    BString label(text);
    view->TruncateString(&label, B_TRUNCATE_END,
                         std::max(0.0f, rect.Width() - Themed(12.0f)));
    DrawButton(view, rect, label.String(), active, accent);
}

static void InspectorSection(BView* view, BRect rect, const char* text) {
    if (!rect.IsValid()) return;
    BFont small = ThemeFontSmall();
    view->SetFont(&small);
    InspectorText(view, rect, text, ColTextDim());
    const float start = rect.left + view->StringWidth(text) + Themed(8.0f);
    if (start < rect.right) {
        view->SetHighColor(ColGrid());
        const float y = (rect.top + rect.bottom) * 0.5f;
        view->StrokeLine(BPoint(start, y), BPoint(rect.right, y));
    }
    const BFont font = ThemeFont();
    view->SetFont(&font);
}

void InspectorView::Draw(BRect) {
    Layout();
    const BRect b = Bounds();
    const BFont font = ThemeFont();
    SetFont(&font);
    SetHighColor(ColHeader());
    FillRect(b);
    SetHighColor(ColGrid());
    StrokeLine(BPoint(b.right, b.top), BPoint(b.right, b.bottom));

    const float pad = Themed(12.0f);
    const Track* t = CurrentTrack();
    BFont small = ThemeFontSmall();
    SetFont(&small);
    InspectorText(this, BRect(pad, Themed(6.0f), b.right - pad, Themed(21.0f)),
                  "Inspector", ColTextDim());
    if (!t) {
        SetFont(&font);
        InspectorText(this, BRect(pad, Themed(31.0f), b.right - pad, Themed(52.0f)),
                      "No track selected", ColText());
        SetFont(&small);
        InspectorText(this, BRect(pad, Themed(64.0f), b.right - pad, Themed(86.0f)),
                      "Select a track to edit it.", ColTextDim());
        return;
    }
    const bool midi = t->type == TrackType::Midi;
    const rgb_color accent = midi ? ColMidiAccent() : ColAudioAccent();
    SetHighColor(TrackColor(t->colorIndex));
    FillRect(BRect(b.left, b.top, b.right, b.top + Themed(3.0f)));
    const BFont bold = ThemeFontBold();
    SetFont(&bold);
    InspectorText(this, BRect(pad, Themed(22.0f), b.right - pad, Themed(39.0f)),
                  t->name.c_str(), ColText());
    SetFont(&small);
    const char* type = midi ? "MIDI / instrument"
        : t->type == TrackType::Bus ? "Bus / stereo"
        : t->channels == TrackChannels::Mono ? "Audio / mono" : "Audio / stereo";
    InspectorText(this, BRect(pad, Themed(39.0f), b.right - pad, Themed(55.0f)),
                  type, ColTextDim());
    SetFont(&font);

    // Clip the complete upper rack, including text and insert drop targets.
    // Hit-testing uses this same viewport, so a scrolled row can never receive
    // the footer's click even though its content rectangle extends behind it.
    PushState();
    BRegion rackClip;
    rackClip.Set(fSignalViewport);
    ConstrainClippingRegion(&rackClip);
    InspectorSection(this, fInputTitleR, "Input");
    InspectorSection(this, fInstTitleR, "Instrument");
    InspectorSection(this, fFxTitleR, "Inserts");
    InspectorSection(this, fSendsTitleR, "Sends");
    InspectorSection(this, fOutputTitleR, "Output");
    InspectorSection(this, fAutoTitleR, "Automation");

    std::string input = InputShortLabel(t->input);
    if (input.empty()) input = "Select input";
    InspectorField(this, fInputR, input.c_str(),
                   t->input.kind != InputSource::kNone, ColMon());
    if (midi) InspectorField(this, fInstR, "Edit instrument", true, ColMidiAccent());
    char sb[40];
    if (t->sends.empty()) std::snprintf(sb, sizeof(sb), "Add / edit sends");
    else std::snprintf(sb, sizeof(sb), "%zu sends / edit", t->sends.size());
    InspectorField(this, fSendsR, sb, !t->sends.empty(), accent);
    const Track* output = fProject->FindTrack(t->output);
    const char* outputName = t->output == kInvalidTrackId ? "Master"
        : output ? output->name.c_str() : "Missing bus";
    InspectorField(this, fOutR, outputName, false);
    char gb[32];
    if (t->muteGroup > 0) std::snprintf(gb, sizeof(gb), "Mute group: %d", t->muteGroup);
    else std::snprintf(gb, sizeof(gb), "Mute group: None");
    InspectorField(this, fGroupR, gb, t->muteGroup > 0, accent);
    char mb[40];
    std::snprintf(mb, sizeof(mb), "Automation: %s", AutoModeName(t->autoMode));
    InspectorField(this, fAutoModeR, mb, t->autoMode != AutoMode::Read, accent);
    InspectorField(this, fAutoR, "Cycle visible lane");

    const size_t nfx = t->fx.size();
    for (int i = 0; i < fFxRows; i++) {
        const BRect r = FxRowRect(i);
        if (!r.IsValid() || !r.Intersects(fSignalViewport)) continue;
        const bool overflow = nfx >= kMaxFxRows && i == (int)kMaxFxRows - 1;
        const bool empty = !overflow && (size_t)i >= nfx;
        SetHighColor(ColHeaderHi()); FillRect(r);
        SetHighColor(ColGrid()); StrokeRect(r);
        BRect text = r.InsetByCopy(Themed(6.0f), 0.0f);
        if (overflow) {
            char ob[40];
            std::snprintf(ob, sizeof(ob), "+%zu more / open chain",
                          nfx - (kMaxFxRows - 1));
            InspectorText(this, text, ob, ColTextDim());
        } else if (empty) {
            InspectorText(this, text, "+ Add effect", ColTextDim());
        } else {
            const EffectDesc& d = t->fx[(size_t)i];
            std::string name = EffectDisplayName(d);
            if (!InsertAvailable(d)) name += " (missing)";
            text.right = r.right - Themed(kFxDotW + 4.0f);
            InspectorText(this, text, name.c_str(),
                          d.bypassed ? ColTextDim() : ColText());
            BRect dot(r.right - Themed(kFxDotW - 1.0f), r.top + Themed(6.0f),
                      r.right - Themed(5.0f), r.bottom - Themed(6.0f));
            SetHighColor(d.bypassed ? ColTextDim() : accent);
            if (d.bypassed) StrokeEllipse(dot);
            else FillEllipse(dot);
        }
    }
    if (fDrag == Drag::FxSlot && fDragFxTo >= 0 && fDragFxTo < fFxRows) {
        const BRect r = FxRowRect(fDragFxTo);
        if (r.IsValid()) {
            SetHighColor(accent);
            StrokeRect(r);
            StrokeRect(r.InsetByCopy(Themed(1.0f), Themed(1.0f)));
        }
    }
    PopState();

    // The channel block remains visible independently of signal-rack scroll.
    SetHighColor(ColChrome()); FillRect(fChannelR);
    SetHighColor(ColGrid());
    StrokeLine(fChannelR.LeftTop(), fChannelR.RightTop());
    const bool compact = b.Height() < Themed(340.0f);
    char pan[24];
    const float p = std::max(-1.0f, std::min(t->pan, 1.0f));
    if (std::fabs(p) < 0.005f) std::snprintf(pan, sizeof(pan), "Center");
    else std::snprintf(pan, sizeof(pan), "%s %.0f%%",
                       p < 0.0f ? "L" : "R", std::fabs(p) * 100.0f);
    DrawKnob(this, fPanR, p, accent);
    if (compact) {
        SetFont(&small);
        InspectorText(this, BRect(pad, fChannelR.top, fPanR.right + Themed(7.0f),
                                  fPanR.top), "Pan", ColTextDim(), true);
        InspectorText(this, BRect(pad, fPanR.bottom + Themed(3.0f),
                                  fPanR.right + Themed(7.0f), fPanR.bottom + Themed(21.0f)),
                      pan, ColText(), true);
    } else {
        InspectorText(this, BRect(fPanR.right + Themed(16.0f), fPanR.top,
                                  b.right - pad, fPanR.top + Themed(18.0f)),
                      "Pan", ColTextDim());
        SetFont(&bold);
        InspectorText(this, BRect(fPanR.right + Themed(16.0f),
                                  fPanR.top + Themed(18.0f), b.right - pad, fPanR.bottom),
                      pan, ColText());
    }
    SetFont(&font);
    if (fFaderR.IsValid())
        DrawFader(this, fFaderR, GainToFaderFrac(t->gain), FaderUnityFrac());
    if (fMeterLR.IsValid()) DrawMeterBar(this, fMeterLR, fPeakL, false, -1.0f, fHoldL.Frac());
    if (fMeterRR.IsValid()) DrawMeterBar(this, fMeterRR, fPeakR, false, -1.0f, fHoldR.Frac());
    DrawClipLamp(this, fLampR, fClipL.Clipped() || fClipR.Clipped());
    // MIDI-learn badges and the armed highlight (spec 63). The bindings are
    // the project's own, so this view needs no pushed copy -- only the armed
    // target (SetMidiLearnArmed) comes from the window.
    {
        MidiBinding gainTarget;
        gainTarget.target = MidiTarget::TrackGain;
        gainTarget.track = t->id;
        MidiBinding panTarget;
        panTarget.target = MidiTarget::TrackPan;
        panTarget.track = t->id;
        const MidiBinding* gainBind =
            FindMidiBinding(fProject->midiLearn, gainTarget);
        const MidiBinding* panBind =
            FindMidiBinding(fProject->midiLearn, panTarget);
        const bool gainArmed = fLearnArmed
            && SameMidiTarget(fLearnTarget, gainTarget);
        const bool panArmed = fLearnArmed
            && SameMidiTarget(fLearnTarget, panTarget);
        if (gainBind || gainArmed) {
            const BRect br(b.right - pad - MidiLearnBadgeWidth(),
                           fGainValueR.top, b.right - pad,
                           fGainValueR.top + MidiLearnBadgeHeight());
            const std::string label =
                MidiLearnBadgeText(gainBind, gainArmed);
            DrawMidiLearnBadge(this, br, label.c_str(), gainArmed);
        }
        if (panBind || panArmed) {
            const float top = fPanR.top + (compact ? 0.0f : Themed(18.0f));
            const BRect br(b.right - pad - MidiLearnBadgeWidth(), top,
                           b.right - pad, top + MidiLearnBadgeHeight());
            const std::string label =
                MidiLearnBadgeText(panBind, panArmed);
            DrawMidiLearnBadge(this, br, label.c_str(), panArmed);
        }
        if (gainArmed && fFaderR.IsValid()) {
            SetHighColor(ColAccent());
            StrokeRect(fFaderR.InsetByCopy(-Themed(2.0f), -Themed(2.0f)));
        }
        if (panArmed) {
            SetHighColor(ColAccent());
            StrokeRect(fPanR.InsetByCopy(-Themed(2.0f), -Themed(2.0f)));
        }
    }
    char db[24];
    if (!(t->gain > 0.0f)) std::snprintf(db, sizeof(db), "-inf dB");
    else std::snprintf(db, sizeof(db), "%+.1f dB", 20.0f * std::log10(t->gain));
    InspectorText(this, fGainValueR, db, ColText(), true);
    InspectorField(this, fArmR, "Record", t->armed, ColRec());
    InspectorField(this, fMonR, "Monitor", t->inputMonitor, ColMon());
    InspectorField(this, fMuteR, "Mute", t->muted, ColMute());
    InspectorField(this, fSoloR, "Solo", t->soloed, ColSolo());
}

void InspectorView::MouseDown(BPoint where) {
    Layout();
    Track* t = CurrentTrackMut();
    if (!t) return;
    const TrackId id = t->id;

    if (fMuteR.Contains(where)) {
        fStack->Execute(std::make_unique<SetTrackMuteCommand>(id, !t->muted), *fProject);
        Refresh(); return;
    }
    if (fSoloR.Contains(where)) {
        fStack->Execute(std::make_unique<SetTrackSoloCommand>(id, !t->soloed), *fProject);
        Refresh(); return;
    }
    if (fArmR.Contains(where)) {
        t->armed = !t->armed;               // transient state, not undoable
        Refresh();
        if (BWindow* w = Window()) w->PostMessage(kMsgMonitorRefresh);
        return;
    }
    if (fMonR.Contains(where)) {
        t->inputMonitor = !t->inputMonitor;   // per-track; hear input w/o arming
        Refresh();
        if (BWindow* w = Window()) w->PostMessage(kMsgMonitorRefresh);
        return;
    }
    if (SignalHit(fInputR, where)) {
        PickInput(id, ConvertToScreen(where));
        return;
    }
    if (SignalHit(fOutR, where)) {
        PickOutput(id, ConvertToScreen(where));
        return;
    }
    if (SignalHit(fGroupR, where)) {
        BPopUpMenu* menu = new BPopUpMenu("group", false, false);
        BMenuItem* none = new ThemedMenuItem("None", NULL);
        none->SetMarked(t->muteGroup == 0);
        menu->AddItem(none);
        for (int g = 1; g <= 4; g++) {       // same four the timeline offers
            char lb[16];
            std::snprintf(lb, sizeof(lb), "Group %d", g);
            BMenuItem* gi = new ThemedMenuItem(lb, NULL);
            gi->SetMarked(t->muteGroup == g);
            menu->AddItem(gi);
        }
        BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
        const int32 pick = sel ? menu->IndexOf(sel) : -1;
        delete menu;
        if (pick >= 0) {
            // Through the command stack like every other edit here -- a direct
            // write would be invisible to undo.
            fStack->Execute(std::make_unique<SetTrackMuteGroupCommand>(
                                id, (int)pick), *fProject);
            Refresh();
        }
        return;
    }
    if (SignalHit(fSendsR, where)) {
        // Through the main window, which owns the single instance of this
        // editor (package 52): opening one here directly would put a second
        // window on the same track, and each commits its whole send list.
        BMessage m(kMsgMixSends);
        m.AddInt64("track", (int64)id);
        if (BWindow* w = Window()) w->PostMessage(&m);
        return;
    }
    // --- Insert slots ------------------------------------------------------
    if (SignalHit(fFxSlotsR, where)) {
        const size_t nfx = t->fx.size();
        for (int i = 0; i < fFxRows; i++) {
            const BRect r = FxRowRect(i);
            if (!r.IsValid() || !r.Contains(where)) continue;

            const bool overflow = nfx >= kMaxFxRows && i == (int)kMaxFxRows - 1;
            const bool empty    = !overflow && (size_t)i >= nfx;

            if (overflow) {              // the rest of the chain: open the editor
                BMessage show(kMsgShowFx);
                show.AddInt64("track", (int64)id);
                show.AddInt32("focus", -1);
                Window()->PostMessage(&show);
                return;
            }
            if (empty) {                 // add into the free slot
                // The browser lives in the dock's Plugins page now (T2); the
                // window is still there behind Pop out. The window owns the
                // choice handler, so ask it -- the docked page posts to this
                // view exactly as the window does.
                BMessage add(kMsgMixFxAdd);
                add.AddInt64("track", (int64)id);
                Window()->PostMessage(&add);
                return;
            }

            // The bypass dot is a discrete toggle, so it gets its own command
            // rather than a whole-chain replace: the Edit menu then reads
            // "Bypass Effect" instead of "Edit Effects".
            if (where.x >= r.right - Themed(kFxDotW + 4.0f)) {
                fStack->Execute(std::make_unique<SetFxBypassCommand>(
                                    id, i, !t->fx[(size_t)i].bypassed),
                                *fProject);
                RefreshFx();
                return;
            }

            // Anywhere else on the row: begin a possible reorder drag. A click
            // that never moves opens the editor instead (see MouseUp).
            fDrag = Drag::FxSlot;
            fDragFxFrom = i;
            fDragFxTo   = i;
            fDragFxTrack = id;
            SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
            return;
        }
        return;
    }
    if (t->type == TrackType::Midi && SignalHit(fInstR, where)) {
        // Same single-instance rule as the sends button above.
        BMessage m(kMsgMixInst);
        m.AddInt64("track", (int64)id);
        if (BWindow* w = Window()) w->PostMessage(&m);
        return;
    }
    if (SignalHit(fAutoModeR, where)) {   // pick the automation write mode
        PickAutoMode(id, ConvertToScreen(where));
        return;
    }
    if (SignalHit(fAutoR, where)) {   // cycle the timeline's automation lane mode
        if (BWindow* w = Window()) w->PostMessage(kMsgCycleAuto);
        return;
    }
    // A click on the meter block clears the clip lamp, the master meter's own
    // gesture (package 52).
    if (fMeterR.Contains(where)) {
        fClipL.Reset();
        fClipR.Reset();
        Invalidate(fLampR);
        return;
    }

    // Fader / pan drags (preview by writing the model, commit on mouse-up).
    // A secondary click on either opens the MIDI-learn menu instead (spec 63).
    int32 buttons = 0;
    if (BMessage* cur = Window() ? Window()->CurrentMessage() : nullptr)
        cur->FindInt32("buttons", &buttons);
    const bool secondary = (buttons & B_SECONDARY_MOUSE_BUTTON) != 0;
    if (fFaderR.IsValid() && fFaderR.InsetByCopy(0.0f, -Themed(6.0f)).Contains(where)) {
        if (secondary) {
            MidiBinding target;
            target.target = MidiTarget::TrackGain;
            target.track = id;
            OpenMidiLearnMenu(target, ConvertToScreen(where));
            return;
        }
        fDrag = Drag::Fader; fDragOrig = t->gain;
        fDragTrack = id; fDragStartY = where.y;
        PostAutoTouch(Window(), (int64)id, kAutoTargetGain, -1, -1, true, t->gain);
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;
    }
    if (fPanR.Contains(where)) {
        if (secondary) {
            MidiBinding target;
            target.target = MidiTarget::TrackPan;
            target.track = id;
            OpenMidiLearnMenu(target, ConvertToScreen(where));
            return;
        }
        fDrag = Drag::Pan; fDragOrig = t->pan; fDragStartY = where.y;
        fDragTrack = id;
        PostAutoTouch(Window(), (int64)id, kAutoTargetPan, -1, -1, true, t->pan);
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return;   // no jump: dragging changes it relative to here
    }
}

// The input picker for a named track, opening at a screen point. Moved out of
// MouseDown so the MIXER's strip can offer the same choice (package 52): the
// choices, their labels and their order are TrackInputs.h's one definition, and
// the command path is this one, so a strip and the inspector cannot disagree.
void InspectorView::PickInput(TrackId id, BPoint screenAt) {
    Track* t = fProject->FindTrack(id);
    if (t == nullptr) return;   // the track went away under the caller
    // The choices, their labels and their order are TrackInputs.h's -- one
    // definition, shared with the arrangement header's In field.
    const std::vector<InputSource> choices = TrackInputChoices(*t);
    BPopUpMenu* menu = new BPopUpMenu("input", false, false);
    for (const InputSource& c : choices) {
        BMenuItem* it = new ThemedMenuItem(InputChoiceLabel(c).c_str(), NULL);
        if (SameInput(c, t->input))
            it->SetMarked(true);
        menu->AddItem(it);
    }
    BMenuItem* sel = menu->Go(screenAt, false, true);
    const int32 pick = sel ? menu->IndexOf(sel) : -1;
    delete menu;
    if (pick >= 0 && (size_t)pick < choices.size()) {
        const InputSource chosen = choices[(size_t)pick];
        const TrackChannels width = WidthOfChoice(chosen);
        const bool setWidth = (width != t->channels);
        fStack->Execute(std::make_unique<SetTrackInputCommand>(id, chosen),
                        *fProject);
        // A channel choice says how wide the take is (M5): one channel is
        // mono, a pair stereo. One gesture, two undoable document edits.
        if (setWidth)
            fStack->Execute(std::make_unique<SetTrackChannelsCommand>(id, width),
                            *fProject);
    }
    Refresh();
    if (BWindow* w = Window()) w->PostMessage(kMsgMonitorRefresh);
}

// The output picker (Master, or any other bus). Public for the mixer's ->Bus
// button, for the same one-path reason as PickInput.
void InspectorView::PickOutput(TrackId id, BPoint screenAt) {
    if (fProject->FindTrack(id) == nullptr) return;
    BPopUpMenu* menu = new BPopUpMenu("out", false, false);
    menu->AddItem(new ThemedMenuItem("Master", NULL));
    std::vector<TrackId> targets;
    for (const Track& bt : fProject->Tracks()) {
        if (bt.type != TrackType::Bus || bt.id == id) continue;
        menu->AddItem(new ThemedMenuItem(bt.name.c_str(), NULL));
        targets.push_back(bt.id);
    }
    BMenuItem* sel = menu->Go(screenAt, false, true);
    const int32 pick = sel ? menu->IndexOf(sel) : -1;
    delete menu;
    if (pick == 0)
        fStack->Execute(std::make_unique<SetTrackOutputCommand>(id, kInvalidTrackId), *fProject);
    else if (pick > 0 && (size_t)(pick - 1) < targets.size())
        fStack->Execute(std::make_unique<SetTrackOutputCommand>(id, targets[(size_t)(pick - 1)]), *fProject);
    Refresh();
    // A routing change moves the graph: the strip's ->Bus label has to follow.
    if (BWindow* w = Window()) w->PostMessage(kMsgUiRefresh);
}

// The automation write-mode picker (package 62). The mode is a persisted,
// undoable track property, so the pick is posted to MainWindow, which runs the
// SetAutoModeCommand and closes any pass the track had open.
void InspectorView::PickAutoMode(TrackId id, BPoint screenAt) {
    const Track* t = fProject ? fProject->FindTrack(id) : nullptr;
    if (!t) return;
    static const AutoMode kModes[4] = { AutoMode::Read, AutoMode::Write,
                                        AutoMode::Touch, AutoMode::Latch };
    BPopUpMenu* menu = new BPopUpMenu("automode", false, false);
    for (AutoMode m : kModes) {
        BMenuItem* it = new ThemedMenuItem(AutoModeName(m), NULL);
        if (m == t->autoMode) it->SetMarked(true);
        menu->AddItem(it);
    }
    BMenuItem* sel = menu->Go(screenAt, false, true);
    const int32 pick = sel ? menu->IndexOf(sel) : -1;
    delete menu;
    if (pick < 0 || pick > 3) return;
    BMessage m(kMsgSetAutoMode);
    m.AddInt64("track", (int64)id);
    m.AddInt32("mode", (int32)kModes[pick]);
    if (BWindow* w = Window()) w->PostMessage(&m);
}

// The plugin browser's choice, when it was opened from an empty insert slot.
// The inspector runs on the main window's thread and owns the command stack, so
// it applies the edit directly -- unlike the aux windows, which must post.
void InspectorView::MessageReceived(BMessage* msg) {
    if (msg->what == B_MOUSE_WHEEL_CHANGED) {
        Layout();
        float dy = 0.0f;
        if (msg->FindFloat("be:wheel_delta_y", &dy) == B_OK && dy != 0.0f) {
            SetSignalScroll(fSignalScroll + dy * Themed(kFxRowH * 2.0f));
            if (fSignalBar) fSignalBar->SetValue(fSignalScroll);
        }
        return;
    }
    if (msg->what == kMsgPluginChosen) {
        // Resolve the track the BROWSER was opened for, not whatever happens to
        // be selected now. The browser runs its own looper and can sit open
        // while the user picks a different track, and the message carries the
        // id precisely so the effect lands where it was asked for.
        int64 tid = 0;
        int32 type = 0;
        const char* name = nullptr;
        if (msg->FindInt64("track", &tid) != B_OK) return;
        if (msg->FindInt32("type", &type) != B_OK) return;
        Track* t = fProject ? fProject->FindTrack((TrackId)tid) : nullptr;
        if (!t) return;                                    // track went away
        msg->FindString("name", &name);
        if (type < 0 || type > kMaxEffectTypeId) return;   // never trust a message

        std::vector<EffectDesc> chain = t->fx;
        chain.push_back(MakeInsertDesc((EffectType)type, name ? name : ""));
        fStack->Execute(std::make_unique<SetFxCommand>(t->id, false,
                                                       std::move(chain)),
                        *fProject);
        RefreshFx();
        return;
    }
    BView::MessageReceived(msg);
}

void InspectorView::MouseMoved(BPoint where, uint32, const BMessage*) {
    if (fDrag == Drag::None) return;
    Layout();
    Track* t = fDrag == Drag::FxSlot ? CurrentTrackMut()
        : fProject ? fProject->FindTrack(fDragTrack) : nullptr;
    if (!t) return;
    if (fDrag == Drag::FxSlot) {
        if (t->id != fDragFxTrack) return;
        // Which insert position the pointer is over. Clamped to the real
        // inserts, so a drag onto the empty/overflow row lands at the end.
        const int nfx = (int)t->fx.size();
        int to = (int)((where.y - fFxSlotsR.top) / Themed(kFxRowH));
        if (to < 0) to = 0;
        if (to > nfx - 1) to = nfx - 1;
        if (to != fDragFxTo) { fDragFxTo = to; Invalidate(); }
        return;
    }
    if (fDrag == Drag::Fader) {
        if (fFaderR.Height() <= 0) return;   // avoid div-by-zero -> NaN gain
        const float fine = (modifiers() & B_SHIFT_KEY) ? 0.1f : 1.0f;
        const float delta = (fDragStartY - where.y) / fFaderR.Height() * fine;
        // Preserve the exact model value on a stationary pointer event: a
        // gain -> dB -> gain round trip can otherwise manufacture a tiny edit
        // and a spurious undo entry for a click that did not move.
        t->gain = delta == 0.0f ? fDragOrig
            : FaderFracToGain(GainToFaderFrac(fDragOrig) + delta);
        PostAutoTouch(Window(), (int64)t->id, kAutoTargetGain, -1, -1, true,
                      t->gain);
    } else if (fDrag == Drag::Pan) {
        // Vertical drag (up = right), relative to the grab point.
        const float fine = (modifiers() & B_SHIFT_KEY) ? 0.1f : 1.0f;
        float pan = fDragOrig + (fDragStartY - where.y) / Themed(100.0f) * fine;
        if (pan < -1) pan = -1; if (pan > 1) pan = 1;
        t->pan = pan;
        PostAutoTouch(Window(), (int64)t->id, kAutoTargetPan, -1, -1, true,
                      t->pan);
    }
    Refresh();
}

void InspectorView::MouseUp(BPoint) {
    if (fDrag == Drag::None) return;
    const Drag mode = fDrag;
    Track* t = mode == Drag::FxSlot ? CurrentTrackMut()
        : fProject ? fProject->FindTrack(fDragTrack) : nullptr;
    fDrag = Drag::None;
    fDragTrack = kInvalidTrackId;
    if (!t) return;
    if (mode == Drag::FxSlot) {
        const int from = fDragFxFrom, to = fDragFxTo;
        const TrackId dragTrack = fDragFxTrack;
        fDragFxFrom = fDragFxTo = -1;
        fDragFxTrack = kInvalidTrackId;
        // Row indices address the chain they were taken from. If the selection
        // moved on since, they mean nothing here.
        if (dragTrack != t->id) { Refresh(); return; }
        const int nfx = (int)t->fx.size();
        if (from < 0 || from >= nfx) { Refresh(); return; }
        if (to < 0 || to >= nfx || to == from) {
            // Never moved: a click on the row opens that insert's editor.
            const EffectDesc& d = t->fx[(size_t)from];
#ifdef DAW_HAVE_LV2
            // A plugin that ships its own editor opens THAT, because it is the
            // interface its author designed and the generic parameter list is
            // the fallback for plugins without one -- not the other way round.
            // HasNativeUi decides; MainWindow reports back by NOT opening one
            // (no editor at all, or the chain holds the plugin twice, which its
            // editor cannot address), and "fallback" asks it to open the
            // generic panel in that case rather than leaving the click dead.
            if (d.type == EffectType::Lv2 && Lv2UiWindow::HasNativeUi(d.pluginName)) {
                // Opened through this view's window (the MainWindow), which
                // resolves the insert against the model and runs the editor.
                // The editor then posts its live and committed parameter edits
                // back there, exactly as the generic panel does.
                BMessage open(kMsgOpenFxEditor);
                open.AddInt64("track", (int64)t->id);
                open.AddInt32("fx", from);
                open.AddBool("fallback", true);
                Window()->PostMessage(&open);
                Refresh();
                return;
            }
#endif
            // The generic panel: built-ins, add-ons, and plugins with no
            // embeddable editor. Shows only the insert that was clicked -- and
            // it is the SAME window every time (T2), retargeted.
            BMessage show(kMsgShowFx);
            show.AddInt64("track", (int64)t->id);
            show.AddInt32("focus", from);
            Window()->PostMessage(&show);
            Refresh();
            return;
        }
        // Reorder is just a permutation of the descriptor vector, so it goes
        // through the ordinary chain-replace command and is one undo step.
        std::vector<EffectDesc> chain = t->fx;
        EffectDesc moved = chain[(size_t)from];
        chain.erase(chain.begin() + from);
        chain.insert(chain.begin() + to, moved);
        fStack->Execute(std::make_unique<SetFxCommand>(t->id, false,
                                                       std::move(chain)),
                        *fProject);
        RefreshFx();
        return;
    }
    // Restore the pre-drag value, then push ONE command (clean single undo).
    // Only when the value actually changed, so a bare click isn't a no-op undo.
    // While an automation pass is recording this target the static value must
    // not move: the drag was written into the lane instead (package 62).
    MainWindow* mw = dynamic_cast<MainWindow*>(Window());
    if (mode == Drag::Fader) {
        const float g = t->gain; t->gain = fDragOrig;
        PostAutoTouch(Window(), (int64)t->id, kAutoTargetGain, -1, -1, false, g);
        if (g != fDragOrig
            && !(mw && mw->AutoWriteActive(t->id, kAutoTargetGain)))
            fStack->Execute(std::make_unique<SetTrackGainCommand>(t->id, g), *fProject);
    } else if (mode == Drag::Pan) {
        const float p = t->pan; t->pan = fDragOrig;
        PostAutoTouch(Window(), (int64)t->id, kAutoTargetPan, -1, -1, false, p);
        if (p != fDragOrig
            && !(mw && mw->AutoWriteActive(t->id, kAutoTargetPan)))
            fStack->Execute(std::make_unique<SetTrackPanCommand>(t->id, p), *fProject);
    }
    Refresh();
}

} // namespace daw
