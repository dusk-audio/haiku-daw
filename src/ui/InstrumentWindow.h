// InstrumentWindow — editor for a MIDI track's voice.
//
// Same threading contract as EffectsWindow: a separate BWindow on its own
// looper thread edits a local snapshot and posts the whole InstrumentDesc back
// to the main window (kMsgApplyInstrument), which owns model mutation. Opened
// from a MIDI track's "Inst" header box.
//
// The voice is either the built-in synth (waveform + ADSR sliders) or a
// soundfont (.sfz / .sf2). Picking a soundfont starts a decode on a worker
// thread owned by this window and fills the process-wide SoundfontCache —
// never on the audio thread, and never during an engine rebuild. The pulse
// applies the outcome (summary, partial warning or error), so the decode can
// take seconds without blocking this window's looper. MainWindow only looks
// the instrument up, so the next Play (and every loop-record restart after it)
// does not pay for a decode.
#pragma once


#include "Theme.h"   // ThemeAware (T1)
#include "../model/Instrument.h"
#include "../model/types.h"
#include "../synth/Sf2ToRegions.h"

#include <FilePanel.h>
#include <Messenger.h>
#include <Window.h>

#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class BMessageRunner;

namespace daw {

// Fields: int64 "track"; int32 "type"; int32 "wave"; float "a","d","s","r";
//         string "path"; int32 "preset".
constexpr uint32 kMsgApplyInstrument = 'inst';

// MainWindow -> InstrumentWindow: point the (single-instance) window at another
// track's voice — the whole descriptor and the track's name for the title.
constexpr uint32 kMsgInstRetarget = 'inrt';
// Bring the (already open) instrument window to the front.
constexpr uint32 kMsgInstActivate = 'inac';

class InstrumentWindow : public BWindow, public ThemeAware {
public:
    // `trackName` goes into the title: one window is retargeted from track to
    // track now, so the title says WHICH track's voice is in it.
    InstrumentWindow(BRect frame, InstrumentDesc inst, TrackId track,
                     BMessenger apply, const char* trackName = nullptr);
    ~InstrumentWindow() override;

    void MessageReceived(BMessage* msg) override;
    void DispatchMessage(BMessage* msg, BHandler* h) override;  // spacebar -> transport

    // Point the window at another track's instrument (see kMsgInstRetarget).
    // Every edit is applied as it is made, so there is nothing local to settle.
    void Retarget(InstrumentDesc inst, TrackId track, const char* trackName);
    TrackId Track() const { return fTrack; }

private:
    void Build();
    void UpdateTitle(const char* trackName);
    // T1: a mode switch re-runs the build (panel, rows and readouts).
    void ApplyTheme() override { Build(); }
    void Apply();

    // Post a deferred Build(). Menu handlers MUST use this rather than calling
    // Build() inline — see the comment on the definition.
    void RebuildLater();

    // Refresh fStatus from the SoundfontCache. With allowDecode, a cache miss
    // starts a decode on a worker thread and returns at once; the pulse then
    // applies the outcome through ApplyLoaded / the error text. Without it, a
    // miss just reports "not loaded"; the constructor uses that so opening the
    // editor is always instant.
    void LoadSoundfontNow(bool allowDecode = true);

    // One off-thread decode: path + preset in, result out. The worker only
    // fills this struct; it never touches the window.
    struct DecodeJob;

    // Apply a loaded instrument's summary to fLoadOk / fPartial / fStatus.
    void ApplyLoaded(const LoadedInstrumentPtr& inst);
    // Start a decode. A worker already running cannot be joined here without
    // blocking the window, so the newest request is remembered and started by
    // the pulse when the old worker has ended.
    void StartDecode(const std::string& path, int preset);
    void BeginDecode(const std::string& path, int preset, uint64_t gen);
    bool DecodeInFlightFor(const std::string& path, int preset) const;
    void CancelDecode();
    // Pulse: poll the atomic result and apply it here on the looper.
    void PollDecode();
    void UpdateDecodePulse();
    static void DecodeWorker(std::shared_ptr<DecodeJob> job);

    // Re-read the SF2's preset list (metadata only, cheap).
    void RefreshPresets();

    InstrumentDesc             fDesc;
    TrackId                    fTrack;
    std::string                fTrackName;
    BMessenger                 fApply;
    BView*                     fRoot;
    BFilePanel*                fPanel = nullptr;
    // The track the open panel was opened FOR: its reply is a message to this
    // window, and this window is retargeted from track to track, so a file
    // picked after a retarget would otherwise land on the new track's voice.
    TrackId                    fPanelTrack = kInvalidTrackId;
    // BFilePanel does NOT take ownership of its ref filter, so the window has
    // to outlive the panel with it and delete it alongside.
    BRefFilter*                fFilter = nullptr;
    std::vector<Sf2PresetInfo> fPresets;
    std::string                fStatus;   // loaded summary, or the load error
    bool                       fLoadOk = false;
    bool                       fPartial = false;  // loaded, but samples dropped

    BMessageRunner*            fPulse = nullptr;   // decode poll, while one runs
    std::thread                fDecodeThread;
    std::shared_ptr<DecodeJob> fDecodeJob;         // in flight or awaiting poll
    bool                       fDecodePending = false;
    std::string                fPendingPath;
    int                        fPendingPreset = 0;
    uint64_t                   fDecodeGen = 0;     // newest request wins
};

} // namespace daw
