# Record — soundfont decode off the window thread (T15 item 29)

Work left uncommitted on `feature/sf-async`. The last open non-mechanical item
of T15 (`docs/HAIKU_CONFORMANCE.md`, H-1 / C-3, worklist item 29): decoding an
SFZ/SF2 soundfont ran on the window thread and popped an app-wide busy cursor.

## What changed and why

| Area | What |
|---|---|
| `InstrumentWindow` decode | `LoadSoundfontNow(true)` no longer calls `SoundfontCache::Load` inline. It starts a worker thread (`DecodeWorker`) that fills a small shared `DecodeJob`, and returns at once with the existing status line reading `decoding...`. The window's own 20 Hz `BMessageRunner` pulse polls the job's atomic `done` flag and applies the result where `LoadSoundfontNow` used to: `fLoadOk`, `fPartial` (the INCOMPLETE warning), `fStatus` (summary or error text), then `RebuildLater()`. |
| Opening the editor | Still lookup-only (`LoadSoundfontNow(false)`): a cache miss reports `not loaded` and starts no worker. The explicit actions (file pick, preset pick, soundfont mode change) are the only paths that start a decode. |
| Superseded requests | A second request while a decode is running is remembered as the newest pending request; because a decode cannot be cancelled, the pulse starts it once the old worker has ended and been reaped. Each job carries a generation, so a result for a path/preset the window has since moved off is discarded. |
| Busy cursor | Both `be_app->SetCursor(...)` calls and the `BCursor`/`<Cursor.h>` use are deleted from `InstrumentWindow.cpp`; the HIG forbids a busy cursor and the off-thread decode removes its cause. |
| Shutdown | `InstrumentWindow::~InstrumentWindow` deletes the pulse runner and joins the decode thread before releasing the job, panels or filter. The worker is a static function that touches only the shared job and the process-wide `SoundfontCache`, so a decode finishing after the window is gone cannot reach the window. |
| `MainWindow.cpp:3728` | `PrimeSoundfonts` (called from `LoadFrom` on the window thread with the UI live) now runs its per-track `SoundfontCache::Load` pass on a worker, mirroring the InstrumentWindow path: generation-guarded job, atomic done flag, pulse poll. The pulse shows the existing "Some instruments could not be loaded" alert for misses and calls `ReloadActiveEngine()` so a transport started while the decode was in flight picks the newly resident samplers up. `MainWindow::~MainWindow` cancels and joins that thread; `UpdatePulse` keeps the runner alive while a pass or queued pass exists. |
| Tests | `tests/ui_functional_tests.cpp` extends the existing instrument-editor block with a track whose SF2 path does not exist: the editor opens with status `not loaded` and still says `not loaded` after 250 ms (opening does not decode), then a preset pick (an explicit action, `MSG_PRESET`) starts the worker and the status becomes `could not open ...` through the pulse. A new `Shot("ux-instrument-soundfont")` covers the soundfont status/error state. |

## Files

- `src/ui/InstrumentWindow.h`, `src/ui/InstrumentWindow.cpp`
- `src/ui/MainWindow.h`, `src/ui/MainWindow.cpp` (pulse + `PrimeSoundfonts` / `LoadFrom` site, destructor join)
- `tests/ui_functional_tests.cpp`
- `docs/agent-prompts/59-sf-async-PR.md`

`src/synth/SampleBank.{h,cpp}` needed no change: `SoundfontCache::Load` was
already safe to call from a non-UI thread (it decodes outside its lock).

## Verification

- Host: `cmake -S . -B build-host && cmake --build build-host -j8 && ctest --test-dir build-host`
  — **100% tests passed out of 79**, total 11.71 sec.
- `sh scripts/haiku_syntax_check.sh` — every touched file prints `OK`
  (`src/ui/InstrumentWindow.cpp`, `src/ui/MainWindow.cpp`,
  `tests/ui_functional_tests.cpp`); the only failures are the four pre-existing
  `FlacSink`/`FlacSource`/`VorbisSink`/`VorbisSource` missing-header checks.

## Not looked at (UI_GUIDELINES §1)

This worktree session does not touch the VM, so the screenshot pass was not
run and the new `Shot("ux-instrument-soundfont")` has not been opened. The
window's layout and controls are unchanged (only the existing `st` status
string can now read `decoding...` or an error), but the shot is owed a review
at 100 % and 150 % in System and Dark modes by whoever can run the VM pass.

## What remains / unsure

- A real multi-second decode was not exercised in the functional suite (that
  needs a soundfont fixture; the test uses a missing path so the same async
  path is driven without inventing one).
- An explicit action still posts the descriptor to `MainWindow` immediately
  (unchanged from before). If the transport is already playing when a
  soundfont is picked, the in-place engine rebuild can fall back to the synth
  voice until the next rebuild, because the decode now finishes just after that
  post rather than before it. MainWindow's own project-load prime compensates
  with `ReloadActiveEngine()`; closing the InstrumentWindow case would need a
  MainWindow-side "soundfont landed" reload outside the pulse + 3728 scope.
- A decode in progress cannot be interrupted (the parsers are out of scope),
  so closing the editor/project while one runs joins the worker and waits for
  that decode to end.
