// The transport buttons' glyphs sit in the middle of their buttons.
// Included by ui_functional_tests.cpp after the common helpers; the pixels are
// read back from the screen, because the bug this guards was made of pixels
// (the forward arrows ended 3 px outside their own button).
#pragma once

#include <Bitmap.h>
#include <Screen.h>

static void TestTransportGlyphs(MainWindow* win) {
    std::printf("transport glyph centring ...\n");
    HideOtherWindows(win);
    BView* bar = win->TransportBarView();
    CHECK(bar != nullptr);
    if (bar == nullptr) return;

    // Every button's screen rect (Rtz .. Punch), from the view the user sees.
    struct Glyph { const char* name; BRect screen; };
    static const char* const kNames[9] = { "rtz", "rewind", "forward", "play",
                                           "stop", "rec", "loop", "click",
                                           "punch" };
    Glyph glyphs[9];
    BRect barScreen;
    if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
    barScreen = bar->ConvertToScreen(bar->Bounds());
    bool haveRects = true;
    for (int i = 0; i < 9; i++) {
        const BRect r = win->TransportButtonRect(i);
        if (!r.IsValid()) { haveRects = false; continue; }
        glyphs[i].name = kNames[i];
        glyphs[i].screen = bar->ConvertToScreen(r);
    }
    win->Unlock();
    CHECK(haveRects);
    if (!haveRects) return;

    auto bitmap = std::make_unique<BBitmap>(
        BRect(0, 0, barScreen.Width(), barScreen.Height()), B_RGB32);
    CHECK(bitmap->InitCheck() == B_OK);
    if (bitmap->InitCheck() != B_OK) return;
    BScreen screen;
    CHECK(screen.IsValid());
    if (!screen.IsValid()) return;
    CHECK(screen.ReadBitmap(bitmap.get(), false, &barScreen) == B_OK);

    auto lum = [&](int x, int y) -> float {
        const auto* bits = static_cast<const uint8*>(bitmap->Bits());
        const uint8* p = bits + y * bitmap->BytesPerRow() + x * 4;
        return 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2];
    };

    for (int i = 0; i < 9; i++) {
        const BRect r = glyphs[i].screen;
        const int x0 = (int)std::ceil(r.left - barScreen.left) + 3;
        const int x1 = (int)std::floor(r.right - barScreen.left) - 3;
        const int y0 = (int)std::ceil(r.top - barScreen.top) + 3;
        const int y1 = (int)std::floor(r.bottom - barScreen.top) - 3;
        if (x1 <= x0 || y1 <= y0) { CHECK(false); continue; }
        const float bg = lum(x0, y0);   // the button's own fill, corner
        int minx = x1, maxx = x0, miny = y1, maxy = y0;
        double sum = 0.0, sumX = 0.0, sumY = 0.0;
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                const float d = std::fabs(lum(x, y) - bg);
                if (d < 60.0f) continue;            // the button's own fill
                const double w = d;
                sum += w; sumX += w * x; sumY += w * y;
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
        if (sum <= 0.0) {
            std::printf("  glyph %s: no ink found\n", glyphs[i].name);
            CHECK(false);
            continue;
        }
        // The button's centre, in the same bitmap coordinates.
        const float cxb = ((r.left + r.right) * 0.5f) - barScreen.left;
        const float cyb = ((r.top + r.bottom) * 0.5f) - barScreen.top;
        const double centroidX = sumX / sum, centroidY = sumY / sum;
        const float boxCentreX = (minx + maxx) * 0.5f;
        const float boxCentreY = (miny + maxy) * 0.5f;
        const float dxC = (float)(centroidX - cxb), dyC = (float)(centroidY - cyb);
        const float dxB = boxCentreX - cxb, dyB = boxCentreY - cyb;
        std::printf("  glyph %-7s centroid %+.1f,%+.1f  box %+.1f,%+.1f\n",
                    glyphs[i].name, dxC, dyC, dxB, dyB);
        // The BOUNDING BOX is the rule: a pair of arrows or a triangle points
        // one way, so its ink mass is not the middle even when the shape is
        // centred (forward's centroid sits 1.5 px left, the metronome's 2.6 px
        // low — their boxes are on the middle). Play's box is 1 px wide of
        // centre on purpose: a triangle reads centred with its centroid on the
        // middle, so the box moves toward the apex.
        CHECK(std::fabs(dxB) <= 2.0f && std::fabs(dyB) <= 2.0f);
    }
}
