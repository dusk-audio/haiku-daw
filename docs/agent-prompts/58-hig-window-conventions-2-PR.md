# Record — HIG placement, panel filters, export alert (T15, second batch)

Commit `f294850` on `feature/commercial-ui`. The rest of the conformance
audit's T15 window items (`docs/HAIKU_CONFORMANCE.md`):

| Item | What |
|---|---|
| J-4 (worklist 14) | The first window is centred on the screen, a little above the middle (`0.35` of the spare height), and clamped to the screen it opens on — the old 1000×560 frame at (80,80) ran off a smaller display once the title bar and Deskbar were counted (`src/main.cpp`). A restored frame was already clamped by `LoadSettings`. |
| C-13 (worklist 17) | Ref filters on the file panels: `.dawproj` for Open/Save Project, the audio types (`.wav .aif .aiff .aifc .flac .ogg .oga`) for Import Audio, Relink and Export Mix, `.mid/.midi` for Import/Export MIDI. `src/ui/FileFilters.h` (`SuffixRefFilter`) keeps directories and **untyped** files visible — the HIG's own warning about over-filtering. The window owns the filters; `BFilePanel` never does. |
| F-1 (worklist 20) | The export-failure alert names the reason it can tell (destination not a valid path, folder gone, folder not writable, disk full) and says what to do next, instead of only "nothing was written". |

## Verification

- Host `ctest --test-dir build-host`: **79/79**; `sh scripts/haiku_syntax_check.sh`:
  **83 OK, 4 FAIL** (pre-existing codec files).
- VM `ui_functional_tests`: **2375 checks, 0 failures** — 12 new in
  `tests/ui_file_filters.h`: real files in a temp folder, typed by the MIME
  database, show/hide as the HIG asks (`a.wav` shown, a `text/plain` `.txt`
  hidden, an `application/octet-stream` file shown), directories always
  shown, an empty suffix list filters nothing, a null ref is refused.
- VM `ctest --test-dir build`: **82/82**.

## Still open in T15

- **Item 15** (minimum size equals the initial size): deliberately not taken —
  the workspace hides panes instead of clipping them (the inspector yields,
  the dock has a compact layout), and the suite drives the window at 900×420.
- **Item 29** (the busy cursor at `SoundfontCache::Load`): the one item here
  that is not mechanical — it wants the soundfont decode moved off the window
  thread and reported through the pulse.
