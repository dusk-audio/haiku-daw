// The file panels' ref filters (HIG C-13). Included by ui_functional_tests.cpp
// after the common helpers. What a filter shows is a File-Panel question, so
// it is checked with real files and the real BNodeInfo type, not mocked.
#pragma once

#include "../src/ui/FileFilters.h"

#include <File.h>
#include <NodeInfo.h>
#include <sys/stat.h>   // mkdir

static void TestFileFilters() {
    std::printf("file panel filters ...\n");
    const char* dir = "/tmp/haiku_daw_filter_test";
    mkdir(dir, 0755);
    const char* names[3] = { "a.wav", "b.txt", "noext" };
    for (const char* n : names) {
        std::string path = std::string(dir) + "/" + n;
        BFile f(path.c_str(), B_CREATE_FILE | B_WRITE_ONLY);
        f.Write("x", 1);
    }
    // Let the MIME database type them by their names (a .txt becomes
    // text/plain); B_UPDATE_MIME_INFO_NO_FORCE never overrules a set type.
    for (const char* n : names) {
        std::string path = std::string(dir) + "/" + n;
        update_mime_info(path.c_str(), 0, 1, B_UPDATE_MIME_INFO_NO_FORCE);
    }

    SuffixRefFilter audio({ ".wav", ".flac" });
    for (const char* n : names) {
        std::string path = std::string(dir) + "/" + n;
        BEntry entry(path.c_str());
        entry_ref ref;
        CHECK(entry.GetRef(&ref) == B_OK);
        BNode node(path.c_str());
        char mime[B_MIME_TYPE_LENGTH * 2];
        mime[0] = '\0';
        BNodeInfo info(&node);
        if (info.GetType(mime) != B_OK) mime[0] = '\0';
        const bool shown = audio.Filter(&ref, &node, nullptr,
                                        mime[0] != '\0' ? mime : nullptr);
        const bool typed = mime[0] != '\0'
                        && std::strcmp(mime, "application/octet-stream") != 0;
        std::printf("  %-6s mime %-22s -> %s\n", n,
                    mime[0] ? mime : "(none)", shown ? "shown" : "hidden");
        if (std::strcmp(n, "a.wav") == 0)
            CHECK(shown);                       // the suffix the panel is for
        else if (typed)
            CHECK(!shown);                      // typed as something else
        else
            CHECK(shown);                       // untyped: kept (HIG)
    }

    // A folder always shows: it is how the user navigates.
    BEntry dirEntry(dir);
    entry_ref dirRef;
    CHECK(dirEntry.GetRef(&dirRef) == B_OK);
    BNode dirNode(dir);
    CHECK(audio.Filter(&dirRef, &dirNode, nullptr, nullptr));

    // A filter with no suffixes filters nothing; no name at all is refused.
    SuffixRefFilter none({});
    {
        std::string path = std::string(dir) + "/b.txt";
        BEntry e(path.c_str());
        entry_ref ref;
        CHECK(e.GetRef(&ref) == B_OK);
        BNode node(path.c_str());
        CHECK(none.Filter(&ref, &node, nullptr, "text/plain"));
        CHECK(!none.Filter(nullptr, nullptr, nullptr, nullptr));
        CHECK(!audio.Filter(nullptr, nullptr, nullptr, "text/plain"));
    }
}
