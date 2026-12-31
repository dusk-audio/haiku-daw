#include "MediaCleanup.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <set>

namespace daw {

namespace {

const char* const kAudioSuffixes[] = {
    ".wav", ".aif", ".aiff", ".aifc", ".flac", ".ogg", ".oga"
};

// ASCII lower-casing for a file NAME: an extension is ASCII by definition, and
// tolower() with a locale would be a dependency for no gain.
std::string Lower(const std::string& s) {
    std::string o = s;
    for (char& c : o)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return o;
}

std::string DirOf(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string BaseNameOf(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string JoinPath(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    if (dir[dir.size() - 1] == '/') return dir + name;
    return dir + "/" + name;
}

// `path` relative to `base` when it lives UNDER it ("" otherwise). Both are
// already normalised, so a plain prefix test is the whole rule -- and the
// trailing slash is what keeps "/tmp/a" from swallowing "/tmp/ab".
std::string RelativeUnder(const std::string& path, const std::string& base) {
    if (base.empty() || path.empty()) return std::string();
    const std::string prefix = base == "/" ? base : base + "/";
    if (path.size() <= prefix.size()) return std::string();
    if (path.compare(0, prefix.size(), prefix) != 0) return std::string();
    return path.substr(prefix.size());
}

} // namespace

bool IsAudioFileName(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    const std::string ext = Lower(name.substr(dot));
    for (const char* suffix : kAudioSuffixes)
        if (ext == suffix) return true;
    return false;
}

std::string NormalizePath(const std::string& path) {
    if (path.empty()) return path;
    const bool absolute = path[0] == '/';
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == '/') i++;
        const size_t start = i;
        while (i < path.size() && path[i] != '/') i++;
        if (i == start) break;
        const std::string seg = path.substr(start, i - start);
        if (seg == ".") continue;
        if (seg == "..") {
            // Fold onto the segment before it; a leading ".." of a RELATIVE
            // path has nothing to fold into and has to stay.
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (!absolute) parts.push_back(seg);
            continue;
        }
        parts.push_back(seg);
    }
    std::string out = absolute ? "/" : "";
    for (size_t k = 0; k < parts.size(); k++) {
        if (k) out += "/";
        out += parts[k];
    }
    return out;
}

std::string ResolveMediaPath(const std::string& stored,
                             const std::string& projectDir) {
    if (stored.empty() || stored[0] == '/' || projectDir.empty())
        return stored;
    return projectDir + "/" + stored;
}

std::vector<std::string> UnreferencedAudioFiles(const Project& p,
                                                const std::string& projectPath,
                                                const std::string& directory) {
    std::vector<std::string> out;
    const std::string dir = NormalizePath(directory);
    if (dir.empty()) return out;
    const std::string projectDir = DirOf(projectPath);
    const std::string projectFile = NormalizePath(projectPath);

    // Everything a clip names, in the form the folder listing will produce.
    // MIDI regions are not consulted: they carry their notes inline, so no clip
    // of theirs names a file.
    // Compared lower-cased: Haiku's BFS is case-insensitive, so a clip stored
    // as "Kick.wav" plays a file the folder calls "kick.wav". A byte-exact
    // test would call that file unreferenced and the cleanup would delete
    // audio the project uses -- the safe direction is to treat the two as one.
    std::set<std::string> referenced;
    for (const Track& t : p.Tracks())
        for (const Clip& c : t.clips) {
            if (c.sourcePath.empty()) continue;
            referenced.insert(Lower(
                NormalizePath(ResolveMediaPath(c.sourcePath, projectDir))));
        }

    DIR* d = opendir(dir.c_str());
    if (d == nullptr) return out;   // no folder to clean: an empty answer
    while (struct dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        if (!IsAudioFileName(name)) continue;
        const std::string full = JoinPath(dir, name);
        if (Lower(full) == Lower(projectFile)) continue;
        if (referenced.count(Lower(full)) != 0) continue;
        // lstat, not stat: a symlink named like a take is NOT a file of this
        // project's media, and the caller deletes what it is handed.
        struct stat st;
        if (lstat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        out.push_back(full);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<ArchiveCopy> ArchivePlan(const Project& p,
                                     const std::string& projectPath,
                                     const std::string& destinationDir) {
    std::vector<ArchiveCopy> plan;
    const std::string dest = NormalizePath(destinationDir);
    if (dest.empty() || projectPath.empty()) return plan;
    const std::string projectDir = DirOf(projectPath);
    const std::string projectFile = NormalizePath(projectPath);
    const std::string projectDirNorm = NormalizePath(projectDir);

    // The project itself first: the media goes beside it (or under it), so the
    // copy's relative paths are the ones it was saved with.
    plan.push_back(ArchiveCopy{ projectPath, JoinPath(dest, BaseNameOf(projectPath)) });

    std::vector<ArchiveCopy> media;
    std::set<std::string> seen;   // distinct files: two clips may name one wav
    for (const Track& t : p.Tracks())
        for (const Clip& c : t.clips) {
            if (c.sourcePath.empty()) continue;
            const std::string from = ResolveMediaPath(c.sourcePath, projectDir);
            const std::string key = NormalizePath(from);
            if (key.empty() || key == projectFile) continue;
            if (!seen.insert(key).second) continue;
            struct stat st;
            if (stat(from.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
                continue;   // nothing on disk to copy
            std::string rel = RelativeUnder(key, projectDirNorm);
            if (rel.empty()) rel = BaseNameOf(key);
            media.push_back(ArchiveCopy{ from, JoinPath(dest, rel) });
        }
    std::sort(media.begin(), media.end(),
              [](const ArchiveCopy& a, const ArchiveCopy& b) {
                  return a.from < b.from;
              });
    // Two distinct sources can land on one destination name: two files from
    // different folders outside the project sharing a basename, or a file
    // beside the project named like one taken from elsewhere. The copy would
    // silently overwrite the first take with the second, so a colliding name
    // gets " 2", " 3", ... before its suffix (the name a Tracker user would
    // give the second copy). Compared lower-cased for the case-insensitive
    // filesystem the destination usually sits on.
    std::set<std::string> taken;
    taken.insert(Lower(plan[0].to));     // the project file's own name
    for (ArchiveCopy& copy : media) {
        const std::string wanted = copy.to;
        std::string candidate = wanted;
        const size_t slash = wanted.find_last_of('/');
        const size_t dot = wanted.find_last_of('.');
        const bool hasExt = dot != std::string::npos
                            && (slash == std::string::npos || dot > slash + 1);
        for (int n = 2; taken.count(Lower(candidate)) != 0; n++) {
            const std::string suffix = " " + std::to_string(n);
            candidate = hasExt
                ? wanted.substr(0, dot) + suffix + wanted.substr(dot)
                : wanted + suffix;
        }
        copy.to = candidate;
        taken.insert(Lower(candidate));
    }
    for (const ArchiveCopy& copy : media) plan.push_back(copy);
    return plan;
}

} // namespace daw
