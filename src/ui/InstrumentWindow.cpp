#include "InstrumentWindow.h"

#include "UiMetrics.h"
#include "../synth/SampleBank.h"

#include "widgets/DawButton.h"      // the kit (M1.3)
#include "widgets/DawMenuField.h"
#include "widgets/DawSlider.h"

#include <Entry.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <SpaceLayoutItem.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Slider.h>
#include <StringView.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <strings.h>   // strcasecmp
#include <thread>
#include <utility>

namespace daw {

enum {
    MSG_WAVE   = 'iwav',   // waveform chosen (field "wave")
    MSG_ADSR   = 'iadr',   // an ADSR slider moved (fields "slot","min","max")
    MSG_MODE   = 'imod',   // voice kind chosen (field "type")
    MSG_PICK   = 'ipck',   // "Load..." pressed
    MSG_PICKED = 'ipkd',   // the file panel returned refs
    MSG_PRESET = 'ipst',   // SF2 preset chosen (field "preset")
    MSG_REBUILD = 'irbd',  // deferred Build(), see RebuildLater()
    MSG_PULSE   = 'ipul',  // the decode poll
};

// The decode result is applied by the pulse: 20 Hz is enough for a status line
// and keeps a long decode from flooding the looper with wakeups.
static constexpr bigtime_t kDecodePulseInterval = 50000;

// One off-thread soundfont decode. Shared with the worker by value, so a
// decode that outlives the window still touches only this struct: the worker
// never reaches back into the InstrumentWindow.
struct InstrumentWindow::DecodeJob {
    std::string         path;
    int                 preset = 0;
    uint64_t            gen = 0;
    std::atomic<bool>   done{false};
    LoadedInstrumentPtr inst;      // null on failure
    std::string         error;
};

namespace {

// Only let the user pick things this build can actually play. Directories stay
// visible so they can navigate into a library.
class SoundfontFilter : public BRefFilter {
public:
    bool Filter(const entry_ref* ref, BNode* node, struct stat_beos* /*st*/,
                const char* /*mime*/) override {
        if (node && node->IsDirectory()) return true;
        if (!ref || !ref->name) return false;
        const char* dot = strrchr(ref->name, '.');
        if (!dot) return false;
        return strcasecmp(dot, ".sfz") == 0 || strcasecmp(dot, ".sf2") == 0;
    }
};

const char* TypeName(InstrumentType t) {
    switch (t) {
        case InstrumentType::Sfz: return "SFZ";
        case InstrumentType::Sf2: return "SF2";
        case InstrumentType::Synth:
        default: return "Synth";
    }
}

// Leaf name of a path, for the file label.
std::string LeafOf(const std::string& p) {
    const size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

} // namespace

InstrumentWindow::InstrumentWindow(BRect frame, InstrumentDesc inst,
                                   TrackId track, BMessenger apply,
                                   const char* trackName)
    // Look and feel as separate arguments (see ExportWindow): the
    // (window_type, flags, workspace) overload would take
    // (B_TITLED_WINDOW, B_FLOATING_APP_WINDOW_FEEL, <flags>) and swallow the
    // flags -- this window was zoomable and horizontally locked instead of
    // not-zoomable.
    : BWindow(frame, "Instrument", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
              B_NOT_MINIMIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS),
      fDesc(std::move(inst)), fTrack(track),
      fTrackName(trackName ? trackName : ""), fApply(apply) {
    UpdateTitle(fTrackName.c_str());
    BGroupView* root = new ThemedGroupView("root", B_VERTICAL, Themed(6.0f));
    root->GroupLayout()->SetInsets(Themed(8.0f), Themed(8.0f), Themed(8.0f),
                                   Themed(8.0f));
    fRoot = root;
    BLayoutBuilder::Group<>(this, B_VERTICAL).Add(root);

    // Reopening the editor on a track that already has a soundfont should show
    // its state, not a blank row — but LOOK UP only. Opening the editor must
    // not start a multi-second decode of its own; an explicit action does. The
    // project load (MainWindow::PrimeSoundfonts) has normally cached it already.
    if (fDesc.UsesSoundfont() && !fDesc.path.empty()) {
        if (fDesc.type == InstrumentType::Sf2) RefreshPresets();
        LoadSoundfontNow(false);
    }
    Build();
}

// The title names the track: one window is retargeted from track to track, so
// "Instrument" alone would not say whose voice is on screen.
void InstrumentWindow::UpdateTitle(const char* trackName) {
    std::string title = "Instrument";
    if (trackName != nullptr && trackName[0] != '\0')
        title += std::string(" \xE2\x80\x94 ") + trackName;   // em dash
    SetTitle(title.c_str());
}

// Point the window at another track (package 52). Every edit this window makes
// is applied as it is made -- there is no local list held across gestures, so
// the only state to carry is the descriptor itself and the title.
void InstrumentWindow::Retarget(InstrumentDesc inst, TrackId track,
                                const char* trackName) {
    // A file panel opened for the OLD track must not answer for the new one:
    // its reply is a message to this window, and it would set the new track's
    // soundfont path. Put it away and forget which track it belonged to.
    if (fPanel != nullptr && fPanelTrack != kInvalidTrackId
        && fPanelTrack != track)
        fPanel->Hide();
    fPanelTrack = kInvalidTrackId;
    fDesc = std::move(inst);
    fTrack = track;
    fTrackName = trackName ? trackName : "";
    UpdateTitle(fTrackName.c_str());
    // The soundfont state is per path/preset, and the cache is process-wide:
    // look it up for the new voice rather than showing the old track's summary.
    CancelDecode();
    fLoadOk = false;
    fPartial = false;
    fStatus.clear();
    fPresets.clear();
    if (fDesc.UsesSoundfont() && !fDesc.path.empty()) {
        if (fDesc.type == InstrumentType::Sf2) RefreshPresets();
        LoadSoundfontNow(false);
    }
    Build();
    if (IsHidden()) Show();
    Activate(true);
}

InstrumentWindow::~InstrumentWindow() {
    // Stop the poll first, then reap the worker before anything it could
    // reference is released. It never touches this window (it fills only the
    // shared job), but a joinable thread must never be left behind.
    delete fPulse;
    fPulse = nullptr;
    if (fDecodeThread.joinable()) fDecodeThread.join();
    fDecodeJob.reset();
    fDecodePending = false;
    delete fPanel;
    delete fFilter;   // the panel never owned it
}

// Rebuild the view tree on a LATER pass of the message loop, never inline in
// the handler for a menu selection.
//
// Build() deletes every child, including the BMenuField whose popup sent the
// message. A BMenuField tracks its menu on its own thread: the item invoke only
// QUEUES the message here, and that tracking code is still unwinding and still
// wants the window lock when we get it. Deleting the menu underneath it wedges
// the window — it stops repainting and stops answering the close box. Posting
// to ourselves lets the menu finish first.
void InstrumentWindow::RebuildLater() {
    PostMessage(MSG_REBUILD);
}

void InstrumentWindow::Apply() {
    BMessage m(kMsgApplyInstrument);
    m.AddInt64("track", (int64)fTrack);
    m.AddInt32("type", (int32)fDesc.type);
    m.AddInt32("wave", fDesc.synth.waveform);
    m.AddFloat("a", fDesc.synth.attack);
    m.AddFloat("d", fDesc.synth.decay);
    m.AddFloat("s", fDesc.synth.sustain);
    m.AddFloat("r", fDesc.synth.release);
    m.AddString("path", fDesc.path.c_str());
    m.AddInt32("preset", fDesc.sf2Preset);
    fApply.SendMessage(&m);
}

void InstrumentWindow::RefreshPresets() {
    fPresets.clear();
    if (fDesc.type != InstrumentType::Sf2 || fDesc.path.empty()) return;
    std::string err;
    fPresets = ListSf2Presets(fDesc.path, &err);
    if (fDesc.sf2Preset < 0 || fDesc.sf2Preset >= (int)fPresets.size())
        fDesc.sf2Preset = 0;
}

void InstrumentWindow::ApplyLoaded(const LoadedInstrumentPtr& inst) {
    fLoadOk = true;
    // A partial load still plays, but the kit is missing samples — say so
    // rather than reporting the truncated counts as if they were the whole
    // instrument.
    fPartial = !inst->warning.empty();

    size_t bytes = 0;
    for (const SampleData& s : inst->samples)
        bytes += s.data.size() * sizeof(float);
    char buf[160];
    std::snprintf(buf, sizeof buf, "%zu regions, %zu samples, %.1f MB",
                  inst->regions.size(), inst->samples.size(), bytes / 1048576.0);
    fStatus = buf;
    if (fPartial) fStatus += "  \xE2\x80\x94 INCOMPLETE: " + inst->warning;
}

void InstrumentWindow::LoadSoundfontNow(bool allowDecode) {
    fLoadOk = false;
    fPartial = false;
    fStatus.clear();
    if (!fDesc.UsesSoundfont() || fDesc.path.empty()) {
        CancelDecode();
        return;
    }

    SoundfontCache& cache = SoundfontCache::Instance();
    LoadedInstrumentPtr inst = cache.Get(fDesc.path, fDesc.sf2Preset);

    if (inst) {
        CancelDecode();
        ApplyLoaded(inst);
        return;
    }
    if (!allowDecode) {
        // Opening the editor must never block: report what the cache
        // already holds and let an explicit action pay for a decode.
        CancelDecode();
        fStatus = "not loaded";
        return;
    }
    // An explicit action: decode on a worker thread rather than this window's
    // looper. The pulse picks the result up -- status, INCOMPLETE warning or
    // the error text -- and rebuilds the status line.
    if (!DecodeInFlightFor(fDesc.path, fDesc.sf2Preset))
        StartDecode(fDesc.path, fDesc.sf2Preset);
    fStatus = "decoding...";
}

bool InstrumentWindow::DecodeInFlightFor(const std::string& path,
                                         int preset) const {
    // A finished job still waiting for the pulse counts too: asking again for
    // the same file must not start a second decode just before the result lands.
    if (fDecodeJob && fDecodeJob->gen == fDecodeGen
        && fDecodeJob->path == path && fDecodeJob->preset == preset)
        return true;
    return fDecodePending && fPendingPath == path
           && fPendingPreset == preset;
}

void InstrumentWindow::StartDecode(const std::string& path, int preset) {
    const uint64_t gen = ++fDecodeGen;
    if (fDecodeThread.joinable()) {
        if (fDecodeJob && fDecodeJob->done.load(std::memory_order_acquire)) {
            // Already finished: join returns at once and we can start now.
            fDecodeThread.join();
            fDecodeJob.reset();
        } else {
            // A decode in progress cannot be joined here without blocking the
            // window. Remember the newest request; the pulse starts it when
            // the old worker has ended and been reaped.
            fDecodePending = true;
            fPendingPath = path;
            fPendingPreset = preset;
            UpdateDecodePulse();
            return;
        }
    }
    BeginDecode(path, preset, gen);
    UpdateDecodePulse();
}

void InstrumentWindow::BeginDecode(const std::string& path, int preset,
                                   uint64_t gen) {
    auto job = std::make_shared<DecodeJob>();
    job->path = path;
    job->preset = preset;
    job->gen = gen;
    fDecodeJob = job;
    fDecodeThread = std::thread(&InstrumentWindow::DecodeWorker, job);
}

void InstrumentWindow::DecodeWorker(std::shared_ptr<DecodeJob> job) {
    // Static and self-contained: it calls only the process-wide cache, writes
    // the result into the job, and never touches the window that started it.
    std::string err;
    job->inst = SoundfontCache::Instance().Load(job->path, job->preset, &err);
    job->error = err;
    job->done.store(true, std::memory_order_release);
}

void InstrumentWindow::CancelDecode() {
    // A result still in flight is now stale. The decode itself cannot be
    // interrupted, so let it finish and have the pulse reap it without
    // applying it.
    ++fDecodeGen;
    fDecodePending = false;
    fPendingPath.clear();
    fPendingPreset = 0;
    UpdateDecodePulse();
}

void InstrumentWindow::PollDecode() {
    if (!fDecodeJob || !fDecodeJob->done.load(std::memory_order_acquire))
        return;

    if (fDecodeThread.joinable()) fDecodeThread.join();
    std::shared_ptr<DecodeJob> job = std::move(fDecodeJob);
    if (job->gen == fDecodeGen) {
        if (job->inst) {
            ApplyLoaded(job->inst);
        } else {
            fLoadOk = false;
            fPartial = false;
            fStatus = job->error.empty() ? "could not load" : job->error;
        }
        RebuildLater();
    }
    if (fDecodePending) {
        fDecodePending = false;
        const std::string path = fPendingPath;
        const int preset = fPendingPreset;
        fPendingPath.clear();
        fPendingPreset = 0;
        BeginDecode(path, preset, fDecodeGen);
    }
    UpdateDecodePulse();
}

void InstrumentWindow::UpdateDecodePulse() {
    const bool need = fDecodeThread.joinable() || fDecodePending;
    if (need && !fPulse) {
        fPulse = new BMessageRunner(BMessenger(this), new BMessage(MSG_PULSE),
                                    kDecodePulseInterval);
    } else if (!need && fPulse) {
        delete fPulse;
        fPulse = nullptr;
    }
}

static BSlider* AdsrRow(const char* label, int slot,
                        float mn, float mx, float value, BWindow* target) {
    BMessage* m = new BMessage(MSG_ADSR);
    m->AddInt32("slot", slot);
    m->AddFloat("min", mn);
    m->AddFloat("max", mx);
    BSlider* s = new DawSlider(label, label, m, 0, 1000, B_HORIZONTAL);
    // The value as a NUMBER (package 52): the ADSR rows said "Attack (s)" and
    // nothing else, so the envelope you were drawing was only visible by ear.
    // Milliseconds below a second, seconds above -- a 40 ms attack and a 1.20 s
    // release are both values a synth is set by. Slot 2 is SUSTAIN, which is a
    // level and not a time: it stays a plain number.
    //
    // The formatter goes on BEFORE the first SetValue: a slider reserves room
    // for its text line from the moment it has any, and this window sizes
    // itself from the layout's preferred sizes.
    if (DawSlider* ds = dynamic_cast<DawSlider*>(s)) {
        ds->SetValueText([mn, mx, slot](int32 v) {
            const float val = mn + (v / 1000.0f) * (mx - mn);
            char buf[32];
            if (slot == 2)          std::snprintf(buf, sizeof buf, "%.2f", val);
            else if (val < 1.0f)    std::snprintf(buf, sizeof buf, "%.0f ms", val * 1000.0f);
            else                    std::snprintf(buf, sizeof buf, "%.2f s", val);
            return std::string(buf);
        });
    }
    float t = (mx > mn) ? (value - mn) / (mx - mn) : 0.0f;
    if (t < 0) t = 0; if (t > 1) t = 1;
    s->SetValue((int32)(t * 1000.0f));
    s->SetModificationMessage(new BMessage(*m));
    s->SetTarget(target);
    return s;
}

void InstrumentWindow::Build() {
    // The root is a BGroupView: this pane is rebuilt whenever the voice kind
    // changes, and a group layout takes children at any time (M1.4).
    BGroupView* root = static_cast<BGroupView*>(fRoot);
    BGroupLayout* layout = root->GroupLayout();
    BView* child;
    while ((child = fRoot->ChildAt(0)) != nullptr) {
        child->RemoveSelf();   // takes it out of the layout too
        delete child;
    }

    // Voice kind.
    {
        BPopUpMenu* menu = new BPopUpMenu("mode");
        const InstrumentType kinds[3] = { InstrumentType::Synth,
                                          InstrumentType::Sfz,
                                          InstrumentType::Sf2 };
        for (int i = 0; i < 3; i++) {
            BMessage* mm = new BMessage(MSG_MODE);
            mm->AddInt32("type", (int32)kinds[i]);
            BMenuItem* it = new ThemedMenuItem(TypeName(kinds[i]), mm);
            it->SetMarked(kinds[i] == fDesc.type);
            it->SetTarget(this);
            menu->AddItem(it);
        }
        layout->AddView(new DawMenuField("md", "Voice:", menu));
    }

    if (!fDesc.UsesSoundfont()) {
        // --- built-in synth: waveform + ADSR -----------------------------
        BPopUpMenu* menu = new BPopUpMenu("wave");
        const char* names[4] = { "Sine", "Saw", "Square", "Triangle" };
        for (int i = 0; i < 4; i++) {
            BMessage* mm = new BMessage(MSG_WAVE);
            mm->AddInt32("wave", i);
            BMenuItem* it = new ThemedMenuItem(names[i], mm);
            it->SetMarked(i == fDesc.synth.waveform);
            it->SetTarget(this);
            menu->AddItem(it);
        }
        layout->AddView(new DawMenuField("wf", "Waveform:", menu));

        auto add = [&](const char* lbl, int slot, float mn, float mx, float v) {
            layout->AddView(AdsrRow(lbl, slot, mn, mx, v, this));
        };
        add("Attack (s)",  0, 0.0f, 1.0f, fDesc.synth.attack);
        add("Decay (s)",   1, 0.0f, 1.0f, fDesc.synth.decay);
        add("Sustain",     2, 0.0f, 1.0f, fDesc.synth.sustain);
        add("Release (s)", 3, 0.0f, 2.0f, fDesc.synth.release);
    } else {
        // --- soundfont: file, preset, status ------------------------------
        BGroupView* fileRow = new BGroupView(B_HORIZONTAL, Themed(6.0f));
        fileRow->SetViewColor(ColHeader());
        DawButton* pick = new DawButton("pick", "Load...",
                                        new BMessage(MSG_PICK));
        pick->SetTarget(this);
        fileRow->GroupLayout()->AddView(pick);
        BStringView* file = new BStringView(
            "file", fDesc.path.empty() ? "(no file)"
                                       : LeafOf(fDesc.path).c_str());
        file->SetHighColor(ColText());
        fileRow->GroupLayout()->AddView(file);
        fileRow->GroupLayout()->AddItem(BSpaceLayoutItem::CreateGlue());
        layout->AddView(fileRow);

        // The preset popup only earns its space when there is a choice, the
        // same rule DuskStudio's editor uses.
        if (fDesc.type == InstrumentType::Sf2 && fPresets.size() > 1) {
            BPopUpMenu* menu = new BPopUpMenu("preset");
            for (const Sf2PresetInfo& p : fPresets) {
                BMessage* mm = new BMessage(MSG_PRESET);
                mm->AddInt32("preset", p.index);
                char label[96];
                std::snprintf(label, sizeof label, "%03d:%03d  %s",
                              p.bank, p.program, p.name.c_str());
                BMenuItem* it = new ThemedMenuItem(label, mm);
                it->SetMarked(p.index == fDesc.sf2Preset);
                it->SetTarget(this);
                menu->AddItem(it);
            }
            layout->AddView(new DawMenuField("ps", "Preset:", menu));
        }

        BStringView* st = new BStringView("st", fStatus.c_str());
        // A failed load is the one thing here the user must not miss.
        st->SetHighColor(!fLoadOk ? ColRec()
                                  : (fPartial ? ColMon() : ColTextDim()));
        layout->AddView(st);

        if (!fDesc.path.empty() && !fLoadOk) {
            BStringView* hint = new BStringView(
                "hint", "Track falls back to the synth voice.");
            hint->SetHighColor(ColTextDim());
            layout->AddView(hint);
        }
    }

    // Fit the window to whichever pane is showing.
    ResizeToPreferred();
}

void InstrumentWindow::DispatchMessage(BMessage* m, BHandler* h) {
    if (ForwardUndoRedo(m, fApply)) return;          // Cmd-Z from a child window
    if (ForwardSpaceToTransport(m, fApply)) return;
    BWindow::DispatchMessage(m, h);
}

void InstrumentWindow::MessageReceived(BMessage* msg) {
    switch (msg->what) {
        case kMsgInstActivate:
            // Already open on this track: come to the front rather than opening
            // a second copy of the same editor (package 52).
            Activate(true);
            SetWorkspaces(B_CURRENT_WORKSPACE);
            break;
        case kMsgInstRetarget: {
            int64 tid = 0;
            msg->FindInt64("track", &tid);
            const char* name = nullptr;
            msg->FindString("name", &name);
            // The descriptor travels as the fields kMsgApplyInstrument carries,
            // so there is ONE layout for it between the two windows.
            InstrumentDesc d;
            int32 v = 0;
            msg->FindInt32("type", &v); d.type = (InstrumentType)v;
            msg->FindInt32("wave", &v); d.synth.waveform = v;
            msg->FindFloat("a", &d.synth.attack);
            msg->FindFloat("d", &d.synth.decay);
            msg->FindFloat("s", &d.synth.sustain);
            msg->FindFloat("r", &d.synth.release);
            const char* path = nullptr;
            if (msg->FindString("path", &path) == B_OK && path) d.path = path;
            msg->FindInt32("preset", &d.sf2Preset);
            Retarget(std::move(d), (TrackId)tid, name);
            break;
        }
        case MSG_MODE: {
            int32 t = 0;
            msg->FindInt32("type", &t);
            if (t < 0 || t > kMaxInstrumentTypeId) t = 0;
            const InstrumentType nt = (InstrumentType)t;
            if (nt == fDesc.type) break;
            fDesc.type = nt;
            // Switching between SFZ and SF2 keeps the old path, which is now
            // the wrong kind of file; drop it rather than show a stale name.
            if (fDesc.UsesSoundfont()) {
                const bool wantSf2 = (nt == InstrumentType::Sf2);
                const size_t dot = fDesc.path.find_last_of('.');
                const bool haveSf2 = dot != std::string::npos
                                  && strcasecmp(fDesc.path.c_str() + dot, ".sf2") == 0;
                if (wantSf2 != haveSf2) { fDesc.path.clear(); fDesc.sf2Preset = 0; }
                RefreshPresets();
                LoadSoundfontNow();
            } else {
                CancelDecode();
            }
            Apply();
            RebuildLater();
            break;
        }
        case MSG_PICK: {
            if (!fPanel) {
                // BFilePanel COPIES the messenger, so a local is enough (the
                // rest of the app's panels are built the same way).
                BMessenger to(this);
                fPanel = new BFilePanel(B_OPEN_PANEL, &to, nullptr,
                                        B_FILE_NODE, false,
                                        new BMessage(MSG_PICKED));
                fFilter = new SoundfontFilter();
                fPanel->SetRefFilter(fFilter);
            }
            fPanelTrack = fTrack;   // whose voice this pick is for
            fPanel->Show();
            break;
        }
        case MSG_PICKED: {
            // The pick belongs to the track the panel was opened for. A
            // retarget (or a stale reply arriving late) means this is not that
            // track any more, and applying the path would rewrite the wrong
            // voice.
            if (fPanelTrack != fTrack) { fPanelTrack = kInvalidTrackId; break; }
            fPanelTrack = kInvalidTrackId;
            entry_ref ref;
            if (msg->FindRef("refs", &ref) != B_OK) break;
            BPath p(&ref);
            if (p.InitCheck() != B_OK) break;
            fDesc.path      = p.Path();
            fDesc.sf2Preset = 0;
            // Follow the file's extension: picking a .sf2 while the popup says
            // SFZ should just work.
            const size_t dot = fDesc.path.find_last_of('.');
            if (dot != std::string::npos
                && strcasecmp(fDesc.path.c_str() + dot, ".sf2") == 0)
                fDesc.type = InstrumentType::Sf2;
            else
                fDesc.type = InstrumentType::Sfz;
            RefreshPresets();
            LoadSoundfontNow();
            Apply();
            RebuildLater();
            break;
        }
        case MSG_PRESET: {
            int32 p = 0;
            msg->FindInt32("preset", &p);
            if (p == fDesc.sf2Preset) break;
            fDesc.sf2Preset = p;
            LoadSoundfontNow();   // a preset is a separate cache entry
            Apply();
            RebuildLater();
            break;
        }
        case MSG_REBUILD:
            Build();
            break;
        case MSG_PULSE:
            PollDecode();
            break;
        case MSG_WAVE: {
            int32 wv = 0;
            msg->FindInt32("wave", &wv);
            fDesc.synth.waveform = wv;
            Apply();
            RebuildLater();   // refresh the marked item, off this dispatch
            break;
        }
        case MSG_ADSR: {
            int32 slot = 0, v = 0; float mn = 0, mx = 1;
            msg->FindInt32("slot", &slot);
            msg->FindFloat("min", &mn);
            msg->FindFloat("max", &mx);
            msg->FindInt32("be:value", &v);
            const float val = mn + (v / 1000.0f) * (mx - mn);
            switch (slot) {
                case 0: fDesc.synth.attack  = val; break;
                case 1: fDesc.synth.decay   = val; break;
                case 2: fDesc.synth.sustain = val; break;
                case 3: fDesc.synth.release = val; break;
            }
            Apply();     // value only; no rebuild
            break;
        }
        default:
            BWindow::MessageReceived(msg);
    }
}

} // namespace daw
