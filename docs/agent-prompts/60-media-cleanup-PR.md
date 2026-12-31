# Record — Cleanup Unused Media / Archive Project

On `feature/media-cleanup` (uncommitted working tree from the prior run,
finished and verified here).

## What landed

| Piece | Where |
|---|---|
| Kit-free rules: audio suffix test, lexical path normalisation, the ProjectIO relative-path rule (`ResolveMediaPath`), `UnreferencedAudioFiles` (regular audio files directly in the project's folder that no clip names, sorted; symlinks and the project file itself are never listed) and `ArchivePlan` (the project file first, then one copy per distinct existing referenced media file sorted by source path, keeping relative sub-paths under the destination and flattening files from outside the project folder beside the archived project) | `src/model/MediaCleanup.{h,cpp}` (new) |
| **File ▸ Cleanup Unused Media…** (`MSG_CLEANUP_MEDIA`): requires a saved project, computes the list before asking, lists up to 8 names in a warning alert whose default is Delete and whose Escape is Cancel, unlinks exactly the listed paths, reports failures, and puts the removed count on the status line | `src/ui/MainWindow.cpp` (`CleanupUnusedMedia`) |
| **File ▸ Archive Project…** (`MSG_ARCHIVE_PROJECT`, panel ref `MSG_ARCHIVE_REF`): directory-mode `BFilePanel` starting at the last archive folder (or the project's folder), refuses the project's own folder, copies the plan creating media subdirectories as needed, reports any file that failed to copy, and remembers the destination for the next run | `src/ui/MainWindow.cpp` (`OpenArchivePanel`, `ArchiveProjectTo`) |
| Public message ids, declarations and `fArchivePanel`/`fArchiveDir` state | `src/ui/MainWindow.h` |
| `media_cleanup_tests` target and CMake test | `CMakeLists.txt`, `tests/media_cleanup_tests.cpp` (new) |

Neither command changes the model, so neither goes on the undo stack or marks
the project dirty. The decisions live in the kit-free model/test pair; the
window only asks and then unlinks/copies the exact list it was handed.

## Verification

- `cmake -S . -B build-host && cmake --build build-host -j8`: clean.
- `ctest --test-dir build-host`: **80/80** tests passed, including the new
  `media_cleanup_tests` (suffix/normalise/resolve rules, unreferenced listing
  and ordering, project file and subdirectory exclusion, symlink exclusion,
  archive plan dedup/relative layout/outside-file flattening, missing files
  and empty projects, against a real `/tmp` fixture).
- `sh scripts/haiku_syntax_check.sh`: **85 OK, 4 FAIL** — the four failures are
  the pre-existing `FlacSink.cpp`, `FlacSource.cpp`, `VorbisSink.cpp`,
  `VorbisSource.cpp`; `src/model/MediaCleanup.cpp` and `src/ui/MainWindow.cpp`
  print OK (as does `tests/media_cleanup_tests.cpp` when passed explicitly).

## Still open

- The Haiku VM build, `ui_functional_tests` and a screenshot pass were not run
  here; the new menu items and dialogs have no functional UI checks yet.
