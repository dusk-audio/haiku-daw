// MainWindow — top-level DAW window.
//
// Layout: a transport bar (play/stop + time readout) across the top, the
// timeline view filling the rest. Owns the playback Engine: Play builds it
// from the current Project and starts it (rebuild-on-play — RT-safe, matches
// how the engine already loads a session); a BMessageRunner polls the
// engine's atomic playhead ~60 Hz and drives the timeline's playhead line.
//
// Track-header controls + command/undo wiring arrive in M4e.
#pragma once

#include "../model/Project.h"
#include "../model/PeakCache.h"
#include "PeakLoader.h"
#include "../app/UiSync.h"       // ProjectScope + the track-layout rule (package 52)
#include "../model/Commands.h"   // RelinkEntry (the Locate… walk)
#include "../model/RollEdit.h"   // the piano roll's kit-free rules (package 51)
#include "../engine/Engine.h"
#include "../engine/Recorder.h"
#include "../midi/MidiPort.h"
#include "../midi/MidiRecorder.h"
#include "../plugin/FxWatchTable.h"   // the open editors + what a chain edit means
#include "ExportWindow.h"             // ExportChoices (the export dialog's fields)
#include "PreferencesWindow.h"        // PrefsView (M3.5)
#include "ProjectSettingsWindow.h"    // ProjectSettingsView (M3.6)
#include "NewProjectWindow.h"         // TemplateInfo rows (M3.7)
#include "ProjectDocument.h"          // the project's file, recovery, recent list
#include "Theme.h"                    // ThemeAware + the tokens (T1)
#include "RecordController.h"         // the record state + the recorder
#include "RenderJobs.h"              // export/freeze/region rendering
#include "TransportController.h"      // the engine + transport state

#include "../model/TimeDisplay.h"      // the transport's time formats (M3.1)

#include <Messenger.h>
#include <Window.h>

#include <atomic>
#include <map>
#include <memory>
#include <thread>
#include <utility>
#include <string>
#include <vector>
#include <cstdint>

class BButton;
class BStringView;
class BMessageRunner;
class BFilePanel;
class BRefFilter;
class BSlider;
class BMenuItem;
class BTextControl;
class BMenu;

class BSplitView;   // Haiku classes live in the global namespace
class BGroupView;
class BView;

namespace daw {

class TimelineView;
class InspectorView;
class DawSegments;
class SampleBrowserView;
class PluginBrowserView;
class PianoRollView;
class MeterView;
class MixerStripsView;
class DawButton;

// Message ids that are part of the app's wiring rather than MainWindow's
// private business: the menus, the file panels and the pulse post them, and so
// do the functional tests (tests/ui_functional_tests.cpp), which drive the real
// window by posting exactly what a widget posts. The rest of the ids stay
// private to MainWindow.cpp.
constexpr uint32 MSG_ABOUT            = 'abot';   // Help > About
constexpr uint32 MSG_PULSE            = 'puls';   // the 60 Hz BMessageRunner
constexpr uint32 MSG_NEW_AUDIO        = 'naud';
constexpr uint32 MSG_NEW_MIDI         = 'nmid';
constexpr uint32 MSG_NEW_PROJECT      = 'nprj';   // File > New
constexpr uint32 MSG_SAVE             = 'save';   // File > Save (silent once pathed)
constexpr uint32 MSG_SAVE_AS          = 'svas';   // File > Save As (always a panel)
constexpr uint32 MSG_SAVE_REF         = 'svrf';   // from the save file panel
constexpr uint32 MSG_OPEN_REF         = 'oprf';   // from the open file panel
constexpr uint32 MSG_RELINK_REF       = 'rlkr';   // from the Locate… walk's panel
// File > Cleanup Unused Media… / Archive Project…: file operations on the
// project's folder, not model edits (nothing on the undo stack). Public ids so
// the functional tests post exactly what the menu posts.
constexpr uint32 MSG_CLEANUP_MEDIA    = 'clnm';
constexpr uint32 MSG_ARCHIVE_PROJECT  = 'arch';
constexpr uint32 MSG_ARCHIVE_REF      = 'arcr';   // from the Archive Project folder panel
// The full Edit menu (M2.4). The timeline owns the range and the clipboard, so
// the window routes these to it. Public ids: the functional tests post exactly
// what the menu posts.
constexpr uint32 MSG_EDIT_UNDO        = 'undo';
constexpr uint32 MSG_EDIT_REDO        = 'redo';
constexpr uint32 MSG_EDIT_CUT         = 'ecut';
constexpr uint32 MSG_EDIT_COPY        = 'ecpy';
constexpr uint32 MSG_EDIT_PASTE       = 'epst';
constexpr uint32 MSG_EDIT_DELETE      = 'edel';
constexpr uint32 MSG_EDIT_SELECT_ALL  = 'esel';
constexpr uint32 MSG_EDIT_DUPLICATE   = 'edup';
constexpr uint32 MSG_EDIT_INSERT_SIL  = 'eins';
constexpr uint32 MSG_EDIT_RIPPLE      = 'erip';
constexpr uint32 MSG_EXPORT           = 'expt';
constexpr uint32 MSG_EXPORT_REF       = 'exrf';   // from the export file panel
constexpr uint32 MSG_EXPORT_STEMS     = 'stem';
constexpr uint32 MSG_EXPORT_STEMS_REF = 'stmr';
// View > Dark Mode: flip the look between the user's own colours and the
// DAW's dark palette (T1). Also what the functional test posts.
constexpr uint32 MSG_THEME_MODE       = 'thmm';
// View > Markers (M2.7): the markers/locations list window, single-instance.
constexpr uint32 MSG_MARKERS          = 'mkrs';
// Edit > Undo History (post-1.0): the undo-history list window (single-
// instance; the functional test opens it with this message).
constexpr uint32 MSG_UNDO_HISTORY     = 'hist';
// View > Marker Lane: the flag strip between the ruler and the lanes.
constexpr uint32 MSG_MARKER_LANE      = 'mkln';
// Track > Duplicate Track (the whole track, with fresh clip ids).
constexpr uint32 MSG_DUPLICATE_TRACK  = 'dptr';
// The dock's segmented control -> the window (T2): int32 "index" is the page
// to show (0 Editor, 3 Mixer; legacy 1/2 select the side browser).
constexpr uint32 MSG_DOCK_PAGE        = 'dkpg';
constexpr uint32 MSG_DOCK_MIXER       = 'dkmx';
constexpr uint32 MSG_BROWSER_PAGE     = 'brpg';
constexpr uint32 MSG_TOGGLE_BROWSER   = 'tbrw';
constexpr uint32 MSG_POP_OUT_BROWSER  = 'pbrw';
constexpr uint32 MSG_DOCK_SELECT      = 'dksl';
// MainWindow -> itself, a moment after a file panel is shown: the panel builds
// its views after Show() returns, so the themed colours go on a second time.
constexpr uint32 MSG_THEME_STOCK      = 'thst';
// --- M3.5, added here so this block stays the end of the file --------------
// File > Preferences…: the Preferences window, single-instance. What the
// window itself posts back (kMsgPrefsChanged and friends) is in
// PreferencesWindow.h — this is only the id that opens it, and what the
// functional tests post.
constexpr uint32 MSG_PREFERENCES      = 'prfs';
// File > Project Settings… (M3.6): sample rate, tempo, meter and notes.
constexpr uint32 MSG_PROJECT_SETTINGS = 'prjs';

// MainWindow -> itself, one shot (package 51): the audition engine has been
// idle since its last click, so it is stopped again (the click's release tail
// has rung out by then). Private to MainWindow.cpp's own wiring, but declared
// here beside the other message ids so a test can post it.
constexpr uint32 MSG_AUDITION_IDLE    = 'auid';

class MainWindow : public BWindow, public ThemeAware {
public:
    // A mode switch re-takes every colour this window cached (the window's own
    // background and the transport bar's readouts); the walker invalidates the
    // rest, which draw from the tokens (T1).
    void ApplyTheme() override;
    bool BrowserShown() const { return fBrowserShown; }
    int BrowserPage() const { return fBrowserPage; }
    int DockPage() const { return fDockPage; }
    int64 ProjectGeneration() const { return (int64)fScope.Current(); }
    // Switch the whole process — tokens, control look and every open window —
    // and remember it. The View menu and the functional test both land here.
    void SetThemeMode(ThemeMode mode);

    // The transport's method moves (M1.1) live in TransportController; it
    // reaches the widgets and the model through the window it is given.
    friend class TransportController;
    friend class RecordController;
    friend class RenderJobs;
    // Like TimelineView: BWindow::Frame() would shadow the model's frame type
    // for every unqualified `Frame` in this class. A member typedef hides it.
    using Frame = daw::Frame;

    using PeakMap = std::map<std::string, PeakCache>;

    // The transport bar's controls are pinned offsets, not a flow, so the
    // window fits them to the bar's new width itself (see LayoutTransportBar).
    void FrameResized(float newWidth, float newHeight) override;
    MainWindow(BRect frame, Project* project, CommandStack* stack,
               PeakMap* peaks);
    ~MainWindow() override;

    void MessageReceived(BMessage* msg) override;
    // The Edit menu's Undo/Redo labels come from the stack (M2.4):
    // "Undo Move Clip" / "Redo Split at Playhead". Called after every undoable
    // path the window itself runs and from the 2 Hz title poll, which covers
    // the edits the timeline makes without a message to the window.
    void UpdateEditMenu();
    // Keys belong to the focused view -- except that the timeline only takes
    // focus on a click, so after anyone touched a text field the transport
    // keys (Space, arrows, Home) went nowhere. Route a key with no command
    // modifier to the timeline whenever the focus is not a text field; Cmd
    // shortcuts keep flowing to the menus.
    void DispatchMessage(BMessage* message, BHandler* handler) override;
    bool QuitRequested() override;   // quit the app when the window closes
    // For the functional tests: whether the transport is rolling, and the two
    // transport states the keyboard map toggles (M3.2).
    bool IsPlaying() const { return fTransportCtl.fPlaying; }
    // Automation write/touch/latch (62): true while a rolling pass is recording
    // this track (it is armed Write/Touch/Latch and the transport rolls). The
    // fader/knob views ask before committing their ordinary static edit: the
    // gesture is being written into the automation lane instead.
    bool AutoWriteActive(TrackId track, int target) const;
    // For the functional tests (M4.1): what the engine has done, so a test can
    // prove that a rebuild during playback swapped the graph WITHOUT re-creating
    // the BSoundPlayer (the counters must not move) and without stopping the
    // transport. All read the engine's atomics; 0 before one exists.
    uint64_t EngineGraphsPublished() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->GraphsPublished() : 0;
    }
    uint64_t EnginePlayersOpened() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->PlayersOpened() : 0;
    }
    uint64_t EnginePlayerStarts() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->PlayerStarts() : 0;
    }
    // Waveform envelopes (M4.4), for the tests: how many the loader has handed
    // over, and whether it is still working.
    int PeaksLoaded() const {
        int n = 0;
        for (const auto& kv : *fPeaks) if (kv.second.IsValid()) n++;
        return n;
    }
    int PeakCacheHits()   const { return fPeakLoader.CacheHits(); }
    int PeakCacheMisses() const { return fPeakLoader.CacheMisses(); }
    bool PeaksLoading()   const { return fPeakLoader.Busy(); }
    // What the last pass did with one path (PeakLoader::Outcome).
    int PeakOutcome(const std::string& path) const {
        return fPeakLoader.OutcomeOf(path);
    }
    // Hand the waveform-envelope loader files to build off this thread (M5:
    // the extra takes of one capture). A pass of its own that is still running
    // is LEFT ALONE -- starting a new one stops the old from publishing, and
    // killing a project-wide pass to add a take would blank every other
    // waveform in the project.
    void LoadPeaksInBackground(std::vector<std::string> paths) {
        if (paths.empty() || fPeakLoader.HasWork()) return;
        fPeakLoader.Start(std::move(paths));
        UpdatePulse();
    }
    // Re-run the waveform pass the way a project load does (the tests cannot ask
    // for a file panel mid-suite).
    void RebuildPeaksForTest() { RebuildPeaks(); }

    // The master output peak of the last rendered block (the audio-out guard).
    float MasterPeakL() const {
        return fTransportCtl.fEngine ? fTransportCtl.fEngine->PeakL() : 0.0f;
    }
    // The last graph build's own duration (M4.3): the plan's audio-start budget
    // is about this, not about the window's message latency.
    bigtime_t EngineBuildUs() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->LastBuildUs() : 0;
    }
    // How many times the transport has crossed a loop end (M4.2). A seamless
    // loop is exactly this counter moving while the three above do not.
    // How many audition notes the callback has actually rendered (package 51):
    // the end-to-end proof of the click path that needs no ears.
    uint64_t AuditionNotesRendered() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->AuditionNotesRendered() : 0;
    }
    bool AuditionEngineUp() const { return fAuditionUp; }
    uint64_t EngineWraps() const {
        return fTransportCtl.fEngine
                   ? fTransportCtl.fEngine->Wraps() : 0;
    }
    // Is a graph in place for the RT side (i.e. has the last rebuild landed)?
    bool EngineGraphReady() const {
        return fTransportCtl.fEngine && fTransportCtl.fEngine->HasGraph();
    }
    bool EngineLoadPending() const {
        return fTransportCtl.fEngine && fTransportCtl.fEngine->GraphPending();
    }
    Frame EnginePlayhead() const {
        return fTransportCtl.fEngine ? fTransportCtl.fEngine->Playhead() : 0;
    }
    bool IsRecording() const { return fRecCtl.fRecMode; }
    bool MetronomeOn() const { return fTransportCtl.fMetronome; }
    // The Preferences window's effect on the transport, for the functional
    // test (both are private state the window's message changes; M3.5).
    int BufferFramesForTest() const { return (int)fTransportCtl.fBufferFrames; }
    int CountInBarsForTest()  const { return fRecCtl.fCountInBars; }
    // The output device the engine is told to open (M5.3): "" = system default.
    const std::string& OutputDeviceForTest() const { return fTransportCtl.fOutputDevice; }
    // For the functional tests: re-run the settings load, which a restart would
    // do. The suite keeps ONE window for the whole run (closing it quits the
    // app), so the restore path is otherwise unreachable from a test.
    //
    // The hook takes the window lock ITSELF when the caller is not the window
    // thread. LoadSettings walks views (the marker lane, the dock page, the
    // master slider, the panes), and a BView call off the window's thread does
    // not merely fail: Haiku asserts "Looper must be locked.", the debug_server
    // stops the whole team, and the run wedges — which is exactly what M3.5's
    // preferences test did to the suite (stack in `41-preferences-PR.md`'s
    // follow-up record). A caller that already holds the lock still works: the
    // load then runs inline, on the thread that owns it.
    void ReloadSettings() {
        if (find_thread(NULL) == Thread()) { LoadSettings(); return; }
        if (Lock()) { LoadSettings(); Unlock(); }
    }
    // The engine's own buffer size, for the test that checks what the
    // Preferences row PROMISES: a change applies at the next Play. 0 = no
    // engine yet.
    int EngineBufferFramesForTest() const {
        return fTransportCtl.fEngine ? (int)fTransportCtl.fEngine->BufferFrames()
                                     : 0;
    }
    // The preferences whose effect is heard or lives in another view, so the
    // Preferences test can still check that the app took the row: the click's
    // sound and level as the running ENGINE holds them (-1 = no engine yet),
    // the input monitor, the MIDI editor's audition, and whether the
    // crash-recovery runner is armed (the Autosave row's own effect: "Off"
    // removes it).
    int EngineMetronomeSoundForTest() const {
        return fTransportCtl.fEngine ? fTransportCtl.fEngine->MetronomeSound()
                                     : -1;
    }
    float EngineMetronomeGainForTest() const {
        return fTransportCtl.fEngine ? fTransportCtl.fEngine->MetronomeGain()
                                     : -1.0f;
    }
    bool MonitorInputForTest() const { return fTransportCtl.fMonitorInput; }
    // The IDLE monitor (the per-track I button, no take): whether a monitor
    // graph is up, and the engine itself, so the functional test can drive the
    // RT mix with a source of its own -- the capture that normally feeds it
    // needs an input device, and no machine this suite runs on has one.
    bool MonitoringForTest() const { return fTransportCtl.fMonitoring; }
    Engine* EngineForTest() { return fTransportCtl.fEngine.get(); }
    bool PreviewNotesForTest() const { return fRollPreview; }
    bool AutosaveArmedForTest() const { return fAutosave != nullptr; }
    // The transport bar's own state (M3.1), for the functional tests: which
    // format the big display is showing, and the two text lines it draws.
    int TransportTimeMode() const { return (int)fTimeMode; }
    // The bar view itself, so a test clicks a control where the BAR says it is
    // (TransportButtonRect) instead of computing an offset (docs/HANDOFF.md).
    BView* TransportBarView() const;
    BRect TransportButtonRect(int which) const;   // daw::TransportButton

private:
    // Feed one live event to every armed track whose route accepts it.
    void SyncFxToEngine();           // a committed chain edit -> the running engine
    bool AudioMonitorOn() const;     // global flag OR an armed audio track's I btn
    void UpdatePulse();              // run the poll iff playing or recording
    void UpdateTimeReadout(Frame playhead);
    void UpdateLoudnessReadout(float momLufs, float shortLufs, float truePeakDb);
    // Engine (or recorder) meter readings -> the master meter (M3.3).
    void PushMeter(bool fromRecorder);
    void PushTrackPeaks();           // engine per-track peaks -> timeline meters
    // Bars to zero everywhere, lamps kept: the stopped transport's meters, the
    // mixer's included (its tick stops with the transport).
    void ClearMeters();
    void PushRollPlayhead(Frame ph); // push the playhead to an open piano roll
    void PushFxMeters();             // engine fx meters -> effects window
    void PushChainToFxWindow(TrackId tid);   // model's chain -> open panel
    void PushFxParams();             // engine insert values -> native editor
    void LayoutTransportBar();
    void SyncMasterControl();       // fit the bar's controls to its width
    void ValidateFxWatch();          // keep a live editor pointed at ITS insert
    void CloseFxEditors();           // project is going away: close them all
    void FlushFxEditors();           // before a save: commit what they wrote
    // Save the insert's current patch as a named preset (the panel's
    // "Save Preset..."). Captures the state the way a save does, then writes a
    // preset file; `fx` is an index into the track's (or master's) chain.
    void SaveFxPreset(TrackId tid, int fx, const char* name);
    bool SaveTo(const char* path);   // false = the file was not written
    void LoadFrom(const char* path, bool asRecovery = false);
    // File > New (M3.7): the New Project dialog (Empty or a template), then
    // the unsaved-changes prompt, then the new session. `templatePath` empty
    // means the built-in Empty.
    void ShowNewProjectWindow();
    void NewProjectFrom(const std::string& templateId,
                        const std::string& templatePath);
    void RememberProject(const std::string& path);  // recent list + menu
    // After a load: one dialog for media that is gone, then either silence
    // (Skip) or a walk to find each file (Locate…), applied as one command.
    void CollectMissingMedia();
    void StartRelinkWalk(std::vector<RelinkEntry> missing);
    void RelinkNext();
    void FinishRelink();
    void ForgetRecent(const std::string& path);     // ... a file that vanished
    // File > Cleanup Unused Media… / Archive Project… These are FILE operations
    // on the project's folder, so nothing here touches the model or the undo
    // stack; the decisions themselves are kit-free (model/MediaCleanup.h).
    void CleanupUnusedMedia();
    void OpenArchivePanel();                       // the folder chooser
    void ArchiveProjectTo(const std::string& destinationDir);
    void RebuildRecentMenu();
    // Ask about unsaved changes before an action that would drop them (Quit,
    // Open, New). True = the caller may proceed. Save flushes the editors
    // first; with no path yet the save panel opens and the caller is refused.
    bool ConfirmDiscardChanges();
    // One visible report for a failure the user has to know about: an
    // asynchronous alert, so a report can never hold the window thread.
    void ReportError(const char* title, const std::string& detail);
    void UpdateTitle();              // "*name — Haiku DAW" while dirty
    // Decode the loaded project's soundfonts off the window thread; the pulse
    // applies the result (alert on misses, engine reload once resident).
    struct PrimeTarget {
        std::string name;
        std::string path;
        int         preset = 0;
    };
    struct PrimeJob {
        std::vector<PrimeTarget> targets;
        std::string              missing;
        int                      nMissing = 0;
        uint64_t                 gen = 0;
        std::atomic<bool>        done{false};
        std::atomic<bool>        cancelled{false};
    };
    void PrimeSoundfonts();
    void BeginSoundfontPrime(std::vector<PrimeTarget> targets, uint64_t gen);
    void PollSoundfontPrime();
    static void SoundfontPrimeWorker(std::shared_ptr<PrimeJob> job);
    void LoadSettings();             // ~/config/settings/HaikuDAW/settings
    void SaveSettings();
    void ImportAudio(const char* path);   // add a WAV as a clip (first track/playhead)
    void ImportAudioAt(const char* path, TrackId track, Frame start);  // drop target
    // .mid -> new MIDI tracks (tempo-relative). `at` places the created regions
    // on the timeline (a drop position); 0 = the start of the project.
    void ImportMidi(const char* path, Frame at = 0);
    void ExportMidi(const char* path);    // project MIDI tracks -> .mid
    void RebuildPeaks();             // rebuild waveform envelopes after load

    // (The clip region ops -- normalize, reverse, strip silence -- and Freeze
    // are RenderJobs' worker jobs now; see src/ui/RenderJobs.h. Their bodies,
    // including the isolated-track render, live in the kit-free
    // src/model/RegionJobs.cpp.)

    Project*        fProject;        // non-owning (the session)
    CommandStack*   fStack;          // non-owning
    PeakMap*        fPeaks;          // non-owning; new takes add entries here
    PeakLoader      fPeakLoader;     // waveform envelopes, off this thread (M4.4)
    std::thread               fPrimeThread;
    std::shared_ptr<PrimeJob> fPrimeJob;
    bool                      fPrimePending = false;
    std::vector<PrimeTarget>  fPrimePendingTargets;
    uint64_t                  fPrimeGen = 0;   // newest project load wins

    // The window's panes (M1.4): the inspector/timeline split, and the docked
    // bottom pane (the editor and the browsers) under it. Both are BSplitViews,
    // so the user resizes them and the sizes persist in AppSettings.
    BMenuItem*      fUndoItem      = nullptr;   // Edit > Undo  (its label from
    BMenuItem*      fRedoItem      = nullptr;   // ... UndoName/RedoName, M2.4)
    BMenuItem*      fCopyItem      = nullptr;   // Edit > Copy (nothing to copy)
    BMenuItem*      fCutItem       = nullptr;
    BMenuItem*      fDeleteItem    = nullptr;
    BMenuItem*      fPasteItem     = nullptr;
    BMenuItem*      fSelectAllItem = nullptr;
    BMenuItem*      fDupItem       = nullptr;
    BMenuItem*      fSilenceItem   = nullptr;   // Edit > Insert Silence (range)
    BMenuItem*      fRippleItem    = nullptr;   // Edit > Ripple Delete (range)
    BMenuItem*      fMarkerLaneItem = nullptr;  // View > Marker Lane (M2.7)
    BMenuItem*      fDupTrackItem  = nullptr;   // Track > Duplicate Track (M2.6)
    BMenuItem*      fInspectorItem = nullptr;   // View > Inspector (I)
    BMenuItem*      fDockItem      = nullptr;   // View > Editor & Browsers (J)
    BMenuItem*      fBrowserItem   = nullptr;
    float           fUiLayoutScale = 0.0f;
    BSplitView*     fWorkspaceSplit = nullptr;  // arrangement/editor | browser
    BGroupView*     fBrowserPane = nullptr;
    BGroupView*     fBrowserBody = nullptr;
    DawSegments*   fBrowserSegments = nullptr;
    BStringView*   fBrowserTitle = nullptr;
    bool           fBrowserShown = false;
    int            fBrowserPage = 1;
    void SetBrowserShown(bool shown);
    void SetBrowserPage(int page);
    void PopOutBrowser();
    BSplitView*     fPaneSplit = nullptr;   // inspector | timeline
    BSplitView*     fRootSplit = nullptr;   // the panes over the dock
    BView*          fDock      = nullptr;   // header strip over the body
    BGroupView*     fEditorPane = nullptr;   // the dock's body: roll or hint
    BStringView*    fDockTitle  = nullptr;   // what the dock is showing
    BView*          fDockEmpty  = nullptr;   // the hint while nothing is open
    BStringView*    fDockHint   = nullptr;   // its text (re-coloured on a mode switch)
    DawButton*      fDockPop    = nullptr;   // Pop out (only with a region)
    PianoRollView*  fDockRoll   = nullptr;   // the docked MIDI editor, or null
    MixerStripsView* fDockMixer = nullptr;
    TrackId         fDockTrack  = kInvalidTrackId;
    ClipId          fDockClip   = kInvalidClipId;
    bool            fInspectorShown = true;
    void SetInspectorShown(bool shown);
    void FitInspectorToWorkspace();
    void SetDockShown(bool shown);
    // The bottom pane holds the piano roll (or its hint) or console.
    // Browser pages occupy the independent right pane.
    void SetDockPage(int page);
    void PopOutDockPage();   // the showing page becomes its own window
    // The markers window (M2.7): show and activate the one that exists, or
    // make it — and push it the current list. Every marker edit goes through
    // PushMarkers (the kMsgUiRefresh handler calls it), so the window is never
    // stale.
    void ShowMarkersWindow();
    // Edit > Undo History: the stack's list in its own window, pushed on every
    // history change; a click in it walks the stack to that entry.
    void ShowHistoryWindow();
    void PushHistoryList();
    // The file panels' ref filters (HIG C-13). BFilePanel never owns its
    // filter, so each one lives here for the life of the window.
    BRefFilter* ProjectFilter();   // .dawproj
    BRefFilter* AudioFilter();     // the audio files this build reads/writes
    BRefFilter* MidiFilter();      // .mid / .midi
    // The 60 Hz pulse's cheap check: an edit is executed on the stack from a
    // dozen places (the timeline's own gestures included), so the pulse is the
    // one thing that sees every one of them. A signature (depths + the current
    // serial) makes the check a no-op when nothing moved.
    void MaybePushHistoryList();
    uint64_t HistorySignature() const;
    // What every undo/redo/jump does afterwards: the engine, the fx panel,
    // the timeline, the menus, the title, the rolls and the history window.
    void AfterHistoryChange();
    void PushMarkers();
    // The effects window is single-instance (T2): this shows and activates the
    // one that exists, retargeted at `track`/`focusSlot`, or creates it. Every
    // "edit this chain" path goes through here so there is one window and one
    // place that decides.
    void ShowFxWindow(TrackId track, int focusSlot = -1);
    // The sends and instrument editors (package 52), single-instance on the
    // same pattern: the same track activates the open window, another track
    // retargets it. Each holds a whole-snapshot copy that it commits wholesale,
    // so two windows on one track would silently overwrite each other.
    void ShowSendsWindow(TrackId track);
    void ShowInstrumentWindow(TrackId track);
    // Close an editor whose TRACK is gone (checked from the refresh funnel).
    void CloseEditorsForGoneTracks();
    // The console's payload: send the model's strips to the open mixer and
    // record the layout it was given. True = a mixer took them.
    bool PushMixerStrips();
    // Push zeros to the mixer (the meter tick stops with the transport, so
    // without this the rack froze at its last playing value).
    void PushSilenceToMixer();
    // --- MIDI learn (spec 63) ----------------------------------------------
    // The audio thread never knows about bindings: it publishes each
    // controller's latest value and a change counter (Engine::LiveCc*), and
    // the 60 Hz pulse resolves them here. PollMidiLearn() is the consumer: the
    // armed control takes the first controller move as its binding, and every
    // later move drives the binding's target through the ordinary undoable
    // parameter command, coalesced per controller so one turn of a knob is one
    // undo step.
    void PollMidiLearn();
    // One controller move against one binding: the target's own narrow command.
    bool ApplyMidiLearnCc(const MidiBinding& b, int ccValue);
    // A learned controller: upsert into the list, one undoable edit.
    void CommitMidiLearnBinding(const MidiBinding& b);
    // Bindings + the armed control, to the views that draw a badge/highlight.
    void PushMidiLearnState();
    // Defensive prune after a track/insert removal: if any binding names a
    // target the model no longer has, drop it as ONE undoable edit.
    void PruneMidiLearnBindings();
    // Every window whose content is addressed by track id, closed because the
    // project was replaced (see the definition).
    void CloseTrackWindows();
    enum { kDockEditor = 0, kDockSamples = 1, kDockPlugins = 2, kDockMixer = 3 };
    // Show a browser page, pointed at `track` when it is a plugin browser (the
    // chain a choice will be added to). kInvalidTrackId leaves it as it is.
    void ShowDockBrowser(int page, TrackId track = kInvalidTrackId);
    int              fDockPage     = kDockEditor;
    DawSegments*     fDockSegments = nullptr;
    SampleBrowserView* fDockSamples = nullptr;
    PluginBrowserView* fDockPlugins = nullptr;
    // The track the inspector is pointed at: the plugin page adds to it, so it
    // follows the selection like the inspector does — through the same call,
    // so the two cannot drift apart (T2 review).
    TrackId          fSelTrack     = kInvalidTrackId;
    void SelectTrack(TrackId tid);   // inspector + the plugin page follow
    void OpenDockedEditor(TrackId track, ClipId clip);
    void ClearDockedEditor();                // back to the empty hint
    void ShowReplacedProject(Frame playhead);   // after Open / New
    void PopOutEditor();                     // dock -> its own window

    TimelineView*   fTimeline;
    InspectorView*  fInspector = nullptr;   // left track-inspector column
    class TransportBar* fTransport = nullptr;
    BStringView*    fLoudView = nullptr;   // LUFS / true-peak readout
    BStringView*    fVolLbl = nullptr;     // labels + readouts the bar hides
    BStringView*    fBpmLbl = nullptr;     // when there is no room for them
    // Whether each is currently shown, so the layout only calls Show()/Hide()
    // on a transition (both are counted, not idempotent, and the layout runs on
    // every resize).
    bool fLoudShown = true;
    bool fBpmShown  = true;
    bool fVolShown  = true;
    MeterView*      fMeter;
    BSlider*        fMaster;
    BTextControl*   fTempo;

    // The record state (and the recorder) lives in RecordController, declared
    // BEFORE the transport controller: the engine must be destroyed first.
    RecordController           fRecCtl;
    TransportController       fTransportCtl;  // the engine + transport state (M1.1)
    // --- automation write / touch / latch (package 62) ----------------------
    // The session owner: a pass opens with Play when any track is armed, the
    // pulse samples the controls into WriteSessions, and the pass commits on
    // Stop or a mode change as ONE undoable command. All UI-thread only.
    struct AutoWriteOpen {
        WriteSession   session;
        AutomationLane oldLane;   // the lane before the pass (for Undo)
    };
    struct AutoTouchState {
        bool  held = false;
        bool  hasValue = false;
        float value = 0.0f;
    };
    std::map<TrackId, Frame>                  fAutoTrackStart;
    std::map<AutoWriteTarget, AutoWriteOpen>  fAutoSessions;
    std::map<AutoWriteTarget, AutoTouchState> fAutoTouch;
    std::map<TrackId, bool>                   fAutoFxSuppress;  // drop one Apply after an fx write drag
    void StartAutoWritePass(Frame start);
    void StartAutoWriteTrack(Track& t, Frame at);
    void SampleAutoWritePass(Frame playhead);
    void ApplyAutoWriteMasks();
    void FinishAutoWritePass(Frame stopFrame);
    void FinishAutoWriteTrack(TrackId track, Frame stopFrame);
    void CommitAutoSessions(Frame stopFrame, TrackId onlyTrack);
    void ClearAutoWriteState();
    void CancelAutoWritePass();
    void HandleAutoTouch(const BMessage* msg);
    bool AutoWriteHolds(TrackId track, int target) const;
    Frame CurrentAutoStopFrame() const;
    // MIDI capture: a consumer connected to the armed MIDI tracks' input
    // endpoints, feeding a note-pairing recorder. Independent of the audio path.
    // One recorder per armed MIDI track, not one shared: inputs are demuxed, so
    // each track pairs only the events its own route accepts. With a single
    // keyboard every track's route is permissive and they all capture the same
    // stream, exactly as before.
    // Endpoint id + channel each MIDI track listens to, resolved from the
    // track's endpoint NAME when the input is opened (see ResolveMidiRoutes).
    BMessenger                fKeysMsgr;    // the open Keyboard Shortcuts window
    BMessageRunner*           fPulse = nullptr;  // 60 Hz UI poll
    BMessageRunner*           fAutosave = nullptr;  // periodic crash-recovery save
    // The dirty marker has to follow edits made anywhere (the timeline and the
    // inspector execute commands directly, with no message to the window), and
    // the 60 Hz pulse only runs while the transport does — so it gets its own
    // slow runner. UpdateTitle() is also called directly on save/load/undo.
    BMessageRunner*           fTitlePoll = nullptr; // 2 Hz dirty-marker poll
    BMessenger                fMixerMsgr;    // open mixer window (for live peaks)
    // Which PROJECT generation each track-addressed window was opened against
    // (src/app/UiSync.h): a replacement bumps fScope and everything stale is
    // closed. The generations start at 0 so a record nobody wrote reads as
    // stale rather than as belonging to whatever project is open.
    ProjectScope              fScope;
    ProjectScope::Generation  fMixerScope = 0;
    ProjectScope::Generation  fFxScope    = 0;
    ProjectScope::Generation  fSendsScope = 0;
    ProjectScope::Generation  fInstScope  = 0;
    // The track layout the open mixer's strips describe (the drift net in
    // PushTrackPeaks compares this with the model's).
    std::vector<uint64_t>     fMixerLayout;
    BMessenger                fMarkersMsgr;  // open markers window (the list push)
    BMessenger                fHistoryMsgr;  // open undo history window (ditto)
    uint64_t                  fHistorySig = 0;   // what the window was last sent
    BRefFilter*               fProjectFilter = nullptr;   // file-panel filters
    BRefFilter*               fAudioFilter = nullptr;     // (BFilePanel never
    BRefFilter*               fMidiFilter = nullptr;      //  owns its filter)
    BMessenger                fRollMsgr;     // last-opened piano roll (playhead)
    // MIDI learn (spec 63): the armed control, the published-controller
    // snapshot gate, and the Engine object whose counter it follows (a replaced
    // engine starts its counter over, so the tracker is re-seeded).
    LearnSession              fMidiLearn;
    CcSnapshotTracker         fMidiLearnSnapshot;
    const Engine*             fMidiLearnEngine = nullptr;

    // --- the piano roll's sync + audition (package 51) ---------------------
    // Every open roll (the docked view and the popped-out window) is pushed the
    // region's current state whenever the stack moved, so no roll ever commits
    // a note list the model no longer has — the stale-list bug. `fRollSerial`
    // is the CommandStack serial the last push carried; the 2 Hz title poll and
    // every stack-changing path call RefreshRolls(), which skips the work when
    // nothing moved.
    uint64_t                  fRollSerial = 0;
    // The transition the rolls' own last accepted commit made (RollEdit.h:
    // RollCommitGate), so two gestures posted in one turn of this loop are both
    // applied rather than the second silently dropped.
    RollCommitGate            fRollGate;
    // The fingerprint of the region each roll was last pushed (RollEdit.h:
    // RollRegionSignature). A commit whose serial went stale but whose region
    // still matches this is a commit the model did not invalidate -- an edit
    // elsewhere moved the serial, and refusing the gesture for it would throw
    // the user's work away.
    uint64_t                  fDockPushedSig = 0;
    uint64_t                  fPopPushedSig  = 0;
    // The one gate every roll commit goes through (true = apply it).
    bool RollCommitOk(const class BMessage* msg, TrackId track, ClipId clip);
    // The region the POPPED-OUT roll window shows (the docked one is named by
    // fDockTrack/fDockClip): the push has to name a region even when the model
    // no longer has it, and that is answered by adding its content or "gone".
    TrackId                   fRollTrack = kInvalidTrackId;
    ClipId                    fRollClip  = kInvalidClipId;
    void RefreshRolls(bool force = false);
    // The region state one push carries (the note/event array shape lives in
    // PianoRoll.h: AddRollNotes/AddRollEvents).
    void AddRegionPayload(class BMessage& m, TrackId track, ClipId clip,
                          uint64_t serial);
    // The follow-playhead policy, pushed to every roll (the View menu's mark is
    // the single source of truth).
    void PushRollFollow();
    // The docked roll when it holds the focus: the Edit menu routes Cut/Copy/
    // Paste/Duplicate there when it does, so Cmd-C in the docked editor copies
    // NOTES rather than silently copying the arrangement's clips (the roll is a
    // view of this window, so the menu bar's shortcuts get first refusal).
    PianoRollView* FocusedRoll() const;
    // The audition (package 51, item D). The roll asks; this decides: the
    // preference, the engine to raise when the transport is idle, the track it
    // plays through.
    bool     fRollPreview = true;                 // Preferences: preview notes
    bool     fAuditionUp = false;
    TrackId  fAuditionTrack = kInvalidTrackId;
    // Notes the roll is HOLDING (a key down on the keyboard column, no note-off
    // yet). The idle timer must not stop the engine out from under a held note
    // — a Stop() resets the voice, so the tone would be cut mid-hold.
    int      fAuditionHeld = 0;
    BMessageRunner* fAuditionIdle = nullptr;      // stops the idle engine
    Engine*  EnsureAuditionEngine(TrackId track);
    void     StopAuditionEngine();
    void     HandleRollAudition(const BMessage* msg);
    void     StartAuditionIdleTimer();
    BMessenger                fFxMsgr;       // open effects window (for live meters)
    TrackId                   fFxTrack = kInvalidTrackId;  // its track (~0 master)
    // The sends and instrument editors (package 52), each one window carrying
    // the track it is pointed at.
    BMessenger                fSendsMsgr;
    TrackId                   fSendsTrack = kInvalidTrackId;
    BMessenger                fInstMsgr;
    TrackId                   fInstTrack = kInvalidTrackId;
    // How long the 60 Hz pulse keeps running after a Stop so the meters' peak
    // holds decay instead of freezing at their last playing value (0 = done).
    // A hold is a moving thing: it holds 1.5 s and then falls at 20 dB/s over a
    // 66 dB scale, so a full-scale one needs ~3.3 s -- 4 s covers it.
    static constexpr bigtime_t kMeterDecayUs = 4000000;
    bigtime_t                 fMeterDecayUntil = 0;    // An open native LV2 editor watching one insert (engine -> editor values).
    // The watch lives in the engine, addressed by (track, master, fx), and is
    // cleared both by the editor saying so and by its messenger dying.
    // One open native editor and the insert it is showing (see
    // src/plugin/FxWatchTable.h -- the table, its rules and its slot allocation
    // are kit-free and host-tested, because those rules are where the bugs
    // were). Each entry owns one engine watch slot; the editor is fed on the
    // 60 Hz pulse.
    struct EditorHandle;
    struct FxEntry {
        std::shared_ptr<EditorHandle> editor;
        std::string uri;
        TrackId     track = kInvalidTrackId;  // chain address (master sentinel ok)
        int         fx = -1;
        int         slot = -1;                // engine watch slot
        uint32_t    gen = 0;                  // last frame pushed to it
        uint64_t    audioEpoch = 0;           // rejects old insert/engine audio
        // Last frame pushed from the MODEL, for the case with no engine at all
        // (nothing played yet): then the model is the only source of truth.
        std::vector<float> pushed;
    };
    std::vector<FxEntry> fFxWatches;
    uint64_t fFxAudioEpoch = 0;
    std::vector<FxWatch> FxWatchSnapshot() const;   // for the kit-free rules
    void PushFxParamsFromModel(FxEntry& w);   // ... or the model, with no engine
    FxChainView FxChainFor(const FxWatch& w) const; // the chain one entry names

    void ApplyFxWatchToEngine(FxEntry& w); // program the engine for one
    void ReapplyFxWatches();                     // after an engine rebuild
    void PublishFxParamsNow();                   // stopped transport: publish
    // Open a plugin's own editor for an insert, resolving it against the MODEL
    // (callers may hold a stale chain snapshot). False if it has no editor.
    bool OpenNativeEditor(TrackId tid, int fx);
    BFilePanel*               fSavePanel = nullptr;
    BFilePanel*               fOpenPanel = nullptr;
    BFilePanel*               fExportPanel = nullptr;
    BFilePanel*               fStemsPanel = nullptr;
    BFilePanel*               fImportPanel = nullptr;
    BFilePanel*               fMidiImportPanel = nullptr;
    BFilePanel*               fMidiExportPanel = nullptr;
    BFilePanel*               fArchivePanel = nullptr;   // the archive folder chooser
    // Where the last archive went: the panel starts there, and a first run
    // starts at the project's own folder (where the media already is).
    std::string               fArchiveDir;
    BMenuItem*                fMetItem = nullptr;   // Audio > Metronome toggle
    BMenuItem*                fDimItem = nullptr;   // monitor dim toggle
    BMenuItem*                fMonoItem = nullptr;  // monitor mono toggle
    // (Buffer size, count-in and input monitoring left the Audio menu for the
    // Preferences window in M3.5; the menu keeps the quick toggles.)
    BMenuItem*                fFollowItem = nullptr;  // follow/chase playhead toggle
    std::string               fLastDir;      // last Open/Save/Import directory
    ProjectDocument           fDoc;          // the file, recovery copy, recent list
    std::vector<RelinkEntry>  fRelinkQueue;     // Locate… walk (newPath filled as picked)
    BFilePanel*               fRelinkPanel = nullptr;
    BMenu*                    fRecentMenu = nullptr;
    std::string               fTitleShown;   // last title set (skip a redundant SetTitle)

    // RenderJobs carries the off-looper export machinery (M1.1): the snapshot,
    // the worker thread, the progress messenger and the cancel flag. The
    // dialog and its remembered choices stay here.
    RenderJobs                fRender;
    ExportChoices             fExportChoices;    // the dialog's last settings

    void OpenExportWindow(bool stems);            // the options dialog

    // --- the Preferences window (M3.5), grouped at the end ----------------
    // Show and activate the one that exists, or make it — the same
    // single-instance rule the mixer and the markers window follow.
    void ShowPreferencesWindow();
    void PushPrefsToWindow();      // the current state -> the open window
    // The state the window shows, taken from where each field actually lives
    // (the controllers for the transport's own, the members below for the rest).
    PrefsView CurrentPrefs() const;
    // One funnel for every way a preference arrives (the window's message and
    // the Audio menu's ids): applies, tells the engine, and persists.
    void ApplyPrefs(const PrefsView& values);
    // The crash-recovery runner at the chosen interval; 0 = no runner at all.
    void StartAutosave(int seconds);
    // --- the Project Settings window (M3.6), the same shape ----------------
    void ShowProjectSettingsWindow();
    void PushProjectSettingsToWindow();
    ProjectSettingsView CurrentProjectSettings() const;
    // The differences between `values` and the project become ONE undoable
    // command-stack edit ("Project Settings"), applied here.
    void ApplyProjectSettings(const ProjectSettingsView& values);
    BMessenger fProjSettingsMsgr;       // the open Project Settings window
    BMessenger fPrefsMsgr;              // the open Preferences window
    BMessenger fNewProjectMsgr;         // the open New Project dialog (M3.7)
    // The preferences nothing else owns: the rate a NEW project starts at, the
    // UI scale (0 = the user's font), the default project folder and the
    // autosave interval. Loaded/saved with the rest of AppSettings.
    int         fPrefsSampleRate    = 48000;
    float       fPrefsUiScale       = 0.0f;
    std::string fPrefsProjectDir;
    int         fPrefsAutosaveSeconds = 30;
    // The audio output device by node name (M5.3), "" = the system default.
    // Mirrored into TransportController::fOutputDevice, which hands it to the
    // engine wherever an engine is built.
    std::string fPrefsOutputDevice;
    // ---- the transport bar's own state (M3.1) -----------------------------
    // The time display's format is the WINDOW's: the display view cycles it by
    // asking, and the window formats every position, so there is one copy of
    // "which format are we showing" and one place that can format it.
    TimeMode fTimeMode = TimeMode::Bbt;
    void UpdateTransportReadouts();  // all three, for one state change
    void UpdateTransportInfo();      // tempo/meter + DSP load + xruns (LCD)
    void UpdateTransportButtons();   // playing/recording/loop/click/punch lamps
    void UpdateTransportStatus();    // the state line, when the state changed
    void SetTransportStatus(const char* text);   // one message, until it expires
    void ExpireTransportStatus();    // ... which the 2 Hz title poll does
    void NudgePlayheadBar(int dir);  // rewind / fast-forward one bar
    std::string fStatusState;        // the last state string shown
    // When the job/error message on the status line gives the row back to the
    // transport state (0 = none standing). Set by SetTransportStatus; the
    // deadline is checked by the title poll, see ExpireTransportStatus.
    bigtime_t   fStatusExpiryUs = 0;
    float       fDspPercent = 0.0f;  // the last measured callback peak load
};

} // namespace daw
