// Host tests for the kit-free Cleanup Unused Media / Archive Project rules
// (src/model/MediaCleanup.h): which files a folder holds that no clip uses,
// and what an archive copies where. Both walk a real directory, so the fixture
// is a real one under /tmp.
#include "../src/model/MediaCleanup.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                       \
    do { ++g_checks; if (!(cond)) { ++g_fails;                            \
        std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); }   \
    } while (0)

using namespace daw;

static std::string Dir(const char* name) {
    return std::string("/tmp/haiku_daw_cleanup_") + name;
}

static void MakeDir(const std::string& d) { mkdir(d.c_str(), 0755); }

// A fixture file. The bytes do not matter: nothing here opens the audio, and
// the rules are about names and existence.
static void Touch(const std::string& path) {
    std::ofstream f(path, std::ios::trunc | std::ios::binary);
    f << "RIFF";
}

static Clip MakeClip(ClipId id, const std::string& sourcePath) {
    Clip c;
    c.id = id;
    c.lengthFrames = 48000;
    c.sourcePath = sourcePath;
    return c;
}

static void AddClipTrack(Project& p, const std::vector<Clip>& clips) {
    Track t;
    t.id = p.NextTrackId();
    t.name = "t";
    t.clips = clips;
    p.AddTrack(t);
}

// The base name of a path, for readable assertions.
static std::string Base(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

static std::vector<std::string> Bases(const std::vector<std::string>& paths) {
    std::vector<std::string> out;
    for (const std::string& p : paths) out.push_back(Base(p));
    return out;
}

static bool Has(const std::vector<std::string>& v, const std::string& s) {
    for (const std::string& x : v) if (x == s) return true;
    return false;
}

int main() {
    // --- the suffix rule ----------------------------------------------------
    CHECK(IsAudioFileName("a.wav"));
    CHECK(IsAudioFileName("A.WAV"));
    CHECK(IsAudioFileName("take.AifF"));
    CHECK(IsAudioFileName("x.aifc"));
    CHECK(IsAudioFileName("x.flac"));
    CHECK(IsAudioFileName("x.ogg"));
    CHECK(IsAudioFileName("x.oga"));
    CHECK(!IsAudioFileName("x.mp3"));
    CHECK(!IsAudioFileName("wav"));
    CHECK(!IsAudioFileName(""));

    // --- normalize / resolve (the ProjectIO path rule) ----------------------
    CHECK(NormalizePath("/a/b/") == "/a/b");
    CHECK(NormalizePath("/a//b/./c") == "/a/b/c");
    CHECK(NormalizePath("/a/b/../c") == "/a/c");
    CHECK(NormalizePath("rel/x") == "rel/x");
    CHECK(NormalizePath("") == "");
    CHECK(ResolveMediaPath("used.wav", "/proj") == "/proj/used.wav");
    CHECK(ResolveMediaPath("/elsewhere/x.wav", "/proj") == "/elsewhere/x.wav");
    CHECK(ResolveMediaPath("used.wav", "") == "used.wav");

    // --- the fixture folder -------------------------------------------------
    const std::string dir = Dir("proj");
    MakeDir(dir);
    const std::string sub = dir + "/sub";
    MakeDir(sub);
    const std::string projectPath = dir + "/song.dawproj";

    Touch(dir + "/used.wav");          // referenced, relative
    Touch(dir + "/also.wav");          // referenced, absolute
    Touch(dir + "/zz-unused.wav");     // not referenced
    Touch(dir + "/aa-unused.WAV");     // not referenced, upper-case suffix
    Touch(dir + "/unused.aiff");       // not referenced, another suffix
    Touch(dir + "/notes.txt");         // not audio
    Touch(dir + "/sketch.mp3");        // not an audio suffix we handle
    Touch(dir + "/noext");             // no suffix at all
    Touch(sub + "/inner.wav");         // in a subdirectory: never listed
    Touch(projectPath);

    Project p;
    AddClipTrack(p, { MakeClip(1, "used.wav"),                 // relative -> dir
                      MakeClip(2, dir + "/also.wav"),          // absolute
                      MakeClip(3, "gone.wav") });              // missing file

    // --- UnreferencedAudioFiles --------------------------------------------
    {
        const std::vector<std::string> unused =
            UnreferencedAudioFiles(p, projectPath, dir);
        // The referenced ones are gone from the list, the missing reference is
        // simply absent, and sorting is by name.
        CHECK(Bases(unused) == (std::vector<std::string>{
                  "aa-unused.WAV", "unused.aiff", "zz-unused.wav" }));
        CHECK(!Has(unused, dir + "/used.wav"));
        CHECK(!Has(unused, dir + "/also.wav"));
        // Not audio, never an audio file.
        CHECK(!Has(unused, dir + "/notes.txt"));
        CHECK(!Has(unused, dir + "/sketch.mp3"));
        CHECK(!Has(unused, dir + "/noext"));
        // Subdirectories are not walked.
        CHECK(!Has(unused, sub + "/inner.wav"));
        // Every entry is a full path inside the folder it was asked about.
        for (const std::string& path : unused)
            CHECK(path.compare(0, dir.size() + 1, dir + "/") == 0);
    }

    // A trailing slash on the folder is the same folder.
    CHECK(UnreferencedAudioFiles(p, projectPath, dir + "/")
          == UnreferencedAudioFiles(p, projectPath, dir));

    // The project file is never listed, even when it is named like audio (a
    // clip that references nothing at all still leaves the project alone).
    {
        const std::string oddProject = dir + "/odd.wav";
        Touch(oddProject);
        Project empty;
        const std::vector<std::string> unused =
            UnreferencedAudioFiles(empty, oddProject, dir);
        CHECK(!Has(unused, NormalizePath(oddProject)));
        CHECK(Has(unused, dir + "/used.wav"));   // no clip references it now
        std::remove(oddProject.c_str());
    }

    // A folder that does not exist (or cannot be opened) is an empty answer,
    // not a crash.
    CHECK(UnreferencedAudioFiles(p, projectPath, dir + "/nope").empty());

    // A symlink named like a take is not this project's media: it is not
    // listed, so the cleanup can never unlink something outside the folder.
    {
        const std::string outside = Dir("outside.wav");
        Touch(outside);
        const std::string link = dir + "/link.wav";
        if (symlink(outside.c_str(), link.c_str()) == 0) {
            const std::vector<std::string> unused =
                UnreferencedAudioFiles(p, projectPath, dir);
            CHECK(!Has(unused, link));
            std::remove(link.c_str());
        }
        std::remove(outside.c_str());
    }

    // --- ArchivePlan --------------------------------------------------------
    const std::string dest = Dir("archive");
    MakeDir(dest);
    {
        // A referenced file under a relative sub-path, and one from a folder of
        // its own outside the project's; plus a second clip naming `used.wav`
        // again.
        const std::string otherDir = Dir("other");
        MakeDir(otherDir);
        const std::string elsewhere = otherDir + "/elsewhere.wav";
        Touch(elsewhere);
        MakeDir(dir + "/media");
        Touch(dir + "/media/kick.wav");

        Project q = p;
        AddClipTrack(q, { MakeClip(4, "used.wav"),          // same file again
                          MakeClip(5, "media/kick.wav"),    // relative sub-path
                          MakeClip(6, elsewhere) });        // outside the folder
        const std::vector<ArchiveCopy> plan =
            ArchivePlan(q, projectPath, dest);
        std::vector<std::string> tos;
        for (const ArchiveCopy& c : plan) tos.push_back(c.to);

        // The project itself first, by its own name, then the four distinct
        // existing media files the clips name.
        CHECK(plan.size() == 5);
        CHECK(plan[0].from == projectPath);
        CHECK(plan[0].to == dest + "/song.dawproj");

        // `used.wav` appears ONCE however many clips name it, beside the
        // archived project (as does the one referenced by an absolute path
        // that happens to sit in the project's folder).
        int usedCopies = 0;
        for (const ArchiveCopy& c : plan)
            if (Base(c.to) == "used.wav") usedCopies++;
        CHECK(usedCopies == 1);
        CHECK(Has(tos, dest + "/used.wav"));
        CHECK(Has(tos, dest + "/also.wav"));
        // The relative sub-path keeps its subdirectory, so the archived
        // project's own relative reference still resolves.
        CHECK(Has(tos, dest + "/media/kick.wav"));
        // A file from outside the project's folder has no relative layout to
        // keep: it lands beside the archived project by name.
        CHECK(Has(tos, dest + "/elsewhere.wav"));
        // The missing reference copies nothing.
        bool anyGone = false;
        for (const ArchiveCopy& c : plan)
            if (Base(c.from) == "gone.wav") anyGone = true;
        CHECK(!anyGone);
        // Nothing unreferenced is dragged along.
        for (const ArchiveCopy& c : plan)
            CHECK(Base(c.from) != "zz-unused.wav"
                  && Base(c.from) != "aa-unused.WAV"
                  && Base(c.from) != "unused.aiff");
        // Every copy goes UNDER the destination folder it was given (never an
        // absolute source path rebuilt there), and the media copies are ordered
        // by source path so the plan is deterministic.
        for (const ArchiveCopy& c : plan)
            CHECK(c.to.compare(0, dest.size() + 1, dest + "/") == 0);
        for (size_t i = 2; i < plan.size(); i++)
            CHECK(plan[i - 1].from <= plan[i].from);
        std::remove(elsewhere.c_str());
        rmdir(otherDir.c_str());
    }

    // --- a clip whose spelling differs in case still protects the file -------
    // Haiku's BFS is case-insensitive, so a clip stored as "USED.WAV" plays the
    // folder's used.wav; the cleanup must not call it unreferenced.
    {
        Project ci;   // nothing else referenced: used.wav is protected by case alone
        AddClipTrack(ci, { MakeClip(7, "USED.WAV") });
        const std::vector<std::string> unused =
            UnreferencedAudioFiles(ci, projectPath, dir);
        CHECK(!Has(unused, dir + "/used.wav"));
        CHECK(Has(unused, dir + "/also.wav"));
        CHECK(Has(unused, dir + "/zz-unused.wav"));
    }

    // --- two sources with one basename keep both copies ----------------------
    // Distinct files that land on the same destination name (two outside files
    // sharing a basename, or an outside one named like the project's own) must
    // not overwrite each other: the later one gets " 2" before its suffix.
    {
        const std::string oa = Dir("otherA");
        const std::string ob = Dir("otherB");
        MakeDir(oa);
        MakeDir(ob);
        Touch(oa + "/dupe.wav");
        Touch(ob + "/dupe.wav");
        Touch(oa + "/used.wav");
        Project c = p;
        AddClipTrack(c, { MakeClip(8, oa + "/dupe.wav"),
                          MakeClip(9, ob + "/dupe.wav"),
                          MakeClip(10, oa + "/used.wav") });
        const std::vector<ArchiveCopy> plan = ArchivePlan(c, projectPath, dest);
        std::vector<std::string> tos;
        for (const ArchiveCopy& e : plan) tos.push_back(e.to);
        int dupes = 0;
        for (size_t i = 0; i < tos.size(); i++)
            for (size_t j = i + 1; j < tos.size(); j++)
                if (tos[i] == tos[j]) dupes++;
        CHECK(dupes == 0);
        // Nothing dropped to dodge the clash: project + five distinct media.
        CHECK(plan.size() == 6);
        CHECK(Has(tos, dest + "/dupe.wav"));
        CHECK(Has(tos, dest + "/dupe 2.wav"));
        CHECK(Has(tos, dest + "/used.wav"));
        CHECK(Has(tos, dest + "/used 2.wav"));
        std::remove((oa + "/dupe.wav").c_str());
        std::remove((ob + "/dupe.wav").c_str());
        std::remove((oa + "/used.wav").c_str());
        rmdir(oa.c_str());
        rmdir(ob.c_str());
    }

    // --- an empty project archives just the project file --------------------
    {
        Project r;
        const std::vector<ArchiveCopy> plan =
            ArchivePlan(r, projectPath, dest + "/");
        CHECK(plan.size() == 1);
        CHECK(plan[0].to == dest + "/song.dawproj");
    }

    // --- cleanup after the fixture -----------------------------------------
    std::remove((dir + "/used.wav").c_str());
    std::remove((dir + "/also.wav").c_str());
    std::remove((dir + "/zz-unused.wav").c_str());
    std::remove((dir + "/aa-unused.WAV").c_str());
    std::remove((dir + "/unused.aiff").c_str());
    std::remove((dir + "/notes.txt").c_str());
    std::remove((dir + "/sketch.mp3").c_str());
    std::remove((dir + "/noext").c_str());
    std::remove((dir + "/media/kick.wav").c_str());
    rmdir((dir + "/media").c_str());
    std::remove((sub + "/inner.wav").c_str());
    rmdir(sub.c_str());
    std::remove(projectPath.c_str());
    rmdir(dir.c_str());
    rmdir(dest.c_str());

    std::printf("\n%d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
