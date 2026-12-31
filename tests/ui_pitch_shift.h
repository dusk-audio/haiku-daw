// Clip pitch-shift (package 64). Included by ui_functional_tests.cpp after the
// common helpers. The clip strip's pitch field is the edit control (wheel:
// one semitone per notch, Shift: fine; vertical drag with the pointer, Shift:
// fine); the clip menu's entries run the same public path. A pitch edit touches
// ONLY the pitch — position, trim and stretch stay put — and it is one
// "Pitch Shift Clip" undo step, clamped to +-12.
#pragma once

static void TestClipPitch(MainWindow* win, Project& project,
                          CommandStack* stack) {
    HideOtherWindows(win);
    CHECK(WaitQuiet());
    std::printf("test_clip_pitch\n");

    const char* kPath = "/tmp/haiku_daw_ui_pitch.wav";
    const Frame kFile = 96000, kLen = 96000;   // 2 s source, 2 s clip
    {
        std::remove(kPath);
        WavWriter w;
        CHECK(w.OpenFormat(kPath, 48000, 2, 16, false));
        std::vector<int16_t> d((size_t)kFile * 2, 0);
        for (size_t i = 0; i < (size_t)kFile; i++) {
            const int16_t v = (int16_t)(6000.0
                * std::sin(2.0 * M_PI * 440.0 * (double)i / 48000.0));
            d[i * 2 + 0] = v;
            d[i * 2 + 1] = v;
        }
        CHECK(w.WriteInt16(d.data(), (ssize_t)d.size()));
        CHECK(w.Close());
    }

    Track ta;
    ta.id   = project.NextTrackId();
    ta.type = TrackType::Audio;
    ta.name = "pitch";
    Clip ac;
    ac.id           = project.NextClipId();
    ac.startFrame   = 0;
    ac.lengthFrames = kLen;
    ac.sourceOffset = 0;
    ac.sourcePath   = kPath;
    ta.clips.push_back(ac);
    CHECK(LockedAddTrack(win, project, ta));
    snooze(120000);

    TimelineView* tv = nullptr;
    int laneIdx = -1;
    if (win->LockWithTimeout(1000000) == B_OK) {
        tv = dynamic_cast<TimelineView*>(win->FindView("timeline"));
        laneIdx = project.IndexOfTrack(ta.id);
        win->Unlock();
    }
    CHECK(tv != nullptr);
    CHECK(laneIdx >= 0);
    if (!tv || laneIdx < 0) return;

    // A known zoom and scroll: the clip spans ~300 px so its strip (and the
    // pitch field at the strip's right end) is on screen, and its lane is at
    // the top of the lane area.
    if (win->LockWithTimeout(1000000) == B_OK) {
        const double wantFpp = (double)kLen / 300.0;
        const float cx = (HeaderWidth() + tv->Bounds().right) * 0.5f;
        tv->ZoomAnchoredAt(wantFpp / tv->FramesPerPixel(), cx);
        tv->ScrollToFrame(ac.startFrame);
        tv->ScrollToY((float)laneIdx * (TrackHeight() + TrackGap()));
        win->Unlock();
    }
    snooze(120000);

    auto fieldRect = [&] {
        BRect r;
        if (win->LockWithTimeout(1000000) == B_OK) {
            r = tv->ClipPitchFieldRect(ta.id, ac.id);
            win->Unlock();
        }
        return r;
    };
    auto pitchNow = [&] {
        int v = -999;
        if (win->LockWithTimeout(1000000) == B_OK) {
            if (const Track* t = project.FindTrack(ta.id))
                if (const Clip* c = t->FindClip(ac.id)) v = c->pitchSemis;
            win->Unlock();
        }
        return v;
    };
    auto geo = [&](Frame* len, double* ratio, Frame* off, Frame* start) {
        *len = -1; *ratio = -1.0; *off = -1; *start = -1;
        if (win->LockWithTimeout(1000000) != B_OK) return;
        if (const Track* t = project.FindTrack(ta.id))
            if (const Clip* c = t->FindClip(ac.id)) {
                *len = c->lengthFrames; *ratio = c->stretchRatio;
                *off = c->sourceOffset; *start = c->startFrame;
            }
        win->Unlock();
    };
    auto undoName = [&] {
        std::string n;
        if (win->LockWithTimeout(1000000) == B_OK) {
            n = stack->UndoName();
            win->Unlock();
        }
        return n;
    };
    auto undo = [&] {
        if (win->LockWithTimeout(1000000) == B_OK) {
            stack->Undo(project);
            win->Unlock();
        }
        snooze(40000);
    };

    BRect field = fieldRect();
    CHECK(field.IsValid());
    if (!field.IsValid()) return;
    const BPoint center((field.left + field.right) * 0.5f,
                        (field.top + field.bottom) * 0.5f);

    auto postMouse = [&](uint32 what, BPoint at, uint32 mods) {
        BPoint screen = at;
        if (win->LockWithTimeout(1000000) == B_OK) {
            screen = tv->ConvertToScreen(at);
            win->Unlock();
        }
        BMessage m(what);
        m.AddInt32("buttons", what == B_MOUSE_UP ? 0 : 1);
        m.AddInt32("clicks", 1);
        m.AddInt32("modifiers", (int32)mods);
        m.AddPoint("where", at);
        m.AddPoint("screen_where", screen);
        BMessenger(tv).SendMessage(&m);
        snooze(30000);
    };
    auto postWheel = [&](float dy, uint32 mods) {
        BMessage m(B_MOUSE_WHEEL_CHANGED);
        m.AddFloat("be:wheel_delta_y", dy);
        m.AddInt32("modifiers", (int32)mods);
        BMessenger(tv).SendMessage(&m);
        snooze(40000);
    };
    auto zoneAt = [&](BPoint where) {
        TimelineView::Zone z = TimelineView::Zone::None;
        if (win->LockWithTimeout(1000000) == B_OK) {
            z = tv->HitTest(where).zone;
            win->Unlock();
        }
        return z;
    };

    // 1. The drawn field is a real hit target: hover it and the one hit-test
    //    the click path uses answers Zone::Pitch.
    postMouse(B_MOUSE_MOVED, center, 0);
    CHECK(zoneAt(center) == TimelineView::Zone::Pitch);

    // 2. The wheel: one notch = one semitone, executed as a Pitch Shift Clip
    //    command, and the badge's text comes from the formatter the drawing
    //    uses ("+1 st").
    postWheel(+1.0f, 0);
    CHECK(WaitFor([&] { return pitchNow() == 1; }));
    CHECK(undoName() == "Pitch Shift Clip");
    CHECK(ClipPitchLabel(pitchNow()) == "+1 st");

    // ...and it touched ONLY the pitch (the narrow-command contract).
    Frame len = 0, off = 0, start = 0; double ratio = 0.0;
    geo(&len, &ratio, &off, &start);
    CHECK(len == kLen);
    CHECK(ratio == 1.0);
    CHECK(off == 0);
    CHECK(start == 0);

    // One undo puts it back to 0.
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    // 3. Shift = fine on the wheel: a quarter semitone per notch, so three
    //    notches do nothing and the fourth lands on +1.
    postWheel(+1.0f, B_SHIFT_KEY);
    postWheel(+1.0f, B_SHIFT_KEY);
    postWheel(+1.0f, B_SHIFT_KEY);
    CHECK(pitchNow() == 0);
    postWheel(+1.0f, B_SHIFT_KEY);
    CHECK(WaitFor([&] { return pitchNow() == 1; }));
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    // 4. A drag up the field: 36 design px at 12 px per semitone = +3, committed
    //    as ONE undo step (the whole gesture, not one command per motion event).
    const float dragPx = Themed(36.0f);
    postMouse(B_MOUSE_DOWN, center, 0);
    postMouse(B_MOUSE_MOVED, BPoint(center.x, center.y - dragPx), 0);
    postMouse(B_MOUSE_UP, BPoint(center.x, center.y - dragPx), 0);
    CHECK(WaitFor([&] { return pitchNow() == 3; }));
    CHECK(undoName() == "Pitch Shift Clip");
    CHECK(ClipPitchLabel(pitchNow()) == "+3 st");
    win->PostMessage(kMsgUiRefresh);
    snooze(120000);
    Shot("clip-pitch");   // the strip's field shows +3 st
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    // 5. Shift-fine on the drag too: the same 36 design px at 48 px per
    //    semitone is one semitone, not three.
    postMouse(B_MOUSE_DOWN, center, 0);
    postMouse(B_MOUSE_MOVED, BPoint(center.x, center.y - dragPx), B_SHIFT_KEY);
    postMouse(B_MOUSE_UP, BPoint(center.x, center.y - dragPx), B_SHIFT_KEY);
    CHECK(WaitFor([&] { return pitchNow() == 1; }));
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    // 6. The clamp at the field: a huge upward drag lands on +12, never past.
    postMouse(B_MOUSE_DOWN, center, 0);
    postMouse(B_MOUSE_MOVED, BPoint(center.x, center.y - 5000.0f), 0);
    postMouse(B_MOUSE_UP, BPoint(center.x, center.y - 5000.0f), 0);
    CHECK(WaitFor([&] { return pitchNow() == kMaxPitchSemis; }));
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    // 7. The public action path (the clip menu's entries run it) clamps too,
    //    and a clip too narrow to hold the field still edits through it.
    if (win->LockWithTimeout(1000000) == B_OK) {
        tv->SetClipPitchAt(ta.id, ac.id, 99);
        win->Unlock();
    }
    CHECK(WaitFor([&] { return pitchNow() == kMaxPitchSemis; }));
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));

    if (win->LockWithTimeout(1000000) == B_OK) {
        stack->Execute(std::make_unique<ResizeClipCommand>(
                           ta.id, ac.id, 2500), project);   // ~8 px at 320 fpp
        win->Unlock();
    }
    snooze(60000);
    CHECK(!fieldRect().IsValid());
    if (win->LockWithTimeout(1000000) == B_OK) {
        tv->SetClipPitchAt(ta.id, ac.id, -2);
        win->Unlock();
    }
    CHECK(WaitFor([&] { return pitchNow() == -2; }));
    CHECK(ClipPitchLabel(pitchNow()) == "-2 st");
    // Put everything back: the pitch, then the trim.
    undo();
    undo();
    CHECK(WaitFor([&] { return pitchNow() == 0; }));
    geo(&len, &ratio, &off, &start);
    CHECK(len == kLen);
    CHECK(ratio == 1.0);
}
