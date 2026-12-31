// File ▸ Archive Project. Included by ui_functional_tests.cpp after the common
// helpers. The folder panel's answer is posted exactly as the panel posts it
// (MSG_ARCHIVE_REF with the chosen directory's ref), and the result is read
// back from disk: the project file and both referenced media landed under the
// destination, an unreferenced take did not, and the status line names the
// folder. A second request targeting the project's own folder -- directly and
// through a symlink -- is refused before anything is copied onto itself.
#pragma once

#include <Entry.h>

#include <sys/stat.h>
#include <unistd.h>

static off_t ArchivePathSize(const std::string& path) {
    BEntry e(path.c_str());
    off_t size = -1;
    if (e.Exists() && e.GetSize(&size) == B_OK) return size;
    return -1;
}

static void TestArchiveProject(MainWindow* win, Project& project) {
    HideOtherWindows(win);
    CHECK(WaitQuiet());
    std::printf("archive project ...\n");

    const std::string srcDir = "/tmp/haiku_daw_ui_archive_src";
    const std::string destDir = "/tmp/haiku_daw_ui_archive_dest";
    const std::string linkDir = "/tmp/haiku_daw_ui_archive_link";
    const std::string projectPath = srcDir + "/song.dawproj";
    const std::string used1 = srcDir + "/used1.wav";
    const std::string used2 = srcDir + "/used2.wav";
    const std::string unused = srcDir + "/unused.wav";
    const std::string destProject = destDir + "/song.dawproj";
    const std::string destUsed1 = destDir + "/used1.wav";
    const std::string destUsed2 = destDir + "/used2.wav";
    const std::string destUnused = destDir + "/unused.wav";

    auto cleanup = [&] {
        std::remove(linkDir.c_str());
        std::remove(destProject.c_str());
        std::remove(destUsed1.c_str());
        std::remove(destUsed2.c_str());
        std::remove(destUnused.c_str());
        rmdir(destDir.c_str());
        std::remove(projectPath.c_str());
        std::remove(used1.c_str());
        std::remove(used2.c_str());
        std::remove(unused.c_str());
        rmdir(srcDir.c_str());
    };
    cleanup();   // a previous interrupted run must not decide this one
    mkdir(srcDir.c_str(), 0755);
    mkdir(destDir.c_str(), 0755);

    CHECK(WriteSilentWav(used1));
    CHECK(WriteSilentWav(used2));
    CHECK(WriteSilentWav(unused));

    // The project's clips name the two referenced takes relative to the
    // project file's folder (the same rule ProjectIO saves and resolves);
    // `unused.wav` sits beside them with nothing naming it.
    {
        Project fixture;
        fixture.sampleRate = project.sampleRate;
        Track t;
        t.id = fixture.NextTrackId();
        t.type = TrackType::Audio;
        t.name = "archive-src";
        Clip a;
        a.id = fixture.NextClipId();
        a.startFrame = 0;
        a.lengthFrames = 4800;
        a.sourcePath = "used1.wav";
        t.clips.push_back(a);
        Clip b;
        b.id = fixture.NextClipId();
        b.startFrame = 4800;
        b.lengthFrames = 4800;
        b.sourcePath = "used2.wav";
        t.clips.push_back(b);
        CHECK(fixture.AddTrack(t));
        CHECK(ProjectIO::Save(fixture, projectPath));
    }

    entry_ref projRef;
    CHECK(BEntry(projectPath.c_str()).GetRef(&projRef) == B_OK);
    BMessage open(MSG_OPEN_REF);
    open.AddRef("refs", &projRef);
    win->PostMessage(&open);
    CHECK(WaitFor([&] {
        if (win->LockWithTimeout(1000000) != B_OK) return false;
        const bool loaded = project.Tracks().size() == 1
                         && project.Tracks().front().name == "archive-src";
        win->Unlock();
        return loaded;
    }));

    // --- archive into a folder of its own ----------------------------------
    entry_ref destRef;
    CHECK(BEntry(destDir.c_str()).GetRef(&destRef) == B_OK);
    BMessage archive(MSG_ARCHIVE_REF);
    archive.AddRef("refs", &destRef);
    win->PostMessage(&archive);
    CHECK(WaitFor([&] {
        return FileExists(destProject) && FileExists(destUsed1)
            && FileExists(destUsed2);
    }));
    // The status line is set only after every copy finished, so waiting for it
    // also closes the race between "the file exists" and "the bytes landed".
    CHECK(WaitFor([&] {
        return TransportStatus(win) == "Archived to haiku_daw_ui_archive_dest";
    }));
    CHECK(FileExists(destProject));
    CHECK(FileExists(destUsed1));
    CHECK(FileExists(destUsed2));
    // Nothing unreferenced is dragged along.
    CHECK(!FileExists(destUnused));
    // The copies are whole, not merely present.
    CHECK(ArchivePathSize(destProject) == ArchivePathSize(projectPath));
    CHECK(ArchivePathSize(destProject) > 0);
    CHECK(ArchivePathSize(destUsed1) == ArchivePathSize(used1));
    CHECK(ArchivePathSize(destUsed2) == ArchivePathSize(used2));
    Shot("ux-archive");

    // --- the project's own folder is refused, whatever its spelling --------
    const off_t projectBefore = ArchivePathSize(projectPath);
    const off_t used1Before = ArchivePathSize(used1);
    const off_t used2Before = ArchivePathSize(used2);
    const off_t unusedBefore = ArchivePathSize(unused);
    CHECK(projectBefore > 0 && used1Before > 0 && used2Before > 0
          && unusedBefore > 0);

    auto archiveRefused = [&](const std::string& dir) {
        entry_ref ref;
        CHECK(BEntry(dir.c_str()).GetRef(&ref) == B_OK);
        BMessage m(MSG_ARCHIVE_REF);
        m.AddRef("refs", &ref);
        win->PostMessage(&m);
        CHECK(WaitFor([&] { return AlertUp("Archive Project"); }));
        CHECK(AnswerAlertWhenUp("Archive Project", 0));
        CHECK(WaitFor([&] { return !AlertUp("Archive Project"); }));
        // Identity, not the spelling: a copy onto itself would have truncated
        // the source in place (B_ERASE_FILE before the read).
        CHECK(ArchivePathSize(projectPath) == projectBefore);
        CHECK(ArchivePathSize(used1) == used1Before);
        CHECK(ArchivePathSize(used2) == used2Before);
        CHECK(ArchivePathSize(unused) == unusedBefore);
    };

    archiveRefused(srcDir);
    if (symlink(srcDir.c_str(), linkDir.c_str()) == 0) {
        archiveRefused(linkDir);
    } else {
        std::printf("  symlink unavailable: alias guard not driven\n");
    }

    HideOtherWindows(win);
    CHECK(WaitQuiet());
    cleanup();
}
