#include "EffectsWindow.h"

#include "UiMetrics.h"
#include "Widgets.h"   // DrawMidiLearnBadge (spec 63)
#include "MidiLearnUi.h"
#include "../dsp/Eq.h"
#include "../dsp/Delay.h"   // Delay::DivisionName / kDivisionCount (sync selector)
#include "../dsp/SidechainKey.h"   // kExtKeySlot (the picker writes it)
#include "../dsp/EffectFactory.h"  // EffectTakesSidechain: who gets a Key row
#include "../model/ParamDisplay.h" // ParamValueText (scale-point names + units)
#include "../plugin/PluginHost.h"
#include "../plugin/Lv2PortMap.h"   // ClampLv2Param: one definition of a port's domain
#include "PluginBrowser.h"

// Only linked when CMake found lilv; DAW_HAVE_LV2 comes from the daw_lv2 target.
// Without it every LV2 branch below compiles out and an Lv2 insert simply shows
// no knobs, the same as an add-on that isn't installed.
#ifdef DAW_HAVE_LV2
#include "../plugin/Lv2Host.h"
#include "Lv2UiWindow.h"
#endif

#include <Screen.h>
#include <MenuItem.h>
#include <String.h>
#include <MessageRunner.h>
#include <PopUpMenu.h>
#include <ScrollBar.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace daw {

// Self-addressed: fires once a wheel gesture has gone quiet (see ScheduleCommit).
static constexpr uint32 kMsgFxCommit = 'fxcm';
// A wheel notch moves 1/40 of a parameter's range (1/200 with Shift, for trim).
static constexpr float  kWheelCoarse = 40.0f;
static constexpr float  kWheelFine   = 200.0f;
// How long the wheel must sit still before the edit becomes one undo step.
static constexpr bigtime_t kWheelCommitDelay = 400000;   // 400 ms

static constexpr float kPanelPad = 8.0f;
static constexpr float kTitleH   = 22.0f;
// Per-insert header, under the title bar: bypass button + wet/dry slider.
static constexpr float kHeaderH  = 22.0f;
static constexpr float kBypassW  = 52.0f;
static constexpr float kPresetW  = 76.0f;    // the "Preset v" box (LV2 inserts)
static constexpr float kMixValW  = 40.0f;
static constexpr float kKnobW    = 68.0f;
static constexpr float kKnobH    = 86.0f;
// Dial geometry inside a knob cell (see DrawKnob): centre offset from the cell
// top, body radius, and how far the tick ring extends past it.
static constexpr float kDialCy   = 42.0f;
static constexpr float kDialR    = 20.0f;
static constexpr float kDialTick = 6.0f;
static constexpr float kGraphH   = 156.0f;
static constexpr float kSelH     = 26.0f;    // reverb type-selector row
static constexpr float kBtnW     = 22.0f;
// Generic plugin parameter list: one horizontal slider row per parameter. A
// knob row cannot serve here -- it is capped at the five that fit across the
// panel, and a plugin can expose far more (4K EQ 2 has 26). Vertical rows scale
// to any count and give the label room to be read.
static constexpr float kParamRowH   = 24.0f;
static constexpr float kParamLabelW = 124.0f;
static constexpr float kParamValW   = 64.0f;

struct KnobDef { const char* label; int slot; float mn; float mx; };

static const char* EffName(EffectType t) {
    switch (t) {
        case EffectType::Delay:      return "Delay";
        case EffectType::Reverb:     return "Reverb";
        case EffectType::Compressor: return "Compressor";
        case EffectType::Eq:         return "EQ (5-band)";
        case EffectType::Saturator:  return "Saturator";
        case EffectType::Gate:       return "Gate";
        case EffectType::Widener:    return "Widener";
        case EffectType::Limiter:    return "Limiter";
        case EffectType::Lv2:        return "LV2";
        default:                     return "Biquad";
    }
}

// Public: the label the channel strip and the panel header both show.
std::string EffectDisplayName(const EffectDesc& d) {
    if (d.type == EffectType::Plugin)
        return d.pluginName.empty() ? "Plugin" : d.pluginName;
#ifdef DAW_HAVE_LV2
    if (d.type == EffectType::Lv2) {
        // pluginName is the URI for LV2 -- unreadable as a label -- so ask the
        // host for the display name it read from the bundle. An unresolved URI
        // falls through to the bare type, which is what an uninstalled plugin
        // shows.
        if (const Lv2PluginInfo* pi = Lv2Host::Instance().Find(d.pluginName))
            if (!pi->name.empty()) return pi->name;
    }
#endif
    if (d.type == EffectType::Reverb) {
        const int algo = (int)(d.p(2) + 0.5f);
        if (algo == 1) return "Reverb - Plate";
        if (algo == 2) return "Reverb - Hall";
        if (algo == 3) return "Reverb - FDN";
    }
    return EffName(d.type);
}

// Knobs shown for each effect. EQ uses the graph for freq/gain; only the 5 Q
// knobs are listed here.
static std::vector<KnobDef> KnobsFor(EffectType t) {
    switch (t) {
        case EffectType::Delay:  return {{"Time", 0, 0.01f, 1.0f}, {"Fbk", 1, 0, 0.95f}, {"Mix", 2, 0, 1}};
        case EffectType::Reverb: return {{"Size", 0, 0, 1}, {"Mix", 1, 0, 1},
                                         {"Decay", 3, 0.2f, 12}, {"Tone", 4, 0, 1}};
        case EffectType::Compressor:
            return {{"Thr dB", 0, -60, 0}, {"Ratio", 1, 1, 20}, {"Atk ms", 2, 0.1f, 100},
                    {"Rel ms", 3, 5, 1000}, {"Makeup", 4, 0, 24}};
        case EffectType::Saturator: return {{"Drive", 0, 0, 1}, {"Mix", 1, 0, 1}, {"Out dB", 2, -24, 24}};
        case EffectType::Gate:
            return {{"Thr dB", 0, -80, 0}, {"Ratio", 1, 1, 20}, {"Atk ms", 2, 0.1f, 100},
                    {"Rel ms", 3, 5, 1000}, {"Range", 4, 0, 80}};
        case EffectType::Widener: return {{"Width", 0, 0, 2}, {"Pan", 1, -1, 1}, {"Gain", 2, 0, 2}};
        case EffectType::Limiter:
            return {{"Ceil dB", 0, -24, 0}, {"Look ms", 1, 0.1f, 20}, {"Rel ms", 2, 1, 2000},
                    {"In dB", 3, 0, 24}};
        case EffectType::Eq:
            return {{"Low Q", 2, 0.3f, 8}, {"LoM Q", 5, 0.3f, 8}, {"Mid Q", 8, 0.3f, 8},
                    {"HiM Q", 11, 0.3f, 8}, {"Hi Q", 14, 0.3f, 8}};
        case EffectType::Biquad:
        default: return {{"Freq", 1, 20, 16000}, {"Q", 2, 0.1f, 10}};
    }
}

static const PluginInfo* FindPlugin(const std::string& name) {
    for (const PluginInfo& pi : PluginHost::Instance().Plugins())
        if (pi.name == name) return &pi;
    return nullptr;
}

// How many of a plugin's parameters fit on the single knob row. Built-ins top
// out at 5 (Compressor, Gate), so the row is already sized for it. A plugin with
// more than this shows its first few; the generic vertical parameter panel is
// what will eventually show them all.
static constexpr size_t kMaxPluginKnobs = 5;

// One effect parameter as described by whichever host owns the plugin.
//
// PluginParamInfo (add-ons) and Lv2ParamInfo (LV2) deliberately carry the same
// field names, so this struct is the ONLY place that has to know which host a
// descriptor came from. `name` points into the host's own listing, which is
// built once at startup and never mutated afterwards — the same lifetime the
// add-on knob labels already relied on.
struct HostParam { const char* name; float mn; float mx; float def;
                   bool isInteger; bool isToggled;
                   // Points into the host's listing, which is built once at
                   // startup and never mutated; null for non-enumerations.
                   const std::vector<float>* scalePoints;
                   // Parallel to scalePoints: each point's own label. Null when
                   // the host described no names, which is every add-on and an
                   // LV2 plugin that declared no rdfs:labels.
                   const std::vector<std::string>* scalePointNames;
                   // The unit the port NAME declares ("Frequency (Hz)"), empty
                   // when it declares none. Read from the name rather than a
                   // units extension because that is where the convention puts
                   // it and where every plugin this host has seen writes it.
                   std::string unit; };

static std::vector<HostParam> HostParamsFor(const EffectDesc& d) {
    std::vector<HostParam> out;
    if (d.type == EffectType::Plugin) {
        if (const PluginInfo* pi = FindPlugin(d.pluginName))
            for (const PluginParamInfo& p : pi->params)
                // The add-on ABI does not describe integer/toggled/enum ports,
                // so a native plugin's params are always treated as continuous.
                out.push_back({ p.name.c_str(), p.mn, p.mx, p.def,
                                false, false, nullptr, nullptr,
                                ParamUnitFromName(p.name) });
    }
#ifdef DAW_HAVE_LV2
    else if (d.type == EffectType::Lv2) {
        if (const Lv2PluginInfo* pi = Lv2Host::Instance().Find(d.pluginName))
            for (const Lv2ParamInfo& p : pi->params)
                out.push_back({ p.name.c_str(), p.mn, p.mx, p.def, p.isInteger,
                                p.isToggled, &p.scalePoints, &p.scalePointNames,
                                ParamUnitFromName(p.name) });
    }
#endif
    return out;
}

// Number of parameters the owning host describes. Split from HostParamsFor so
// the layout maths can ask "how many rows?" without building and throwing away a
// vector of strings on every panel, for every panel, on every redraw.
static size_t HostParamCount(const EffectDesc& d) {
    if (d.type == EffectType::Plugin) {
        if (const PluginInfo* pi = FindPlugin(d.pluginName)) return pi->params.size();
    }
#ifdef DAW_HAVE_LV2
    else if (d.type == EffectType::Lv2) {
        if (const Lv2PluginInfo* pi = Lv2Host::Instance().Find(d.pluginName))
            return pi->params.size();
    }
#endif
    return 0;
}

// True when this effect is drawn as a vertical parameter list rather than the
// fixed knob row: its parameters are described by a host, not by our table.
static bool UsesParamList(const EffectDesc& d) {
    return d.type == EffectType::Plugin || d.type == EffectType::Lv2;
}

// Grow `d.params` so `slot` is addressable, giving any slot we have to invent a
// value the plugin's OWN port default rather than zero.
//
// Zero is not a neutral choice. Every LV2 plugin available here exposes an
// `Enabled` control whose default is 1, so zero-filling to reach a later slot
// switches the plugin off and it renders silence — which looks exactly like a
// broken host. Built-ins have no host metadata and keep the old zero fill, which
// matches their documented param layouts.
static void EnsureParamSlot(EffectDesc& d, int slot) {
    if (slot < 0 || (int)d.params.size() > slot) return;
    const std::vector<HostParam> hp = HostParamsFor(d);
    const size_t oldSize = d.params.size();
    d.params.resize((size_t)slot + 1, 0.0f);
    for (size_t i = oldSize; i < d.params.size() && i < hp.size(); i++)
        d.params[i] = hp[i].def;
}

// Knob row for a descriptor. Plugin- and LV2-backed effects derive their knobs
// (label + range) from their host's parameter metadata; built-ins use the static
// table. Falling through to that table for a plugin would be actively harmful:
// its default is the Biquad row, whose knobs write Hz-scale values into whatever
// ports happen to sit at slots 1 and 2.
static std::vector<KnobDef> KnobsForDesc(const EffectDesc& d) {
    if (d.type == EffectType::Plugin || d.type == EffectType::Lv2) {
        std::vector<KnobDef> ks;
        const std::vector<HostParam> hp = HostParamsFor(d);
        for (size_t i = 0; i < hp.size() && i < kMaxPluginKnobs; i++)
            ks.push_back({ hp[i].name, (int)i, hp[i].mn, hp[i].mx });
        // Empty when the host has no metadata for this id — an add-on that
        // isn't installed, an LV2 URI that didn't resolve, or a build with no
        // LV2 support at all. That is already a supported, harmless state.
        return ks;
    }
    return KnobsFor(d.type);
}

EffectsView::EffectsView(BRect frame, std::vector<EffectDesc> chain,
                         TrackId track, BMessenger apply, int focusSlot,
                         std::vector<std::pair<TrackId, std::string>> keySources,
                         bool allowMidiLearn)
    : BView(frame, "fx", B_FOLLOW_LEFT_RIGHT | B_FOLLOW_TOP, B_WILL_DRAW),
      fChain(std::move(chain)), fTrack(track), fApply(apply),
      fKeySources(std::move(keySources)),
      fMidiLearnAllowed(allowMidiLearn),
      fFocus(focusSlot >= 0 && focusSlot < (int)fChain.size() ? focusSlot : -1) {
    ApplyTheme();
}

void EffectsView::SetMidiLearnState(bool armed, const MidiBinding& armedTarget,
                                    const std::vector<MidiBinding>& bindings) {
    fLearnArmed = armed;
    fLearnTarget = armedTarget;
    fMidiLearn = bindings;
    Invalidate();
}

void EffectsView::OpenMidiLearnMenu(MidiBinding target, BPoint screenAt) {
    if (!fMidiLearnAllowed) return;
    target.channel = kMidiLearnAnyChannel;
    target.cc = 0;
    const MidiBinding* bound = FindMidiBinding(fMidiLearn, target);
    const bool armed = fLearnArmed && SameMidiTarget(fLearnTarget, target);
    const int pick = ShowMidiLearnMenu(screenAt, bound ? bound->cc : -1, armed);
    if (pick == 0)      SendMidiLearnArm(fApply, target);
    else if (pick == 1) SendMidiLearnForget(fApply, target);
}

void EffectsView::ApplyTheme() {
    SetViewColor(ColBackground());
}

EffectsView::~EffectsView() {
    delete fCommit;
}

void EffectsView::DropPendingEdit() {
    delete fCommit;
    fCommit = nullptr;
}

void EffectsView::FlushPendingEdit() {
    if (!fCommit) return;
    DropPendingEdit();
    Apply();
}

void EffectsView::UpdateScrollRange() {
    if (BScrollView* sv = dynamic_cast<BScrollView*>(Parent()))
        if (BScrollBar* bar = sv->ScrollBar(B_VERTICAL)) {
            const float vh = Bounds().Height();
            bar->SetRange(0, std::max(0.0f, ContentHeight() - vh));
            bar->SetSteps(16, vh);
        }
}

void EffectsView::SetMeters(const float* gr, int grN,
                            const float* spec, int specN, int specFx) {
    fGrN = grN < 16 ? grN : 16;
    for (int i = 0; i < fGrN; i++) fGr[i] = gr[i];
    fSpecN = specN < kSpecMax ? specN : kSpecMax;
    if (spec) for (int i = 0; i < fSpecN; i++) fSpec[i] = spec[i];
    fSpecFx = specFx;
    Invalidate();
}

float EffectsView::PanelHeight(const EffectDesc& d) const {
    float h = kTitleH + kHeaderH + 6;
    if (UsesParamList(d)) {
        // One row per parameter, or a single row for the "no parameters" notice
        // an unresolved plugin id shows.
        const size_t n = HostParamCount(d);
        return h + (n ? (float)n : 1.0f) * kParamRowH + 8;
    }
    if (d.type == EffectType::Eq || d.type == EffectType::Compressor)
        h += kGraphH;
    if (d.type == EffectType::Reverb || d.type == EffectType::Delay)
        h += kSelH;   // type / sync selector row
    if (EffectTakesSidechain(d))
        h += kSelH;   // "Key:" external-sidechain source row
    h += kKnobH;   // one knob row (all built-ins have <= 5 knobs)
    return h + 8;
}

// The insert's current key source, as the picker row shows it. An id that is
// not in the candidate list (the model changed under a stale snapshot, or the
// source track was deleted) still names "something" — showing "None" there
// would invite a click that silently drops the routing.
const char* EffectsView::KeySourceName(TrackId id) const {
    if (id == kInvalidTrackId) return "None";
    for (const auto& ks : fKeySources)
        if (ks.first == id) return ks.second.c_str();
    return "(missing track)";
}

float EffectsView::PanelTop(size_t i) const {
    // Focus mode draws exactly one panel, so only that index has a position.
    // Anything else is off-screen rather than at 0, which would otherwise stack
    // every hidden panel under the visible one.
    if (fFocus >= 0)
        return (i == (size_t)fFocus) ? kPanelPad : -100000.0f;
    float y = kPanelPad;
    for (size_t k = 0; k < i && k < fChain.size(); k++)
        y += PanelHeight(fChain[k]) + 6;
    return y;
}

float EffectsView::ContentHeight() const {
    if (fFocus >= 0 && fFocus < (int)fChain.size())
        return kPanelPad + PanelHeight(fChain[(size_t)fFocus]) + 6 + kPanelPad;
    float y = kPanelPad;
    for (const EffectDesc& d : fChain) y += PanelHeight(d) + 6;
    y += 26 + 12;   // the single "Add Effect..." button
    return y;
}

// One encoding of an insert chain, for the two conversations that carry one:
// the panel's commit (kMsgApplyFx) and MainWindow pushing the model's current
// chain back (kMsgFxChain). They have to agree field for field, so they are
// written once.
void EncodeFxChain(BMessage& m, const std::vector<EffectDesc>& chain) {
    for (const EffectDesc& d : chain) {
        m.AddInt32("et", (int32)(int)d.type);
        m.AddInt32("ec", (int32)d.params.size());
        m.AddString("en", d.pluginName.c_str());   // empty for built-ins
        // Insert-slot state travels with the descriptor: the per-insert header
        // edits it here, the channel strip edits it through its own commands,
        // and flattening without these would silently reset every insert to
        // un-bypassed / fully wet on the next knob move.
        m.AddInt32("eb", d.bypassed ? 1 : 0);
        m.AddFloat("em", d.mix);
        // The plugin's own state travels with the descriptor too. This panel
        // commits the WHOLE chain: a codec that dropped the state would destroy
        // every insert's patch on the next knob move -- which is precisely the
        // data loss the state feature exists to end.
        m.AddString("es", d.state.c_str());
        // The external sidechain source travels too: the picker commits it, and
        // flattening without it would drop the routing on the next knob move.
        // Its field is "esrc" rather than "es": the state field above had that
        // name when the two features were merged.
        m.AddInt64("esrc", (int64)d.sidechainSource);
        for (float v : d.params) m.AddFloat("ep", v);
    }
}

std::vector<EffectDesc> DecodeFxChain(const BMessage& m) {
    std::vector<EffectDesc> chain;
    int32 type = 0, epIdx = 0;
    for (int32 i = 0; m.FindInt32("et", i, &type) == B_OK; i++) {
        EffectDesc d;
        d.type = (type >= 0 && type <= kMaxEffectTypeId) ? (EffectType)type
                                                         : EffectType::Biquad;
        BString pn;
        if (m.FindString("en", i, &pn) == B_OK) d.pluginName = pn.String();
        // Absent fields keep EffectDesc's defaults (not bypassed, fully wet);
        // mix is clamped the same way ProjectIO clamps it on load, since this
        // crosses a thread boundary from a window that may not own a slot UI.
        int32 byp = 0;
        if (m.FindInt32("eb", i, &byp) == B_OK) d.bypassed = (byp != 0);
        float mix = 1.0f;
        if (m.FindFloat("em", i, &mix) == B_OK) d.mix = ClampFxMix(mix);
        BString st;
        if (m.FindString("es", i, &st) == B_OK) d.state = st.String();
        // Absent (an older sender) keeps the descriptor's default: no key.
        int64 src = 0;
        if (m.FindInt64("esrc", i, &src) == B_OK && src > 0)
            d.sidechainSource = (TrackId)src;
        int32 count = 0;
        m.FindInt32("ec", i, &count);
        for (int32 j = 0; j < count; j++) {
            float v = 0.0f;
            m.FindFloat("ep", epIdx++, &v);
            d.params.push_back(v);
        }
        chain.push_back(d);
    }
    return chain;
}

void EffectsView::Apply() {
    BMessage m(kMsgApplyFx);
    m.AddInt64("track", (int64)fTrack);
    EncodeFxChain(m, fChain);
    fApply.SendMessage(&m);
}

void EffectsView::Retarget(std::vector<EffectDesc> chain, TrackId track,
                           int focusSlot,
                           std::vector<std::pair<TrackId, std::string>>
                               keySources,
                           bool allowMidiLearn) {
    // A deliberate retarget: whatever was in flight belongs to the chain that is
    // leaving -- but it is COMMITTED to that chain first, not dropped. The edit
    // already reached the engine (kMsgFxLive during the drag, the wheel's live
    // preview), so dropping the commit would leave the model, and the saved
    // project, on the old value while the audio played the new one until the
    // next rebuild reverted it -- the same reason QuitRequested flushes. Apply()
    // still sees fTrack and fChain, so this lands on the chain being left.
    const bool inFlight = fDragEffect >= 0 || fCommit != nullptr;
    fDragEffect = fDragSlot = fDragKind = -1;
    DropPendingEdit();
    if (inFlight) Apply();
    fChain = std::move(chain);
    fTrack = track;
    // The sidechain picker's candidates, re-snapshotted for the new track: on
    // the OLD track's list the new track's own id would be an offered self-key.
    // Always replaced, even when empty: the one sender (ShowFxWindow) always
    // sends the list, so empty means "no other track can key this chain" -- and
    // keeping the old list then is exactly the self-key (a one-track project,
    // retargeted from the master chain to that track).
    fKeySources = std::move(keySources);
    fMidiLearnAllowed = allowMidiLearn;
    fFocus = (focusSlot >= 0 && focusSlot < (int)fChain.size()) ? focusSlot : -1;
    fHits.clear();
    // The hovered band belonged to the chain that is leaving (package 52).
    fHoverBand = fHoverEffect = -1;
    UpdateScrollRange();
    Invalidate();
}

void EffectsView::SetChain(std::vector<EffectDesc> chain) {
    // A drag works from indices into the copy it started with; moving them
    // under it would edit the wrong insert. Its own mouse-up posts the commit
    // that makes this refresh unnecessary. A pending wheel commit is the same
    // kind of in-flight edit: it will Apply() THIS copy when its timer fires,
    // so a refresh that replaced the copy would commit values from before
    // whatever prompted the refresh.
    if (fDragEffect >= 0 || fCommit) return;
    fChain = std::move(chain);
    fHoverBand = fHoverEffect = -1;   // the hovered band's index may mean another one now
    if (fFocus >= (int)fChain.size()) {
        // The insert this window exists to edit is gone; the same rule the
        // apply path uses, for the same reason.
        if (BWindow* w = Window()) w->PostMessage(B_QUIT_REQUESTED);
        return;
    }
    UpdateScrollRange();
    Invalidate();
}

// --- drawing --------------------------------------------------------------

void EffectsView::DrawKnob(BRect r, const char* label, float value,
                           float mn, float mx, const char* badge, bool armed) {
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = r.top + kDialCy;   // pushed down so the dial clears the label
    const float rad = kDialR;
    float t = (mx > mn) ? (value - mn) / (mx - mn) : 0.0f;
    if (t < 0) t = 0; if (t > 1) t = 1;

    // Label (centered above, clear of the dial + its tick ring).
    //
    // Built-in labels are written to fit ("Thr dB", "Atk ms"), but plugin
    // parameter names come from the plugin and are routinely wider than a cell
    // -- a 26-param LV2 EQ has "HPF Frequency" next to "LPF Frequency". Left
    // alone they overdraw their neighbours into an unreadable run of text, so
    // clip to the cell and let the ellipsis show there is more.
    SetHighColor(ColText());
    BString lbl(label);
    const bool hasBadge = badge != nullptr && badge[0] != '\0';
    float labelW = r.Width() - (hasBadge ? MidiLearnBadgeWidth() : 0.0f) - 2.0f;
    if (labelW < 8.0f) labelW = 8.0f;
    TruncateString(&lbl, B_TRUNCATE_END, labelW);
    DrawString(lbl.String(),
               BPoint(cx - StringWidth(lbl.String()) * 0.5f, r.top + 10));
    if (hasBadge) {
        const BRect br(r.right - MidiLearnBadgeWidth() + 2.0f, r.top,
                       r.right, r.top + MidiLearnBadgeHeight());
        DrawMidiLearnBadge(this, br, badge, armed);
    }
    if (armed) {
        SetHighColor(ColAccent());
        StrokeRect(r);
    }

    // Tick scale around the -135..+135 sweep; the reached ticks are lit.
    for (int i = 0; i <= 10; i++) {
        const double tf = i / 10.0;
        const double a  = (-135.0 + 270.0 * tf) * M_PI / 180.0;
        const float ux = (float)std::sin(a), uy = -(float)std::cos(a);
        SetHighColor(tf <= t + 0.001 ? ColAccent() : ColGrid());
        StrokeLine(BPoint(cx + ux * (rad + 2), cy + uy * (rad + 2)),
                   BPoint(cx + ux * (rad + kDialTick), cy + uy * (rad + kDialTick)));
    }
    // Body.
    SetHighColor(ColHeaderHi());
    FillEllipse(BPoint(cx, cy), rad, rad);
    SetHighColor(ColGrid());
    StrokeEllipse(BPoint(cx, cy), rad, rad);
    // Indicator (thick).
    const double ang = (-135.0 + 270.0 * t) * M_PI / 180.0;
    const float ix = (float)std::sin(ang), iy = -(float)std::cos(ang);
    SetHighColor(ColAccent());
    SetPenSize(2.0f);
    StrokeLine(BPoint(cx + ix * 5, cy + iy * 5),
               BPoint(cx + ix * (rad - 3), cy + iy * (rad - 3)));
    SetPenSize(1.0f);

    // Value (centered below).
    char v[16];
    if (std::fabs(mx) > 50 || std::fabs(mn) > 50) std::snprintf(v, sizeof(v), "%.0f", value);
    else std::snprintf(v, sizeof(v), "%.2f", value);
    SetHighColor(ColText());
    DrawString(v, BPoint(cx - StringWidth(v) * 0.5f, r.bottom - 3));
}

void EffectsView::DrawEqGraph(BRect r, const EffectDesc& d, int effIdx) {
    // The well of a graph is the LCD token, not a literal near-black: a
    // hard-coded dark grey is a black rectangle inside a light panel in System
    // mode (UI_GUIDELINES §5).
    SetHighColor(ColLcd());
    FillRect(r);
    // dB grid (-18..+18) + 0 line.
    for (int db = -18; db <= 18; db += 6) {
        const float y = r.bottom - (db + 18) / 36.0f * r.Height();
        SetHighColor(db == 0 ? ColGrid() : ColLaneAlt());
        StrokeLine(BPoint(r.left, y), BPoint(r.right, y));
    }
    // Freq grid (log, 20..20000; decades at 100/1000/10000).
    auto freqToX = [&](double f) {
        const double lo = std::log10(20.0), hi = std::log10(20000.0);
        double t = (std::log10(f) - lo) / (hi - lo);
        return r.left + (float)t * r.Width();
    };
    auto xToFreq = [&](float x) {
        const double lo = std::log10(20.0), hi = std::log10(20000.0);
        double t = (x - r.left) / r.Width();
        return std::pow(10.0, lo + t * (hi - lo));
    };
    for (double f : { 100.0, 1000.0, 10000.0 }) {
        const float x = freqToX(f);
        SetHighColor(ColLaneAlt());
        StrokeLine(BPoint(x, r.top), BPoint(x, r.bottom));
    }

    // Live FFT analyzer overlay (input spectrum), drawn behind the EQ curve.
    if (fFftOn && fSpecFx == effIdx && fSpecN > 1) {
        const double binHz = 48000.0 / (double)Eq::kFftSize;
        auto specY = [&](float db) {
            if (db < -84) db = -84; if (db > 0) db = 0;
            return r.bottom - (db + 84.0f) / 84.0f * r.Height();
        };
        SetHighColor(MixColor(ColPlay(), ColLcd(), 0.55f));   // dim spectrum fill
        for (float x = r.left + 1; x <= r.right; x += 1.0f) {
            const double f = xToFreq(x);
            const int k = (int)(f / binHz + 0.5);
            if (k < 1 || k >= fSpecN) continue;
            StrokeLine(BPoint(x, r.bottom), BPoint(x, specY(fSpec[k])));
        }
    }

    // Build an Eq from the params and stroke its magnitude response.
    Eq eq;
    for (int b = 0; b < 5; b++)
        eq.SetBand(b, d.p((size_t)(b * 3)), d.p((size_t)(b * 3 + 1)),
                   d.p((size_t)(b * 3 + 2)));
    eq.Prepare(48000.0);
    auto dbToY = [&](float db) {
        if (db < -18) db = -18; if (db > 18) db = 18;
        return r.bottom - (db + 18) / 36.0f * r.Height();
    };
    SetHighColor(ColAccent());
    float px = r.left, py = dbToY(eq.MagnitudeResponseDb((float)xToFreq(r.left)));
    for (float x = r.left + 2; x <= r.right; x += 2) {
        const float y = dbToY(eq.MagnitudeResponseDb((float)xToFreq(x)));
        StrokeLine(BPoint(px, py), BPoint(x, y));
        px = x; py = y;
    }

    // Draggable band handles (x = freq, y = gain). The active band (hovered or
    // dragged) is highlighted and its numbers are printed below (package 52):
    // a 2D drag sets three values at once -- freq, gain and, through the wheel,
    // Q -- and none of them was on screen.
    const int activeBand = (fDragKind == 5 && fDragEffect == effIdx) ? fDragSlot
                         : (fHoverBand >= 0 && fHoverEffect == effIdx) ? fHoverBand
                         : -1;
    for (int b = 0; b < 5; b++) {
        const float f = d.p((size_t)(b * 3));
        const float g = d.p((size_t)(b * 3 + 1));
        const float hx = freqToX(f <= 20 ? 20 : f);
        const float hy = dbToY(g);
        SetHighColor(TrackColor(b));
        FillEllipse(BPoint(hx, hy), b == activeBand ? 7 : 5,
                    b == activeBand ? 7 : 5);
        SetHighColor(ColText());
        StrokeEllipse(BPoint(hx, hy), b == activeBand ? 7 : 5,
                      b == activeBand ? 7 : 5);
        fHits.push_back({ effIdx, 5, b, BRect(hx - 6, hy - 6, hx + 6, hy + 6),
                          0, 0 });
    }

    // The active band's numbers, in the graph's top-left corner (the axis
    // labels own the bottom edge).
    if (activeBand >= 0 && activeBand < 5) {
        const float f = d.p((size_t)(activeBand * 3));
        const float g = d.p((size_t)(activeBand * 3 + 1));
        const float q = d.p((size_t)(activeBand * 3 + 2));
        char num[64];
        std::snprintf(num, sizeof(num),
                      f >= 1000.0f ? "B%d  %.2f kHz  %+.1f dB  Q %.2f"
                                   : "B%d  %.0f Hz  %+.1f dB  Q %.2f",
                      activeBand + 1, f >= 1000.0f ? f / 1000.0f : f, g, q);
        // A strip of the well behind it, so the numbers stay readable over the
        // FFT overlay and the curve.
        const float tw = StringWidth(num);
        BRect tag(r.left + 2, r.top + 2, r.left + 8 + tw, r.top + 16);
        if (tag.right > r.right - 2) tag.right = r.right - 2;
        SetHighColor(ColLcd());
        FillRect(tag);
        SetHighColor(ColLcdText());
        DrawString(num, BPoint(r.left + 5, r.top + 14));
    }

    // Axis labels last (on top of the curve/handles) so they stay legible.
    SetHighColor(ColTextDim());
    for (double f : { 100.0, 1000.0, 10000.0 })
        DrawString(f >= 1000 ? (f >= 10000 ? "10k" : "1k") : "100",
                   BPoint(freqToX(f) + 2, r.bottom - 2));
    for (int db = 12; db >= -12; db -= 12) {
        const float y = r.bottom - (db + 18) / 36.0f * r.Height();
        char l[8]; std::snprintf(l, sizeof(l), "%+d", db);
        DrawString(l, BPoint(r.left + 2, y - 2));
    }
    SetHighColor(ColGrid());
    StrokeRect(r);
}

void EffectsView::DrawCompCurve(BRect r, const EffectDesc& d, int effIdx) {
    SetHighColor(ColLcd());
    FillRect(r);
    // Gain-reduction meter strip down the right edge (live), 0..-24 dB. Its
    // well and its bar are theme tokens, like every other meter in the app.
    const float grDb = (effIdx >= 0 && effIdx < fGrN) ? -fGr[effIdx] : 0.0f;  // >=0
    const float meterW = 14.0f;
    BRect gm(r.right - meterW, r.top, r.right, r.bottom);
    SetHighColor(ColBackground());
    FillRect(gm);
    const float grN = grDb / 24.0f > 1.0f ? 1.0f : grDb / 24.0f;   // fraction
    SetHighColor(MeterColor(kMeterWarn));
    FillRect(BRect(gm.left + 2, gm.top, gm.right - 1, gm.top + grN * gm.Height()));
    SetHighColor(ColGrid());
    StrokeRect(gm);
    SetHighColor(ColTextDim());
    DrawString("GR", BPoint(gm.left - 1, r.top + 10));
    char grl[16]; std::snprintf(grl, sizeof(grl), "-%.1f", grDb);
    DrawString(grl, BPoint(gm.left - StringWidth(grl) - 3, r.bottom - 3));
    r.right -= meterW + 2;   // curve area excludes the meter

    const float thr = d.p(0);     // dB
    const float ratio = d.p(1) < 1 ? 1 : d.p(1);
    const float makeup = d.p(4);
    // Axes: input/output -60..0 dB.
    auto mapx = [&](float in) { return r.left + (in + 60) / 60.0f * r.Width(); };
    auto mapy = [&](float out) {
        if (out > 6) out = 6; if (out < -60) out = -60;
        return r.bottom - (out + 60) / 66.0f * r.Height();
    };
    // Unity reference.
    SetHighColor(ColLaneAlt());
    StrokeLine(BPoint(mapx(-60), mapy(-60)), BPoint(mapx(0), mapy(0)));
    // Transfer curve.
    SetHighColor(ColAccent());
    float px = mapx(-60), py = mapy(-60 + makeup);
    for (float in = -60; in <= 0; in += 1.0f) {
        float out = (in <= thr) ? in : thr + (in - thr) / ratio;
        out += makeup;
        const float x = mapx(in), y = mapy(out);
        StrokeLine(BPoint(px, py), BPoint(x, y));
        px = x; py = y;
    }
    // Threshold marker.
    SetHighColor(ColPlayhead());
    StrokeLine(BPoint(mapx(thr), r.top), BPoint(mapx(thr), r.bottom));
    SetHighColor(ColGrid());
    StrokeRect(r);
}

void EffectsView::Draw(BRect) {
    fHits.clear();
    const float w = Bounds().Width();

    for (size_t i = 0; i < fChain.size(); i++) {
        // Focus mode: one insert only. Skipping here (rather than filtering
        // fChain) keeps every hit and every Apply() addressing the real chain
        // index, so editing this insert cannot disturb its neighbours.
        if (fFocus >= 0 && (int)i != fFocus) continue;
        const EffectDesc& d = fChain[i];
        const float top = PanelTop(i);
        const float ph  = PanelHeight(d);
        BRect panel(kPanelPad, top, w - kPanelPad, top + ph - 6);
        SetHighColor(ColHeader());
        FillRect(panel);
        SetHighColor(ColHeaderHi());
        FillRect(BRect(panel.left, panel.top, panel.right, panel.top + kTitleH));
        // A bypassed insert keeps its panel but reads as inactive, the same way
        // the channel strip dims its row.
        SetHighColor(d.bypassed ? ColTextDim() : ColText());
        // Where the title has to STOP: the row carries buttons to its right
        // (Del, the reorder pair, the plugin's own "UI") and, for an EQ, the FFT
        // box to its left. A plugin name is routinely longer than the space --
        // "DAW Test Filter Unit" over a title row full of buttons -- and a title
        // printed over them is unreadable twice over (package 52; the rule is
        // UI_GUIDELINES §3, "Text fits").
        float titleRight = panel.right - 52.0f - 6.0f;          // the Del button
        if (fFocus < 0)
            titleRight = std::min(titleRight, panel.right - 3 * kBtnW - 60.0f - 6.0f);
#ifdef DAW_HAVE_LV2
        if (d.type == EffectType::Lv2 && Lv2UiWindow::HasNativeUi(d.pluginName))
            titleRight = std::min(titleRight, panel.right - 5 * kBtnW - 62.0f - 6.0f);
#endif
        if (d.type == EffectType::Eq)
            titleRight = std::min(titleRight, panel.left + 96.0f - 6.0f);
        {
            BString title(EffectDisplayName(d).c_str());
            TruncateString(&title, B_TRUNCATE_END,
                           std::max(20.0f, titleRight - (panel.left + 8.0f)));
            DrawString(title.String(), BPoint(panel.left + 8, panel.top + 15));
        }

        // Up / Down / Remove buttons in the title bar.
        auto btn = [&](float rx, const char* lbl, int kind) {
            BRect b(rx, panel.top + 2, rx + kBtnW, panel.top + kTitleH - 2);
            SetHighColor(ColHeaderHi());  FillRect(b);
            SetHighColor(ColGrid());      StrokeRect(b);
            SetHighColor(ColText());      DrawString(lbl, BPoint(b.left + 6, b.bottom - 5));
            fHits.push_back({ (int)i, kind, 0, b, 0, 0 });
        };
        if (fFocus < 0) {          // reordering needs the chain to be visible
            btn(panel.right - 3 * kBtnW - 60, "^", 1);
            btn(panel.right - 2 * kBtnW - 56, "v", 2);
        }
#ifdef DAW_HAVE_LV2
        // "UI" opens the plugin's OWN editor. Only offered when the plugin
        // actually ships one this host can embed, so the button never appears
        // and then does nothing.
        if (d.type == EffectType::Lv2 && Lv2UiWindow::HasNativeUi(d.pluginName)) {
            BRect ub(panel.right - 5 * kBtnW - 62, panel.top + 2,
                     panel.right - 4 * kBtnW - 62 + kBtnW, panel.top + kTitleH - 2);
            SetHighColor(ColHeaderHi()); FillRect(ub);
            SetHighColor(ColGrid());     StrokeRect(ub);
            SetHighColor(ColAccent());
            DrawString("UI", BPoint(ub.left + 4, ub.bottom - 5));
            fHits.push_back({ (int)i, 10, 0, ub, 0, 0 });   // kind 10 = native UI
        }
#endif
        BRect rm(panel.right - 52, panel.top + 2, panel.right - 4, panel.top + kTitleH - 2);
        SetHighColor(ColRec()); FillRect(rm);   // destructive: the record red
        SetHighColor(ColGrid());        StrokeRect(rm);
        SetHighColor(LabelOn(ColRec()));
        DrawString("Del", BPoint(rm.left + 12, rm.bottom - 5));
        fHits.push_back({ (int)i, 3, 0, rm, 0, 0 });

        // EQ analyzer (FFT) on/off toggle in the title bar.
        if (d.type == EffectType::Eq) {
            BRect fb(panel.left + 96, panel.top + 3, panel.left + 132,
                     panel.top + kTitleH - 3);
            SetHighColor(fFftOn ? ColAccent() : ColHeaderHi());
            FillRect(fb);
            SetHighColor(ColGrid()); StrokeRect(fb);
            SetHighColor(fFftOn ? ColBackground() : ColTextDim());
            DrawString("FFT", BPoint(fb.left + 8, fb.bottom - 5));
            fHits.push_back({ (int)i, 6, 0, fb, 0, 0 });   // kind 6 = FFT toggle
        }

        // --- Per-insert header: bypass + wet/dry -----------------------------
        // Neither has a live path. kMsgFxLive addresses a numbered PARAM slot,
        // and package 01 models bypass/mix as separate per-insert atomics that
        // SyncFx pushes, so there is no live setter to call for them; adding one
        // would be an engine change this package does not make. Both therefore
        // commit on release: the slider tracks the pointer, the audio steps once.
        BRect hdr(panel.left, panel.top + kTitleH, panel.right,
                  panel.top + kTitleH + kHeaderH);
        SetHighColor(ColHeader());
        FillRect(hdr);

        BRect byp(panel.left + 6, hdr.top + 3, panel.left + 6 + kBypassW,
                  hdr.bottom - 3);
        SetHighColor(d.bypassed ? MixColor(ColMute(), ColHeaderHi(), 0.35f)
                                : ColHeaderHi());
        FillRect(byp);
        SetHighColor(ColGrid());
        StrokeRect(byp);
        SetHighColor(d.bypassed ? ColBackground() : ColTextDim());
        DrawString("Byp", BPoint(byp.left + 14, byp.bottom - 5));
        fHits.push_back({ (int)i, 11, 0, byp, 0, 0 });   // kind 11 = bypass

        // Preset box, where there is a plugin to ask for presets. An LV2 insert
        // whose URI resolves has a preset list (its bundles' plus the user's);
        // a built-in does not -- "preset" for those is what the Add menu
        // already offers, and a box that opened an empty menu would be a lie.
        float afterByp = byp.right + 8;
#ifdef DAW_HAVE_LV2
        if (d.type == EffectType::Lv2 && !d.pluginName.empty()
            && Lv2Host::Instance().Find(d.pluginName) != nullptr) {
            BRect pb(afterByp, hdr.top + 3, afterByp + kPresetW, hdr.bottom - 3);
            SetHighColor(ColHeaderHi()); FillRect(pb);
            SetHighColor(ColGrid());     StrokeRect(pb);
            SetHighColor(ColText());
            DrawString("Preset", BPoint(pb.left + 6, pb.bottom - 5));
            SetHighColor(ColTextDim());
            DrawString("v", BPoint(pb.right - 10, pb.bottom - 5));
            fHits.push_back({ (int)i, 13, 0, pb, 0, 0 });   // kind 13 = presets
            afterByp = pb.right + 8;
        }
#endif

        SetHighColor(ColTextDim());
        DrawString("Mix", BPoint(afterByp, hdr.bottom - 6));
        BRect mixR(afterByp + StringWidth("Mix") + 6, hdr.top + 5,
                   panel.right - 8 - kMixValW, hdr.bottom - 5);
        if (mixR.Width() > 8) {
            SetHighColor(ColHeaderHi()); FillRect(mixR);
            SetHighColor(ColGrid());     StrokeRect(mixR);
            const float mt = ClampFxMix(d.mix);
            BRect fill(mixR.left + 1, mixR.top + 1,
                       mixR.left + 1 + (mixR.Width() - 2) * mt, mixR.bottom - 1);
            if (fill.right > fill.left) {
                SetHighColor(ColAccent()); FillRect(fill);
            }
            // kind 12: an absolute horizontal drag across THIS rect, so the rect
            // is what the drag maps against (the same contract as kind 9).
            fHits.push_back({ (int)i, 12, 0, mixR, 0.0f, 1.0f });
        }
        char mixb[16];
        std::snprintf(mixb, sizeof mixb, "%.0f%%", ClampFxMix(d.mix) * 100.0f);
        SetHighColor(ColTextDim());
        DrawString(mixb, BPoint(panel.right - kMixValW - 2, hdr.bottom - 6));

        float knobTop = panel.top + kTitleH + kHeaderH + 4;
        if (d.type == EffectType::Eq) {
            DrawEqGraph(BRect(panel.left + 6, knobTop, panel.right - 6,
                              knobTop + kGraphH - 6), d, (int)i);
            knobTop += kGraphH;
        } else if (d.type == EffectType::Compressor) {
            DrawCompCurve(BRect(panel.left + 6, knobTop, panel.right - 6,
                                knobTop + kGraphH - 6), d, (int)i);
            knobTop += kGraphH;
        } else if (d.type == EffectType::Reverb) {
            // Reverb type dropdown (Classic / Plate / Hall / FDN).
            const int algo = (int)(d.p(2) + 0.5f);
            const char* nm = algo == 1 ? "Plate" : algo == 2 ? "Hall"
                           : algo == 3 ? "FDN" : "Classic";
            BRect sel(panel.left + 6, knobTop + 2, panel.right - 6, knobTop + 22);
            SetHighColor(ColHeaderHi()); FillRect(sel);
            SetHighColor(ColGrid());     StrokeRect(sel);
            SetHighColor(ColTextDim());
            DrawString("Type:", BPoint(sel.left + 8, sel.bottom - 6));
            SetHighColor(ColAccent());
            DrawString(nm, BPoint(sel.left + 52, sel.bottom - 6));
            SetHighColor(ColText());
            DrawString("v", BPoint(sel.right - 14, sel.bottom - 6));   // dropdown arrow
            fHits.push_back({ (int)i, 7, 0, sel, 0, 0 });   // kind 7 = reverb type
            knobTop += kSelH;
        } else if (d.type == EffectType::Delay) {
            // Sync selector: "Free" (manual Time knob) or a tempo note-division.
            const bool sync = d.p(3) >= 0.5f;
            const char* nm = sync ? Delay::DivisionName((int)(d.p(4) + 0.5f))
                                  : "Free";
            BRect sel(panel.left + 6, knobTop + 2, panel.right - 6, knobTop + 22);
            SetHighColor(ColHeaderHi()); FillRect(sel);
            SetHighColor(ColGrid());     StrokeRect(sel);
            SetHighColor(ColTextDim());
            DrawString("Sync:", BPoint(sel.left + 8, sel.bottom - 6));
            SetHighColor(ColAccent());
            DrawString(nm, BPoint(sel.left + 52, sel.bottom - 6));
            SetHighColor(ColText());
            DrawString("v", BPoint(sel.right - 14, sel.bottom - 6));
            fHits.push_back({ (int)i, 8, 0, sel, 0, 0 });   // kind 8 = delay sync
            knobTop += kSelH;
        }

        // External sidechain source (package 05). A row of its own, BELOW
        // whatever the type drew above it — deliberately not another arm of the
        // if/else above, where a Compressor would never reach it (its own arm
        // matches first) and its panel would show the height without the row.
        // The label is accent-coloured when a key is routed; with no source
        // picked the insert detects its own input as it always has.
        if (EffectTakesSidechain(d)) {
            BRect sel(panel.left + 6, knobTop + 2, panel.right - 6, knobTop + 22);
            SetHighColor(ColHeaderHi()); FillRect(sel);
            SetHighColor(ColGrid());     StrokeRect(sel);
            SetHighColor(ColTextDim());
            DrawString("Key:", BPoint(sel.left + 8, sel.bottom - 6));
            SetHighColor(d.sidechainSource == kInvalidTrackId ? ColTextDim()
                                                             : ColAccent());
            BString keyLbl(KeySourceName(d.sidechainSource));
            TruncateString(&keyLbl, B_TRUNCATE_END, sel.Width() - 72.0f);
            DrawString(keyLbl.String(), BPoint(sel.left + 52, sel.bottom - 6));
            SetHighColor(ColText());
            DrawString("v", BPoint(sel.right - 14, sel.bottom - 6));   // dropdown
            fHits.push_back({ (int)i, 14, 0, sel, 0, 0 });   // kind 14 = key source
            knobTop += kSelH;
        }

        if (UsesParamList(d)) {
            // Generic parameter list: label, slider, value -- one row each, for
            // however many the plugin exposes.
            const std::vector<HostParam> hp = HostParamsFor(d);
            if (hp.empty()) {
                SetHighColor(ColTextDim());
                DrawString("No parameters (plugin not available)",
                           BPoint(panel.left + 10, knobTop + 15));
            }
            float ry = knobTop;
            for (size_t pi = 0; pi < hp.size(); pi++) {
                const HostParam& p = hp[pi];
                const float val = d.p(pi);
                MidiBinding target;
                target.target = MidiTarget::FxParam;
                target.track = fTrack;
                target.fxIndex = (int)i;
                target.slot = (int)pi;
                const MidiBinding* bound = fMidiLearnAllowed
                    ? FindMidiBinding(fMidiLearn, target) : nullptr;
                const bool armedHere = fMidiLearnAllowed && fLearnArmed
                    && SameMidiTarget(fLearnTarget, target);
                float labelLeft = panel.left + 10;
                const float labelW = kParamLabelW - 6.0f;
                if (bound || armedHere) {
                    const float bw = MidiLearnBadgeWidth();
                    const BRect br(labelLeft, ry + 5, labelLeft + bw,
                                   ry + 5 + MidiLearnBadgeHeight());
                    const std::string label =
                        MidiLearnBadgeText(bound, armedHere);
                    DrawMidiLearnBadge(this, br, label.c_str(), armedHere);
                    labelLeft += bw + 4.0f;
                }
                if (armedHere) {
                    SetHighColor(ColAccent());
                    StrokeRect(BRect(panel.left + 3, ry + 1, panel.right - 3,
                                     ry + kParamRowH - 1));
                }

                BString lbl(p.name);
                TruncateString(&lbl, B_TRUNCATE_END,
                               std::max(8.0f, labelW - (labelLeft - (panel.left + 10))));
                SetHighColor(ColText());
                DrawString(lbl.String(), BPoint(labelLeft, ry + 15));

                BRect tr(panel.left + 10 + kParamLabelW, ry + 5,
                         panel.right - 10 - kParamValW, ry + kParamRowH - 9);
                if (tr.Width() > 8) {
                    SetHighColor(ColHeaderHi()); FillRect(tr);
                    SetHighColor(ColGrid());     StrokeRect(tr);
                    float t = (p.mx > p.mn) ? (val - p.mn) / (p.mx - p.mn) : 0.0f;
                    if (t < 0) t = 0; if (t > 1) t = 1;
                    BRect fill(tr.left + 1, tr.top + 1,
                               tr.left + 1 + (tr.Width() - 2) * t, tr.bottom - 1);
                    if (fill.right > fill.left) {
                        SetHighColor(ColAccent()); FillRect(fill);
                    }
                    // The handle. Without it the row at its minimum -- which is
                    // where most parameters of a fresh insert sit -- was an
                    // empty trough that said nothing about where the value was
                    // or that it could be dragged at all (M1.4 leftover).
                    {
                        const float hw = Themed(3.0f);
                        float hx = tr.left + 1 + (tr.Width() - 2) * t;
                        if (hx - hw < tr.left + 1) hx = tr.left + 1 + hw;
                        if (hx + hw > tr.right - 1) hx = tr.right - 1 - hw;
                        BRect handle(hx - hw, tr.top + 1, hx + hw, tr.bottom - 1);
                        SetHighColor(ColText());
                        FillRoundRect(handle, Themed(2.0f), Themed(2.0f));
                        SetHighColor(ColBtnBorder());
                        StrokeRoundRect(handle, Themed(2.0f), Themed(2.0f));
                    }
                    // kind 9: a horizontal drag across THIS rect, so the rect
                    // is what the drag has to map against (see MouseDown).
                    fHits.push_back({ (int)i, 9, (int)pi, tr, p.mn, p.mx });
                }

                // The value as text (package 52): the scale point's own name
                // where the plugin declared one ("Lowpass" rather than "2"), the
                // number otherwise, and the unit the port name declares
                // ("440 Hz"). ParamDisplay.h owns the rules and is host-tested;
                // this is the only place they are drawn.
                const std::string text = ParamValueText(
                    val, p.isInteger, p.mn, p.mx, p.unit, p.scalePoints,
                    p.scalePointNames);
                SetHighColor(ColTextDim());
                BString valText(text.c_str());
                TruncateString(&valText, B_TRUNCATE_END, kParamValW - 2.0f);
                DrawString(valText.String(),
                           BPoint(panel.right - kParamValW - 2, ry + 15));
                ry += kParamRowH;
            }
        } else {
            // Knob row.
            const std::vector<KnobDef> knobs = KnobsForDesc(d);
            float kx = panel.left + 8;
            for (const KnobDef& k : knobs) {
                BRect kr(kx, knobTop, kx + kKnobW, knobTop + kKnobH);
                MidiBinding target;
                target.target = MidiTarget::FxParam;
                target.track = fTrack;
                target.fxIndex = (int)i;
                target.slot = k.slot;
                const MidiBinding* bound = fMidiLearnAllowed
                    ? FindMidiBinding(fMidiLearn, target) : nullptr;
                const bool armedHere = fMidiLearnAllowed && fLearnArmed
                    && SameMidiTarget(fLearnTarget, target);
                const std::string label =
                    MidiLearnBadgeText(bound, armedHere);
                DrawKnob(kr, k.label, d.p((size_t)k.slot), k.mn, k.mx,
                         label.empty() ? nullptr : label.c_str(), armedHere);
                fHits.push_back({ (int)i, 0, k.slot, kr, k.mn, k.mx });
                kx += kKnobW + 4;
            }
        }
    }

    if (fFocus >= 0) return;   // a single-insert view has nothing to add to

    // ONE button, opening the searchable browser. It used to be a button per
    // available effect, which does not survive a real plugin collection: the
    // column sits below the chain, so a single 26-parameter plugin pushed every
    // add button off the visible area.
    const float ay = PanelTop(fChain.size());
    BRect b(kPanelPad, ay, w - kPanelPad, ay + 22);
    SetHighColor(ColHeaderHi()); FillRect(b);
    SetHighColor(ColGrid());     StrokeRect(b);
    SetHighColor(ColAccent());
    DrawString("Add Effect...", BPoint(b.left + 10, b.bottom - 6));
    fHits.push_back({ 0, 4, 0, b, 0, 0 });   // kind 4 = open the browser
}

// --- interaction ----------------------------------------------------------

int EffectsView::HitTest(BPoint where, Hit* out) const {
    for (const Hit& h : fHits)
        if (h.rect.Contains(where)) { *out = h; return h.kind; }
    return -1;
}

static EffectDesc MakeDefault(EffectType t) {
    switch (t) {
        case EffectType::Delay:      return DelayDesc();
        case EffectType::Reverb:     return DuskPlateDesc();   // type via dropdown
        case EffectType::Compressor: return CompressorDesc();
        case EffectType::Saturator:  return SaturatorDesc();
        case EffectType::Gate:       return GateDesc();
        case EffectType::Widener:    return WidenerDesc();
        case EffectType::Limiter:    return LimiterDesc();
        case EffectType::Eq:
        default:                     return EqDesc();
    }
}

#ifdef DAW_HAVE_LV2
// Write a preset onto a descriptor: its control-port values (grown to reach
// every slot it names) and its state. One place, so the values and the state a
// preset carries can never be applied half-way -- a preset whose knobs moved
// but whose patch did not would be a wrong sound, not a partial one.
static void ApplyPresetToDesc(EffectDesc& d, const Lv2PresetInfo& p) {
    for (const std::pair<int, float>& sv : p.params) {
        if (sv.first < 0) continue;
        if ((int)d.params.size() <= sv.first)
            d.params.resize((size_t)sv.first + 1, 0.0f);
        d.params[(size_t)sv.first] = sv.second;
    }
    d.state = p.state;
}
#endif

// Public: build a fresh insert for `type`. Shared by the effects editor and the
// channel strip, because the defaults rule below is a trap worth encoding once.
EffectDesc MakeInsertDesc(EffectType type, const std::string& pluginId) {
    if (!EffectHasPluginName(type)) return MakeDefault(type);

    EffectDesc d;
    d.type       = type;
    d.pluginName = pluginId;
    // Seed the HOST's own port defaults, never zeros. LV2 plugins routinely
    // expose an `Enabled` control defaulting to 1, so a zero-filled descriptor
    // inserts a plugin that renders silence -- indistinguishable, to the user,
    // from a broken host. Leaving params empty would also work (the factory then
    // applies port defaults itself), but seeding them means the editor shows the
    // real values immediately instead of zeros.
    for (const HostParam& p : HostParamsFor(d)) d.params.push_back(p.def);
    return d;
}

// The external-sidechain source menu: "None" plus every candidate track. The
// choice sets BOTH the descriptor's source and its appended extKey slot (the
// toggle the detector reads), then commits through the normal kMsgApplyFx
// snapshot — the same path a knob takes, so the edit is one undoable change.
// The engine treats a source change as STRUCTURAL (the graph edges move), so
// this is one of the edits that legitimately rebuilds rather than pushing.
void EffectsView::PickKeySource(int effect, BPoint where) {
    if (effect < 0 || effect >= (int)fChain.size()) return;
    EffectDesc& d = fChain[(size_t)effect];
    if (!EffectTakesSidechain(d)) return;

    BPopUpMenu* menu = new BPopUpMenu("key", false, false);
    BMenuItem* none = new BMenuItem("None", nullptr);
    if (d.sidechainSource == kInvalidTrackId) none->SetMarked(true);
    menu->AddItem(none);
    for (const auto& ks : fKeySources) {
        BMenuItem* it = new BMenuItem(ks.second.c_str(), nullptr);
        if (ks.first == d.sidechainSource) it->SetMarked(true);
        menu->AddItem(it);
    }
    BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
    if (sel) {
        const int idx = menu->IndexOf(sel);
        EnsureParamSlot(d, kExtKeySlot);
        if (idx == 0) {
            d.sidechainSource = kInvalidTrackId;
            d.params[(size_t)kExtKeySlot] = 0.0f;
        } else if (idx > 0 && idx <= (int)fKeySources.size()) {
            d.sidechainSource = fKeySources[(size_t)idx - 1].first;
            d.params[(size_t)kExtKeySlot] = 1.0f;
        }
        Apply(); Invalidate();
    }
    delete menu;
}

void EffectsView::MouseDown(BPoint where) {
    Hit h;
    const int kind = HitTest(where, &h);
    if (kind < 0) return;

    // Right-click a parameter (a knob or a generic parameter row): the menu
    // carries the automation toggle (knobs only, the pre-existing action) and
    // MIDI Learn / Forget (spec 63). No MIDI-learn items on the master chain.
    int32 buttons = 0;
    if (BMessage* m = Window() ? Window()->CurrentMessage() : nullptr)
        m->FindInt32("buttons", &buttons);
    if ((buttons & B_SECONDARY_MOUSE_BUTTON) && (kind == 0 || kind == 9)
        && h.effect >= 0 && h.effect < (int)fChain.size()) {
        MidiBinding target;
        target.target = MidiTarget::FxParam;
        target.track = fTrack;
        target.fxIndex = h.effect;
        target.slot = h.slot;
        const MidiBinding* bound = fMidiLearnAllowed
            ? FindMidiBinding(fMidiLearn, target) : nullptr;
        const bool armedHere = fMidiLearnAllowed && fLearnArmed
            && SameMidiTarget(fLearnTarget, target);

        BPopUpMenu* menu = new BPopUpMenu("param", false, false);
        BMenuItem* autoItem = nullptr;
        if (kind == 0) {
            autoItem = new ThemedMenuItem("Toggle Automation", nullptr);
            menu->AddItem(autoItem);
            menu->AddSeparatorItem();
        }
        BMenuItem* learnItem = nullptr;
        BMenuItem* forgetItem = nullptr;
        if (fMidiLearnAllowed) {
            learnItem = new ThemedMenuItem(
                armedHere ? "MIDI Learn (listening)" : "MIDI Learn", nullptr);
            menu->AddItem(learnItem);
            forgetItem = new ThemedMenuItem("Forget MIDI Learn", nullptr);
            forgetItem->SetEnabled(bound != nullptr);
            menu->AddItem(forgetItem);
        }
        if (autoItem == nullptr && learnItem == nullptr) {
            delete menu;
            return;
        }
        BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
        if (sel != nullptr && sel == autoItem) {
            BMessage m(kMsgToggleFxAuto);
            m.AddInt64("track", (int64)fTrack);
            m.AddInt32("fx", h.effect);
            m.AddInt32("slot", h.slot);
            m.AddFloat("val", fChain[h.effect].p((size_t)h.slot));
            fApply.SendMessage(&m);
        } else if (sel != nullptr && sel == learnItem) {
            SendMidiLearnArm(fApply, target);
        } else if (sel != nullptr && sel == forgetItem) {
            SendMidiLearnForget(fApply, target);
        }
        delete menu;
        return;
    }

    // Double-clicking a parameter slider restores the plugin's own default for
    // that port -- the only way back to it once a value has been dragged, since
    // a generic list has no per-parameter menu.
    int32 clicks = 0;
    if (BMessage* m = Window() ? Window()->CurrentMessage() : nullptr)
        m->FindInt32("clicks", &clicks);
    // Double-clicking the wet/dry slider restores fully wet, the value every
    // insert starts at -- the same "back to the default" gesture as a parameter.
    if (kind == 12 && clicks > 1
        && h.effect >= 0 && h.effect < (int)fChain.size()) {
        fChain[h.effect].mix = 1.0f;
        fDragEffect = -1;              // the dbl-click is not also a drag
        Apply(); Invalidate();
        return;
    }
    if (kind == 9 && clicks > 1
        && h.effect >= 0 && h.effect < (int)fChain.size()) {
        EffectDesc& d = fChain[h.effect];
        const std::vector<HostParam> hp = HostParamsFor(d);
        if (h.slot >= 0 && h.slot < (int)hp.size()) {
            EnsureParamSlot(d, h.slot);
            d.params[(size_t)h.slot] = hp[(size_t)h.slot].def;
            fDragEffect = -1;          // the dbl-click is not also a drag
            Apply(); Invalidate();
        }
        return;
    }
    // ... and the same gesture for the two control kinds that never had it
    // (package 52): a built-in KNOB (kind 0) and an EQ band HANDLE (kind 5).
    // Their defaults are the descriptor's own -- MakeDefault(type) builds the
    // insert the Add menu would, and EqDesc() is the band's factory setting --
    // so "reset" means the same thing here as it does for a plugin port.
    if (kind == 0 && clicks > 1
        && h.effect >= 0 && h.effect < (int)fChain.size()) {
        EffectDesc& d = fChain[h.effect];
        const EffectDesc def = MakeDefault(d.type);
        EnsureParamSlot(d, h.slot);
        if ((size_t)h.slot < def.params.size())
            d.params[(size_t)h.slot] = def.params[(size_t)h.slot];
        fDragEffect = -1;
        Apply(); Invalidate();
        return;
    }
    if (kind == 5 && clicks > 1
        && h.effect >= 0 && h.effect < (int)fChain.size()) {
        EffectDesc& d = fChain[h.effect];
        const EffectDesc def = EqDesc();
        if (h.slot >= 0 && h.slot < 5) {
            EnsureParamSlot(d, h.slot * 3 + 2);   // freq, gain and Q together
            for (int k = 0; k < 3; k++) {
                const size_t to = (size_t)(h.slot * 3 + k);
                if (to < def.params.size()) d.params[to] = def.params[to];
            }
        }
        fDragEffect = -1;
        Apply(); Invalidate();
        return;
    }

    switch (kind) {
        case 11:  // bypass: a discrete toggle, committed on the click
            if (h.effect >= 0 && h.effect < (int)fChain.size()) {
                EffectDesc& d = fChain[h.effect];
                d.bypassed = !d.bypassed;
                Apply(); Invalidate();
            }
            break;
        case 12:  // wet/dry: absolute drag across its track, committed on release
        case 0:   // knob: begin a vertical drag
        case 9:   // plugin parameter slider: horizontal drag across its track
        case 5: { // eq handle: 2D drag
            fDragEffect = h.effect; fDragSlot = h.slot; fDragKind = kind;
            fDragMin = h.min; fDragMax = h.max;
            fDragRect = h.rect;
            fDragInteger = false;
            fDragToggled = false;
            fDragScalePoints.clear();
            if (kind == 9 && h.effect >= 0 && h.effect < (int)fChain.size()) {
                const std::vector<HostParam> hp = HostParamsFor(fChain[h.effect]);
                if (h.slot >= 0 && h.slot < (int)hp.size()) {
                    const HostParam& p = hp[(size_t)h.slot];
                    fDragInteger = p.isInteger;
                    fDragToggled = p.isToggled;
                    if (p.scalePoints) fDragScalePoints = *p.scalePoints;
                }
            }
            fDragStart = where;
            fDragStartVal = (fDragEffect >= 0 && fDragEffect < (int)fChain.size())
                            ? fChain[fDragEffect].p((size_t)fDragSlot) : 0;
            // The EQ handle's OTHER axis (its gain): the band index names the
            // freq slot, so the gain has to be taken here, before the gesture
            // starts writing it.
            fDragStartValY =
                (kind == 5 && fDragEffect >= 0 && fDragEffect < (int)fChain.size())
                    ? fChain[fDragEffect].p((size_t)(fDragSlot * 3 + 1)) : 0;
            fDragLastVal = fDragStartVal;
            // Automation write/touch/latch (62): a knob or parameter-slider
            // drag reports its touch and value; the EQ handle writes two
            // slots and is deliberately not an automation target here.
            if ((kind == 0 || kind == 9) && fDragEffect >= 0)
                SendAutoTouch(fApply, (int64)fTrack, kAutoTargetFx,
                              fDragEffect, fDragSlot, true, fDragStartVal);
            SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
            break;
        }
        case 1: case 2: {   // up / down reorder
            const int j = h.effect + (kind == 1 ? -1 : 1);
            if (h.effect >= 0 && h.effect < (int)fChain.size()
                && j >= 0 && j < (int)fChain.size()) {
                std::swap(fChain[h.effect], fChain[j]);
                Apply(); Invalidate();
            }
            break;
        }
        case 6:   // FFT analyzer on/off
            fFftOn = !fFftOn;
            Invalidate();
            break;
        case 14:  // external sidechain source
            PickKeySource(h.effect, where);
            break;
        case 7: {   // reverb type dropdown
            if (h.effect < 0 || h.effect >= (int)fChain.size()) break;
            BPopUpMenu* menu = new BPopUpMenu("type", false, false);
            const char* names[4] = { "Classic", "Plate", "Hall",
                                     "FDN" };
            EffectDesc& d = fChain[h.effect];
            const int cur = (int)(d.p(2) + 0.5f);
            for (int a = 0; a < 4; a++) {
                BMenuItem* it = new ThemedMenuItem(names[a], nullptr);
                if (a == cur) it->SetMarked(true);
                menu->AddItem(it);
            }
            BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
            if (sel) {
                const int a = menu->IndexOf(sel);
                if (d.params.size() < 5) d.params.resize(5, 0.0f);
                if (d.params[3] <= 0.0f) d.params[3] = 2.6f;  // decay default
                d.params[2] = (float)a;
                Apply(); Invalidate();
            }
            delete menu;
            break;
        }
        case 8: {   // delay sync / division dropdown
            if (h.effect < 0 || h.effect >= (int)fChain.size()) break;
            EffectDesc& d = fChain[h.effect];
            if (d.params.size() < 5) d.params.resize(5, 0.0f);
            const bool sync = d.p(3) >= 0.5f;
            const int  curDiv = (int)(d.p(4) + 0.5f);
            BPopUpMenu* menu = new BPopUpMenu("sync", false, false);
            BMenuItem* free = new ThemedMenuItem("Free", nullptr);
            if (!sync) free->SetMarked(true);
            menu->AddItem(free);
            for (int a = 0; a < Delay::kDivisionCount; a++) {
                BMenuItem* it = new ThemedMenuItem(Delay::DivisionName(a), nullptr);
                if (sync && a == curDiv) it->SetMarked(true);
                menu->AddItem(it);
            }
            BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
            if (sel) {
                const int idx = menu->IndexOf(sel);
                if (idx == 0) { d.params[3] = 0.0f; }             // Free
                else { d.params[3] = 1.0f; d.params[4] = (float)(idx - 1); }
                Apply(); Invalidate();
            }
            delete menu;
            break;
        }
        case 3:   // remove
            if (h.effect >= 0 && h.effect < (int)fChain.size()) {
                fChain.erase(fChain.begin() + h.effect);
                Apply();
                // fFocus is a chain INDEX, so erasing shifts what it names.
                // Left alone it either points at a different insert or past the
                // end, and Draw's `(int)i != fFocus` filter then matches nothing
                // and renders an empty window.
                if (fFocus >= 0) {
                    if (h.effect == fFocus) {
                        // The insert this window exists to edit is gone.
                        if (BWindow* w = Window()) w->PostMessage(B_QUIT_REQUESTED);
                        return;
                    }
                    if (h.effect < fFocus) fFocus--;
                }
                Invalidate(); UpdateScrollRange();
            }
            break;
        case 4:   // "Add Effect..." -> open the browser; it posts the choice back
            OpenBrowser();
            break;
#ifdef DAW_HAVE_LV2
        case 13: {   // preset menu: list the plugin's presets, load one, save one
            if (h.effect < 0 || h.effect >= (int)fChain.size()) break;
            EffectDesc& d = fChain[h.effect];
            const std::vector<Lv2PresetInfo> presets =
                Lv2Host::Instance().Presets(d.pluginName);

            BPopUpMenu* menu = new BPopUpMenu("preset", false, false);
            std::vector<BMenuItem*> presetItems;   // IndexOf counts separators
            for (const Lv2PresetInfo& p : presets) {
                BMenuItem* it = new ThemedMenuItem(p.name.c_str(), nullptr);
                presetItems.push_back(it);
                menu->AddItem(it);
            }
            if (presets.empty()) {
                BMenuItem* none = new ThemedMenuItem("No presets yet", nullptr);
                none->SetEnabled(false);
                menu->AddItem(none);
            }
            menu->AddSeparatorItem();
            BMenuItem* save = new ThemedMenuItem("Save Preset...", nullptr);
            menu->AddItem(save);

            BMenuItem* sel = menu->Go(ConvertToScreen(where), false, true);
            if (sel == save) {
                // The name prompt is MainWindow's to open (windows belong to
                // its thread), and its answer names the insert by INDEX so
                // MainWindow resolves it against the model.
                BMessage ask(kMsgFxPresetPrompt);
                ask.AddInt64("track", (int64)fTrack);
                ask.AddInt64("aux", (int64)h.effect);
                fApply.SendMessage(&ask);
            } else if (sel) {
                size_t which = presetItems.size();
                for (size_t k = 0; k < presetItems.size(); k++)
                    if (presetItems[k] == sel) { which = k; break; }
                if (which < presets.size()) {
                    // Through Apply() like every other edit here: the whole
                    // chain, one undoable SetFxCommand.
                    ApplyPresetToDesc(d, presets[which]);
                    Apply();
                    Invalidate();
                }
            }
            delete menu;
            break;
        }
        case 10: {   // open the plugin's own editor
            if (h.effect < 0 || h.effect >= (int)fChain.size()) break;
            // Asked for by INDEX, and opened by MainWindow: this view's fChain
            // is a snapshot taken when it opened, so the insert at this index
            // here need not be the one at this index in the model -- and a live
            // editor writes to its insert by index. MainWindow resolves it
            // against the model, which also decides whether there is a native
            // editor at all. If not, this panel simply stays as it is.
            BMessage open(kMsgOpenFxEditor);
            open.AddInt64("track", (int64)fTrack);
            open.AddInt32("fx", h.effect);
            fApply.SendMessage(&open);
            break;
        }
#endif
    }
}

void EffectsView::MouseMoved(BPoint where, uint32 transit, const BMessage*) {
    // Hover (package 52): with no drag in flight, the EQ band under the pointer
    // is the ACTIVE band, and the graph prints its numbers. It used to do
    // nothing at all outside a drag, so a band's freq/gain/Q were unreadable
    // while you were deciding where to put them.
    if (fDragEffect < 0) {
        int band = -1, eff = -1;
        for (const Hit& h : fHits) {
            if (h.kind != 5 || !h.rect.Contains(where)) continue;
            band = h.slot; eff = h.effect;
            break;
        }
        const bool changed = (band != fHoverBand || eff != fHoverEffect);
        fHoverBand = band;
        fHoverEffect = eff;
        if (changed) Invalidate();
        // Leave the leave-transit case alone: the caller scrolls the panel.
        if (transit == B_ENTERED_VIEW || transit == B_INSIDE_VIEW
            || transit == B_EXITED_VIEW)
            return;
        return;
    }
    if (fDragEffect >= (int)fChain.size()) return;
    // Shift is the fine rate on every drag path (package 52), the same gesture
    // the wheel has had since M1.3: a knob, a parameter slider and the EQ
    // handle all divide their rate by ten while it is held.
    const float fine = (modifiers() & B_SHIFT_KEY) != 0 ? 0.1f : 1.0f;
    EffectDesc& d = fChain[fDragEffect];
    // Push the changed param straight to the running engine so the effect
    // responds live while dragging (mixing feel); commit is on mouse-up.
    auto live = [&](int slot, float v) {
        BMessage m(kMsgFxLive);
        m.AddInt64("track", (int64)fTrack);
        m.AddInt32("fx", fDragEffect);
        m.AddInt32("slot", slot);
        m.AddFloat("val", v);
        fApply.SendMessage(&m);
    };
    auto setP = [&](int slot, float v) {
        EnsureParamSlot(d, slot);
        d.params[slot] = v;
        live(slot, v);
        if (fDragKind == 0 || fDragKind == 9) {
            fDragLastVal = v;
            SendAutoTouch(fApply, (int64)fTrack, kAutoTargetFx, fDragEffect,
                          slot, true, v);
        }
    };
    if (fDragKind == 12) {   // wet/dry: x across the track, live preview
        const float t = DragFraction(where.x, fDragRect.left, fDragRect.Width(),
                                     fDragStart.x, fine);
        d.mix = ClampFxMix(t);
        // The engine holds each insert's wet/dry as its own atomic (not a
        // numbered param slot), so the live preview needs its own message. Every
        // other row in this panel sounds while it moves; this one waited for
        // the release (package 52).
        BMessage m(kMsgFxLiveMix);
        m.AddInt64("track", (int64)fTrack);
        m.AddInt32("fx", fDragEffect);
        m.AddFloat("mix", d.mix);
        fApply.SendMessage(&m);
        Invalidate();
        return;
    }
    if (fDragKind == 0) {   // knob: vertical drag over ~160 px = full range
        const float dv = (fDragStart.y - where.y) / 160.0f * (fDragMax - fDragMin)
                       * fine;
        float v = fDragStartVal + dv;
        if (v < fDragMin) v = fDragMin; if (v > fDragMax) v = fDragMax;
        setP(fDragSlot, v);
    } else if (fDragKind == 9) {   // parameter slider: x across the track
        const float t = DragFraction(where.x, fDragRect.left, fDragRect.Width(),
                                     fDragStart.x, fine);
        float v = fDragMin + t * (fDragMax - fDragMin);
        // Coerce through the SAME function the host uses, so the value shown and
        // the value the plugin receives cannot disagree -- and so a toggle gets
        // an endpoint and an enumeration gets one of its declared points rather
        // than any whole number that happens to lie in range.
        v = ClampLv2Param(v, fDragMin, fDragMax, true, true,
                          fDragInteger, fDragToggled,
                          fDragScalePoints.empty() ? nullptr : &fDragScalePoints);
        setP(fDragSlot, v);
    } else if (fDragKind == 5) {   // eq handle: x -> freq (log), y -> gain
        // Recover the graph rect for this effect to map coordinates. Must match
        // the `knobTop` Draw computes, header included.
        const float top = PanelTop((size_t)fDragEffect) + kTitleH + kHeaderH + 4;
        BRect r(kPanelPad + 6, top, Bounds().Width() - kPanelPad - 6, top + kGraphH - 6);
        const double lo = std::log10(20.0), hi = std::log10(20000.0);
        // The pointer's own delta, in the graph's two axes, with Shift for a
        // fine rate: grabbing a handle never makes it jump, and a narrow
        // freq/Q placement is possible without a pixel-perfect hand.
        const float tf = DragFraction(where.x, r.left, r.Width(), fDragStart.x, fine);
        const float freq = (float)std::pow(10.0, lo + tf * (hi - lo));
        const float gAt = 18.0f - (where.y - r.top) / r.Height() * 36.0f;
        const float gAt0 = 18.0f - (fDragStart.y - r.top) / r.Height() * 36.0f;
        float gain = fDragStartValY + (gAt - gAt0) * fine;
        if (gain < -18) gain = -18; if (gain > 18) gain = 18;
        setP(fDragSlot * 3, freq);
        setP(fDragSlot * 3 + 1, gain);
    }
    Invalidate();   // live preview; commit (one undo step) on mouse-up
}

void EffectsView::MouseUp(BPoint) {
    if (fDragEffect >= 0) {
        if (fDragKind == 0 || fDragKind == 9)
            SendAutoTouch(fApply, (int64)fTrack, kAutoTargetFx, fDragEffect,
                          fDragSlot, false, fDragLastVal);
        Apply();   // commit the drag as one undoable change
    }
    fDragEffect = fDragSlot = fDragKind = -1;
    // The gesture is over but the pointer has not moved yet, so the hover state
    // still names the handle that was dragged -- which is what keeps its numbers
    // on screen until the pointer leaves (package 52).
}

// A wheel gesture has no mouse-up to commit on, so fold its notches into ONE
// undoable edit: every notch previews live and restarts this timer, and the
// commit fires once the wheel goes quiet. (SetFxCommand deliberately does not
// coalesce — it assumes one command per gesture — so committing per notch would
// push a separate undo step for every click of the wheel.)
void EffectsView::ScheduleCommit() {
    BMessage m(kMsgFxCommit);
    // Construct before destroying, so a throwing allocation can't leave fCommit
    // dangling for the destructor to delete a second time.
    BMessageRunner* next = new BMessageRunner(BMessenger(this), &m,
                                              kWheelCommitDelay, 1);
    delete fCommit;                  // restart: only the last notch commits
    fCommit = next;
}

// Wheel over a control edits it instead of scrolling the panel list. Over a knob
// it nudges that knob; over an EQ band handle it nudges that band's Q — the one
// band parameter the 2D graph drag can't reach (drag is freq x gain), so the
// wheel completes the gesture without leaving the curve.
bool EffectsView::WheelAdjust(BPoint where, float dy) {
    Hit h;
    const int kind = HitTest(where, &h);
    int   slot = -1;
    float mn = 0.0f, mx = 1.0f;
    if (kind == 0) {              // knob: its own drawn range
        // A knob's hit cell is deliberately much larger than the dial so that
        // click-drag is forgiving. The wheel must not be: that cell is mostly
        // blank panel, and claiming it would turn an ordinary scroll past the
        // knob row into a silent parameter change. Require the drawn dial.
        const float cx = (h.rect.left + h.rect.right) * 0.5f;
        const float cy = h.rect.top + kDialCy;
        const float ox = where.x - cx, oy = where.y - cy;   // offset from centre
        const float reach = kDialR + kDialTick;
        if (ox * ox + oy * oy > reach * reach) return false;
        slot = h.slot; mn = h.min; mx = h.max;
    } else if (kind == 9) {       // plugin parameter slider
        slot = h.slot; mn = h.min; mx = h.max;
    } else if (kind == 5) {       // EQ band handle -> that band's Q
        slot = h.slot * 3 + 2;
        FxParamRange(EffectType::Eq, slot, &mn, &mx);
    } else {
        return false;             // empty panel space: let the list scroll
    }
    if (h.effect < 0 || h.effect >= (int)fChain.size() || mx <= mn) return false;

    EffectDesc& d = fChain[h.effect];
    EnsureParamSlot(d, slot);
    const float step = (mx - mn)
                     / ((modifiers() & B_SHIFT_KEY) ? kWheelFine : kWheelCoarse);
    // Wheel-up is a negative delta; negate so up raises, matching the knobs'
    // drag-up-to-raise feel.
    float v = d.params[(size_t)slot] - dy * step;
    if (v < mn) v = mn; if (v > mx) v = mx;
    if (v == d.params[(size_t)slot]) return true;   // already at the rail
    d.params[(size_t)slot] = v;

    // Same live path as a knob drag: the running engine hears it immediately.
    BMessage live(kMsgFxLive);
    live.AddInt64("track", (int64)fTrack);
    live.AddInt32("fx", h.effect);
    live.AddInt32("slot", slot);
    live.AddFloat("val", v);
    fApply.SendMessage(&live);

    ScheduleCommit();
    Invalidate();
    return true;
}

// Open the searchable plugin browser. It runs its own looper and posts
// kMsgPluginChosen back to this view; it never touches the model.
void EffectsView::OpenBrowser() {
    BRect wr(160, 160, 620, 560);
    if (BWindow* w = Window()) {
        // Offer it beside the editor rather than at a fixed screen position --
        // and CLAMPED TO THE SCREEN (package 52): an editor near the right or
        // bottom edge used to open the browser at f.right + 12, i.e. entirely
        // off-window, and the "Add Effect…" button then looked like it did
        // nothing at all.
        BRect f = w->Frame();
        wr.OffsetTo(f.right + 12, f.top);
        const BRect sf = BScreen(w).Frame();
        if (wr.right > sf.right - 8.0f)
            wr.OffsetTo(sf.right - 8.0f - wr.Width(), wr.top);
        if (wr.left < sf.left + 8.0f) wr.OffsetTo(sf.left + 8.0f, wr.top);
        if (wr.bottom > sf.bottom - 8.0f)
            wr.OffsetTo(wr.left, sf.bottom - 8.0f - wr.Height());
        if (wr.top < sf.top + 8.0f) wr.OffsetTo(wr.left, sf.top + 8.0f);
    }
    (new PluginBrowser(wr, fTrack, BMessenger(this), fApply))->Show();
}

void EffectsView::MessageReceived(BMessage* msg) {
    if (msg->what == kMsgPluginChosen) {
        int32 type = 0;
        const char* name = nullptr;
        if (msg->FindInt32("type", &type) != B_OK) return;
        msg->FindString("name", &name);
        if (type < 0 || type > kMaxEffectTypeId) return;   // never trust a message

        const EffectType t = (EffectType)type;
        const std::string id = name ? name : "";
        if (EffectHasPluginName(t) && id.empty()) return;
        fChain.push_back(MakeInsertDesc(t, id));
        Apply(); Invalidate(); UpdateScrollRange();
        return;
    }
    if (msg->what == kMsgFxCommit) {   // wheel went quiet: fold it into one step
        FlushPendingEdit();
        return;
    }
    if (msg->what == B_MOUSE_WHEEL_CHANGED) {
        float dy = 0.0f;
        if (msg->FindFloat("be:wheel_delta_y", &dy) == B_OK && dy != 0.0f) {
            // The wheel message carries no position; ask for the pointer.
            BPoint pt; uint32 buttons = 0;
            GetMouse(&pt, &buttons, false);
            if (WheelAdjust(pt, dy)) return;
        }
    }
    BView::MessageReceived(msg);
}

// --- window ---------------------------------------------------------------

// The window's title: the insert it opened on (when it opened on one) and the
// track the chain belongs to, so one window can still say what it is editing.
std::string EffectsWindow::WindowTitleFor(const std::vector<EffectDesc>& chain,
                                          int focusSlot, const char* trackName) {
    std::string title;
    if (focusSlot >= 0 && focusSlot < (int)chain.size())
        title = EffectDisplayName(chain[(size_t)focusSlot]);
    else
        title = "Effects";
    if (trackName != nullptr && trackName[0] != '\0')
        title += std::string(" \xE2\x80\x94 ") + trackName;   // em dash
    return title;
}

void EffectsWindow::FitToContent() {
    // As tall as the chain and no taller, and never off the bottom of the
    // screen: the callers' frame is a guess, and a short chain left most of a
    // screen-high window empty under a scroll bar with nothing to scroll.
    const float ch = fView->ContentHeight();
    const BRect sf = BScreen(this).Frame();
    const float maxH = std::max(160.0f, sf.bottom - 12.0f - Frame().top);
    const float h = std::min(std::max(ch, 160.0f), maxH);
    ResizeTo(Bounds().Width(), h);
    fView->UpdateScrollRange();
}

EffectsWindow::EffectsWindow(BRect frame, std::vector<EffectDesc> chain,
                             TrackId track, BMessenger apply, int focusSlot,
                             const char* trackName,
                             std::vector<std::pair<TrackId, std::string>>
                                 keySources,
                             bool allowMidiLearn)
    : BWindow(frame, "Effects", B_TITLED_WINDOW,
              B_NOT_MINIMIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS),
      fTrack(track), fApply(apply) {
    // Name the window after the insert AND the track it belongs to: there is
    // one effects window now (T2), so the title is what says which chain is in
    // it, and an LV2 editor's title names the track for the same reason.
    SetTitle(WindowTitleFor(chain, focusSlot, trackName).c_str());

    BRect b = Bounds();
    BRect vr(b.left, b.top, b.right - B_V_SCROLL_BAR_WIDTH, b.bottom);
    fView = new EffectsView(vr, std::move(chain), track, apply, focusSlot,
                            std::move(keySources), allowMidiLearn);
    BScrollView* sv = new BScrollView("sv", fView, B_FOLLOW_ALL_SIDES, 0,
                                      false, true);
    AddChild(sv);
    FitToContent();
    // Tell the main window to meter this track's effects while we're open.
    BMessage open(kMsgFxWinOpen);
    open.AddInt64("track", (int64)track);
    open.AddMessenger("msgr", BMessenger(this));
    fApply.SendMessage(&open);
}

void EffectsWindow::MessageReceived(BMessage* msg) {
    if (msg->what == kMsgFxMeter) {
        const float* gr = nullptr; ssize_t grBytes = 0;
        const float* sp = nullptr; ssize_t spBytes = 0;
        int32 specFx = -1, specN = 0;
        msg->FindData("gr", B_FLOAT_TYPE, (const void**)&gr, &grBytes);
        msg->FindData("spec", B_FLOAT_TYPE, (const void**)&sp, &spBytes);
        msg->FindInt32("specfx", &specFx);
        msg->FindInt32("specn", &specN);
        fView->SetMeters(gr, gr ? (int)(grBytes / sizeof(float)) : 0,
                         sp, specN, specFx);
        return;
    }
    if (msg->what == kMsgFxPanelFlush) {
        // Answer on the CALLER's thread (the reply is delivered to whatever
        // sent this), with the payload kMsgApplyFx carries -- so MainWindow can
        // apply exactly what this panel would have applied, before it renders.
        BMessage reply(kMsgFxPanelFlush);
        reply.AddInt64("track", (int64)fTrack);
        const bool pending = fView && fView->HasPendingEdit();
        reply.AddBool("pending", pending);
        if (pending) EncodeFxChain(reply, fView->Chain());
        msg->SendReply(&reply);
        if (pending) fView->DropPendingEdit();   // applied by the caller now
        return;
    }
    if (msg->what == kMsgFxDropPending) {
        // The project is being replaced: whatever this panel has not committed
        // belongs to the project that is going, and its commit would name a
        // track id the new project reuses (see kMsgFxDropPending).
        if (fView) fView->DropPendingEdit();
        return;
    }
    if (msg->what == kMsgFxRetarget) {
        // Single instance (T2): the window is pointed at another chain instead
        // of a new one being opened. Retarget() settles anything in flight onto
        // the OLD chain before the swap, so this is safe mid-drag as well --
        // the drag belonged to the chain that is leaving, and the value the user
        // already heard goes to the model with it.
        int64 tid = 0; int32 focus = -1;
        const char* title = nullptr;
        msg->FindInt64("track", &tid);
        msg->FindInt32("focus", &focus);
        msg->FindString("title", &title);
        std::vector<EffectDesc> chain = DecodeFxChain(*msg);
        // The new track's sidechain candidates (int64 "keysrc" + string
        // "keysrcname" per track), so the picker offers the right list for the
        // chain it is being pointed at.
        std::vector<std::pair<TrackId, std::string>> keySources;
        for (int32 i = 0;; i++) {
            int64 id = 0;
            if (msg->FindInt64("keysrc", i, &id) != B_OK) break;
            BString name;
            msg->FindString("keysrcname", i, &name);
            keySources.push_back({(TrackId)id, name.String()});
        }
        bool allowMidiLearn = true;
        msg->FindBool("mlallow", &allowMidiLearn);
        fTrack = (TrackId)tid;
        if (title != nullptr && title[0] != '\0') SetTitle(title);
        fView->Retarget(std::move(chain), fTrack, focus, std::move(keySources),
                        allowMidiLearn);
        FitToContent();               // the new chain is a different height
        if (IsHidden()) Show();
        Activate(true);               // "show and activate the existing one"
        // Re-announce: the main window meters whichever track is in here now.
        BMessage open(kMsgFxWinOpen);
        open.AddInt64("track", (int64)fTrack);
        open.AddMessenger("msgr", BMessenger(this));
        fApply.SendMessage(&open);
        return;
    }
    if (msg->what == kMsgFxChain) {
        // The model's chain, which this panel's copy was taken before: without
        // this its next commit would rewrite every insert from a stale
        // snapshot, reverting whatever happened elsewhere in the meantime.
        fView->SetChain(DecodeFxChain(*msg));
        return;
    }
    if (msg->what == kMsgMidiLearnState) {
        bool armed = false;
        MidiBinding armedTarget;
        std::vector<MidiBinding> bindings;
        DecodeMidiLearnState(*msg, &armed, &armedTarget, &bindings);
        fView->SetMidiLearnState(armed, armedTarget, bindings);
        return;
    }
    BWindow::MessageReceived(msg);
}

void EffectsWindow::DispatchMessage(BMessage* m, BHandler* h) {
    if (ForwardUndoRedo(m, fApply)) return;          // Cmd-Z from a child window
    if (ForwardSpaceToTransport(m, fApply)) return;
    BWindow::DispatchMessage(m, h);
}

bool EffectsWindow::QuitRequested() {
    if (fView) fView->FlushPendingEdit();   // don't drop an in-flight wheel edit
    BMessage closed(kMsgFxWinClosed);
    closed.AddInt64("track", (int64)fTrack);
    fApply.SendMessage(&closed);
    return true;
}

} // namespace daw
