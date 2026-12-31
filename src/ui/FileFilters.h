// FileFilters — the BRefFilter the file panels use (HIG C-13, "make a filter
// that shows only those types of entries").
//
// The HIG warns against over-filtering: a file whose MIME type was never
// identified must not vanish from the list. So a row is shown when its suffix
// is one the panel is for, OR when the file has no type at all; directories
// always show (they are how the user navigates).
//
// BFilePanel never owns its filter — the window keeps it (InstrumentWindow's
// SoundfontFilter is the precedent).
#pragma once

#include <Entry.h>
#include <FilePanel.h>   // BRefFilter
#include <Node.h>

#include <string.h>    // strcmp, strrchr
#include <strings.h>   // strcasecmp

#include <string>
#include <vector>

namespace daw {

class SuffixRefFilter : public BRefFilter {
public:
    // `suffixes` carry the dot and are compared case-insensitively
    // (".dawproj"). An empty list filters nothing.
    SuffixRefFilter(std::initializer_list<const char*> suffixes) {
        for (const char* s : suffixes) fSuffixes.push_back(s);
    }

    bool Filter(const entry_ref* ref, BNode* node, struct stat_beos*,
                const char* mime) override {
        if (node != nullptr && node->IsDirectory()) return true;
        if (ref == nullptr || ref->name == nullptr) return false;
        if (fSuffixes.empty()) return true;   // no constraint at all
        const char* dot = strrchr(ref->name, '.');
        if (dot != nullptr) {
            for (const std::string& s : fSuffixes)
                if (strcasecmp(dot, s.c_str()) == 0) return true;
        }
        // Untyped (or never-identified) files stay visible: the HIG's own
        // warning — a type the system does not know is not a reason to hide
        // the file.
        if (mime == nullptr || mime[0] == '\0') return true;
        return strcmp(mime, "application/octet-stream") == 0;
    }

private:
    std::vector<std::string> fSuffixes;
};

} // namespace daw
