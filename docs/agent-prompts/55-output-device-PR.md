# Record — M5.3 output-device selection (`feature/commercial-ui`, commit `9f21464`)

The last open code item of `docs/PLAN_1.0.md` (M5.3). The Preferences
"Output device" row had been a disabled placeholder since M3.5.

## What the Media Kit allows (measured on the VM)

A probe on the beta6 VM (`probe_out` / `probe_sp`, throwaway C++ linked with
`-lbe -lmedia`) settled the design before any code:

```
node "Audio Mixer" kind=0x4000b freeInputs=No error found=1
node "HD Audio"    kind=0x3000f freeInputs=No error found=0
BSoundPlayer on HD Audio: init=General system error
GetAudioOutput -> node=3 name="HD Audio"
```

Haiku mixes every application through the **Audio Mixer** (`B_SYSTEM_MIXER`),
which holds the machine's output device. `BSoundPlayer`'s node constructor
asks the target for a **free raw-audio input** (`SoundPlayer.cpp:_Init`); the
one physical device the mixer holds has none, so a direct connection to it
fails. A second, unused output device would be connectable.

## What landed

| Piece | Where |
|---|---|
| Enumerate physical outputs: raw-audio input, `B_PHYSICAL_OUTPUT`, not `B_SYSTEM_MIXER`; `available` = has a free raw-audio input | `src/engine/AudioOutputs.h` (new) |
| `Engine::SetOutputDevice(name)`; `EnsurePlayer` opens the named node when it is connectable, else logs and opens the system default; a changed device re-creates the player | `src/engine/Engine.{h,cpp}` |
| Settings key `outdev <node name>` (rest of the line — names contain spaces); not written when empty; control characters stripped | `src/app/AppSettings.{h,cpp}` |
| Preferences row: "System default" + the machine's outputs; an in-use output reads "(in use by the system mixer)" and is disabled; `PrefsView::outputDevice`, `"outdev"` in `kMsgPrefsChanged` / `kMsgPrefsValues` | `src/ui/PreferencesWindow.{h,cpp}` |
| The preference reaches `TransportController::fOutputDevice` and every engine build (play, record, idle monitor, audition) | `MainWindow.cpp` (`ApplyPrefs`, `LoadSettings`, `SaveSettings`), `TransportController.{h,cpp}`, `RecordController.cpp` |

## Verification

- Host `ctest --test-dir build-host`: **79/79** — `appsettings_tests` gained
  five checks (a name with spaces round-trips, empty default not written, an
  absent key is the default, a control character is stripped).
- `sh scripts/haiku_syntax_check.sh`: **83 OK, 4 FAIL** (the pre-existing
  codec files).
- VM `build` + `ui_functional_tests`: **2338 checks, 0 failures** (4 new):
  the row is enabled, its first item is "System default", every other row is
  disabled exactly when it reads "in use", the hint says "Applied at the next
  Play", picking the default row keeps the app on it, and a posted
  `kMsgPrefsChanged` naming a device this machine does not have reaches
  `TransportController` and the next Play still opens an output — the log
  carries `Engine: output device 'No such audio output' is not available;
  using the system default`.

## What no machine here can verify

The success half: hearing a chosen second output. On the VM (and the HDA box,
one output) the only physical device is held by the mixer, so the menu shows
it in use and disabled. On a machine with two outputs the free one is
selectable and `BSoundPlayer` connects to it directly — that is the click-list
item for the hardware pass.
