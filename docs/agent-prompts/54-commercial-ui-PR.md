# Record — the commercial workspace pass (`feature/commercial-ui`)

Branch `feature/commercial-ui`, cut from `master` (`710ac39`, after PR #23).
The work bundles the workspace/console/theme pass that was left uncommitted
in the tree, plus the review and VM-test hardening that followed.

## What it changes

**The workspace** — the arrangement window is built around three panes and an
independent browser:

| Piece | Where |
|---|---|
| Side browser pane (`Samples` / `Plugins`), docked right, toggled by **Cmd-B** or View ▸ Browser, Pop out into its own window | `MainWindow.{h,cpp}` (`fBrowserPane`, `MSG_TOGGLE_BROWSER`, `MSG_BROWSER_PAGE`, `MSG_POP_OUT_BROWSER`) |
| Bottom pane switches between **Editor** and **Mixer** (console); the segmented control drives it | `MainWindow::SetDockPage`, `MSG_DOCK_SELECT`, `MSG_DOCK_MIXER` |
| The console can be docked and floating; both read one model snapshot (`ui_project` generation) | `MixerWindow.{h,cpp}` (`ControlRect`, `CompactLayout`, `ResetSession`, `SendIntent`) |
| Inspector: scrollable signal-flow rack with a real scrollbar, level/pan pinned, numeric readouts, compact layout in a short pane | `InspectorView.{h,cpp}` (`Layout`, `SetSignalScroll`, `MinSize`) |
| Piano roll: separate bar-number ruler, initial note centring, grid subdivisions, reflow | `PianoRoll.{h,cpp}` (`CenterNotePitches`, `GridTop`, `RulerH`) |
| Timeline: wider headers, dB-scaled fader with readout, pan/input labels, gain line only where it matters (selected/hovered/non-unity), fade grips only when relevant | `TimelineView.cpp` |
| Transport: nine buttons (zoom moved to the arrange toolbar), larger LCD with truncation, master fader in the dB scale with a text readout | `TransportBar.{h,cpp}`, `MainWindow::SyncMasterControl` |
| Theme: neutral studio dark palette, small-font token, stock-window menus/panels keep their own colours | `ThemePalette.cpp`, `Theme.h`, `DawControlLook.cpp` |
| Widgets: `DawSlider` draws through the offscreen view, `DawTextField` re-applies theme ink after enable/disable and on `B_COLORS_UPDATED` | `widgets/DawSlider.h`, `widgets/DawTextField.h` |

**Native editor audio feed** — a bounded, lock-free path from the insert chain
to a plugin editor's private DSP instance, so meters and analyzers see live
insert audio (including MIDI synth playback and stopped audition):

- `src/plugin/FxAudioFeed.h` — `FxAudioQueue` (SPSC, preallocated), `FxAudioWatch`
  (epoch + identity + insert addressing), `FxAudioBlock` (1024 frames, 64 params).
- `Engine::CaptureFxAudio` runs on the RT thread at every insert (track, bus,
  master) and publishes only when a watch matches — no allocation, no locks.
- `MainWindow::EditorHandle::PumpAudio` batches queued blocks to the editor and
  waits for its ack (one message in flight), so a stalled editor cannot grow
  the message queue; `Lv2UiWindow::ProcessAudio` resamples to the editor's rate,
  runs its own instance on the editor thread under `dspMutex`, and drives
  control-port meter outs through `port_event`.
- `masterFx` keeps null slots for missing plugins so the model indices the UI
  addresses stay aligned (previously the chain dropped them).

## Review

A code review of the commit (walkthrough + severity pass over the engine,
`FxAudioFeed.h`, the windows, the widget kit and the tests) found:

- **Fixed here** — `InspectorView::Layout` counted one title height more than
  it places, so the rack could scroll a title past its last row (`1fea105`).
- **Checked and sound** — `FxAudioWatch::Capture`'s epoch re-check before
  publish; `Publish`/`Pop` memory ordering; `ProcessAudio` null `link` (both
  UI kinds get a `UiLiveLink`); `InsertBypass` hit-rect restriction to rows
  that actually draw a dot; `SendIntent` generation stamping (docked console
  learns its generation from `PushMixerStrips`); `DawSlider::RefreshDrawingColors`
  locking (recursive looper lock); `MainWindow` destructor's detached-view
  cleanup order.

## VM test hardening

Five runs on the beta6 VM (8 vCPU) showed the SAME binary measuring
203–638 ms for the big-project engine build (339 ms opens + 104 ms priming
with cold page caches vs 170 + 19 ms warm) and 180–380 ms for the window's
roll response. The 400/300 ms bounds flaked on the first run after a reboot
and are now 900/500 ms with that evidence written beside them (still 4× under
the 3295 ms per-clip-wait regression). Three racy checks became waits
(`d66e1fc`): the second peak pass count, the LV2 analyzer's 440 Hz peak, and
the console's partial-paint count (one stray full paint from an activation is
allowed; ~120 would be a per-tick repaint). The stock save-panel capture
re-activates its window while it polls, because it reads screen pixels
(`51f3e17`).

## Verification

| Command | Result |
|---|---|
| `cmake --build build-host -j8` | exit 0 |
| `ctest --test-dir build-host` | **79/79** |
| `cmake --build b-asan -j8` + `ctest --test-dir b-asan` | **79/79** |
| `sh scripts/haiku_syntax_check.sh` | **83 OK, 4 FAIL** (the pre-existing codec files) |
| VM `build` + `ctest --test-dir build` | **82/82** |
| VM `ui_functional_tests` (plain, twice) | **2334 checks, 0 failures** both runs |

## What remains for 1.0

- M5.3 output-device selection (Preferences row still disabled).
- M1.6 HVIF icon bytes (Icon-O-Matic step).
- M1.5 timeline draw-time measurement on the hardware box.
- Marc's `docs/RELEASE_CHECKLIST.md` pass and the tag.
