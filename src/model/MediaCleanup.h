// MediaCleanup — the rules behind File > Cleanup Unused Media and
// File > Archive Project, with no kit and no UI.
//
// Both commands are FILE operations, not model edits: neither changes a clip,
// so nothing here goes on the undo stack. Keeping the *decisions* (which files
// are unreferenced, what the archive copies where) in this kit-free header is
// what makes them host-testable; the window only asks and then unlinks/copies
// exactly what it was told.
//
// Path rules follow ProjectIO: a clip's `sourcePath` is stored relative to the
// project file's folder when the media lives under it, and is resolved against
// that folder on load. ResolveMediaPath here is that same rule, so a project
// that was saved and reloaded is judged the way it was stored.
#pragma once

#include "Project.h"

#include <string>
#include <vector>

namespace daw {

// The audio suffixes the app reads/writes (the same list the import panel's
// ref filter offers), lower-case and with the dot.
bool IsAudioFileName(const std::string& name);

// Lexical normalisation only (duplicate/trailing slashes, ".", ".."): symlinks
// are deliberately NOT resolved, so on Haiku a /tmp path keeps the spelling the
// project file stored and the folder listing still matches it.
std::string NormalizePath(const std::string& path);

// A stored media path as ProjectIO resolves it: relative paths are taken
// relative to the project file's folder, absolute ones are left alone.
std::string ResolveMediaPath(const std::string& stored,
                             const std::string& projectDir);

// A copy the archive performs: `from` is an existing file, `to` its place in
// the destination folder.
struct ArchiveCopy {
    std::string from;
    std::string to;
};

// The audio files directly in `directory` that no clip of `p` references,
// as full paths, sorted by name. `directory` is the project's own folder;
// `projectPath` is where the project file is (or will be), which is what the
// clips' relative paths are resolved against.
//
// Only regular files directly in the folder are considered: subdirectories are
// not walked, and symlinks are neither listed nor followed (a link pointing out
// of the folder is not this project's media, and the caller deletes what it is
// given). The project file itself is never listed, whatever it is named.
std::vector<std::string> UnreferencedAudioFiles(const Project& p,
                                                const std::string& projectPath,
                                                const std::string& directory);

// What File > Archive Project copies: the project file, then one copy per
// distinct referenced media file that exists (sorted by source path), each
// keeping its relative layout under `destinationDir` -- a relative sub-path
// keeps its subdirectory, a file beside the project lands beside the archived
// project, and a file from outside the project's folder (whose stored path was
// absolute anyway) goes beside it by name. A referenced file that is already
// missing from disk is left out rather than reported: the copy carries what
// there is to carry.
std::vector<ArchiveCopy> ArchivePlan(const Project& p,
                                     const std::string& projectPath,
                                     const std::string& destinationDir);

} // namespace daw
