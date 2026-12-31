// Ripple delete (Edit > Ripple Delete). Included by ui_functional_tests.cpp
// after the common helpers. The edit is posted exactly as the menu posts it
// and the model is read back: what the range covered is gone, everything after
// it has moved left by the range's length, the Edit menu's two range entries
// live and die together, and Undo puts the arrangement back.
#pragma once

static void TestRippleDelete(MainWindow* win, Project& project,
                             CommandStack* stack) {
    HideOtherWindows(win);
    CHECK(WaitQuiet());
    std::printf("ripple delete ...\n");

    // A fixture of its own, in raw frames -- the arithmetic under test is in
    // frames. Range [48000, 60000), length 12000:
    //   audio 1 [10000,48000)  ends AT the range start   -> stays
    //   audio 2 [50000,55000)  wholly inside             -> gone
    //   audio 3 [44000,52000)  straddles the start       -> [44000,48000)
    //   audio 4 [56000,70000)  straddles the end         -> [48000,58000)
    //   audio 5 [80000,90000)  after it                  -> [68000,78000)
    //   midi  1 [40000,80000)  covers the range          -> [40000,48000)
    //                                                       + [48000,68000)
    //   midi  2 [100000,120000) after it                 -> [88000,108000)
    const Frame kA = 48000, kB = 60000, kLen = kB - kA;
    const char* kWav = "/tmp/haiku_daw_ui_ripple.wav";
    CHECK(WriteSilentWav(kWav));

    Track ta;
    ta.id = project.NextTrackId();
    ta.type = TrackType::Audio;
    ta.name = "ripple";
    ClipId a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0;
    {
        const Frame starts[5] = { 10000, 50000, 44000, 56000, 80000 };
        const Frame lens[5]   = { 38000,  5000,  8000, 14000, 10000 };
        ClipId* ids[5] = { &a1, &a2, &a3, &a4, &a5 };
        for (int i = 0; i < 5; i++) {
            Clip c;
            c.id = *ids[i] = project.NextClipId();
            c.startFrame = starts[i];
            c.lengthFrames = lens[i];
            c.sourcePath = kWav;
            ta.clips.push_back(c);
        }
    }
    CHECK(LockedAddTrack(win, project, ta));

    Track tm;
    tm.id = project.NextTrackId();
    tm.type = TrackType::Midi;
    tm.name = "ripple-midi";
    ClipId m1 = 0, m2 = 0;
    {
        MidiClip c;
        c.id = m1 = project.NextClipId();
        c.startFrame = 40000;
        c.lengthFrames = 40000;
        c.notes.push_back({ 60, 100, 9000, 1000 });   // absolute 49000: covered
        tm.midiClips.push_back(c);

        MidiClip d;
        d.id = m2 = project.NextClipId();
        d.startFrame = 100000;
        d.lengthFrames = 20000;
        d.notes.push_back({ 62, 100, 500, 1000 });
        tm.midiClips.push_back(d);
    }
    CHECK(LockedAddTrack(win, project, tm));

    TimelineView* tv = nullptr;
    if (win->LockWithTimeout(1000000) == B_OK) {
        tv = dynamic_cast<TimelineView*>(win->FindView("timeline"));
        win->Unlock();
    }
    CHECK(tv != nullptr);
    if (tv == nullptr) return;

    // Every model read runs under the window lock, the way the window does.
    auto lock = [&](const std::function<void()>& fn) {
        if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
        fn();
        win->Unlock();
    };

    // --- the Edit menu's two range entries live and die together ------------
    // Ripple Delete has no clip-selection form (there is no gap to close
    // without a range), so its enable rule is Insert Silence's exactly.
    struct RangeEntries { bool silence = false; bool ripple = false; };
    auto entries = [&] {
        RangeEntries e;
        lock([&] {
            BMenuBar* mb = win->KeyMenuBar();
            if (mb == nullptr) return;
            for (int32 i = 0; i < mb->CountItems(); i++) {
                BMenuItem* top = mb->ItemAt(i);
                const char* l = top ? top->Label() : nullptr;
                if (l == nullptr || std::strcmp(l, "Edit") != 0) continue;
                BMenu* m = top->Submenu();
                for (int32 j = 0; m != nullptr && j < m->CountItems(); j++) {
                    BMenuItem* it = m->ItemAt(j);
                    const char* il = it ? it->Label() : nullptr;
                    if (il == nullptr) continue;
                    if (std::strcmp(il, "Insert Silence") == 0)
                        e.silence = it->IsEnabled();
                    if (std::strcmp(il, "Ripple Delete") == 0)
                        e.ripple = it->IsEnabled();
                }
            }
        });
        return e;
    };
    lock([&] { tv->ClearTimeRange(); });
    CHECK(WaitFor([&] {
        const RangeEntries e = entries();
        return !e.silence && !e.ripple;
    }, 5000000));
    lock([&] { tv->SetTimeRange(kA, kB); });
    CHECK(WaitFor([&] {
        const RangeEntries e = entries();
        return e.silence && e.ripple;
    }, 5000000));

    // --- Edit > Ripple Delete -------------------------------------------------
    win->PostMessage(MSG_EDIT_RIPPLE);
    CHECK(WaitFor([&] {
        bool gone = false;
        lock([&] {
            const Track* t = project.FindTrack(ta.id);
            gone = t != nullptr && t->FindClip(a2) == nullptr;
        });
        return gone;
    }));

    // One undo step, under the name the Edit menu shows.
    std::string undoName;
    lock([&] { undoName = stack->UndoName(); });
    CHECK(undoName == "Ripple Delete");

    // What the model holds now: the clip before the range untouched, the one
    // inside it gone, both straddling halves pulled onto the range's edges and
    // the clip after it exactly kLen further left.
    Clip c1, c3, c4, c5;
    bool haveAll = false, insideGone = false, countOk = false;
    std::vector<MidiClip> regions;
    lock([&] {
        const Track* t = project.FindTrack(ta.id);
        if (t != nullptr) {
            countOk = t->clips.size() == 4;      // five, one wholly inside gone
            insideGone = t->FindClip(a2) == nullptr;
            const Clip* p = t->FindClip(a1); if (p) c1 = *p;
            p = t->FindClip(a3); if (p) c3 = *p;
            p = t->FindClip(a4); if (p) c4 = *p;
            p = t->FindClip(a5); if (p) c5 = *p;
            haveAll = t->FindClip(a1) && t->FindClip(a3) && t->FindClip(a4)
                   && t->FindClip(a5);
        }
        if (const Track* mt = project.FindTrack(tm.id)) regions = mt->midiClips;
    });
    CHECK(countOk);
    CHECK(insideGone);
    CHECK(haveAll);
    // Nothing before the range moved: this clip ends exactly on `a`.
    CHECK(c1.startFrame == 10000 && c1.lengthFrames == 38000);
    // Straddled the start: trimmed at `a`, the rest of it untouched.
    CHECK(c3.startFrame == 44000 && c3.lengthFrames == kA - 44000);
    // Straddled the end: its part after `b` closed the gap and landed on `a`
    // (source offset advanced past the 4000 frames the trim removed).
    CHECK(c4.startFrame == kA && c4.lengthFrames == 10000);
    CHECK(c4.sourceOffset == 4000);
    // After the range: left by exactly the range's length.
    CHECK(c5.startFrame == 80000 - kLen && c5.lengthFrames == 10000);
    // The MIDI track ripples the same way: the region that covered the range
    // split (left keeps its id, the right half is a fresh region that landed
    // on `a`), and the region after it moved left with everything else.
    CHECK(regions.size() == 3);
    if (regions.size() == 3) {
        CHECK(regions[0].id == m1);
        CHECK(regions[0].startFrame == 40000 && regions[0].lengthFrames == 8000);
        CHECK(regions[1].id != m1 && regions[1].id != m2);
        CHECK(regions[1].startFrame == kA && regions[1].lengthFrames == 20000);
        CHECK(regions[2].id == m2);
        CHECK(regions[2].startFrame == 100000 - kLen
              && regions[2].lengthFrames == 20000);
        CHECK(regions[2].notes.size() == 1
              && regions[2].notes[0].startFrame == 500);   // clip-relative
    }
    Shot("ripple-delete");

    // --- Undo puts every clip and region back exactly ------------------------
    win->PostMessage(MSG_EDIT_UNDO);
    CHECK(WaitFor([&] {
        bool back = false;
        lock([&] {
            const Track* t = project.FindTrack(ta.id);
            back = t != nullptr && t->clips.size() == 5
                && t->FindClip(a2) != nullptr;
        });
        return back;
    }));
    Clip u1, u2, u3, u4, u5;
    bool restored = false;
    std::vector<MidiClip> regionsU;
    lock([&] {
        const Track* t = project.FindTrack(ta.id);
        if (t != nullptr && t->clips.size() == 5) {
            const Clip* p = t->FindClip(a1); if (p) u1 = *p;
            p = t->FindClip(a2); if (p) u2 = *p;
            p = t->FindClip(a3); if (p) u3 = *p;
            p = t->FindClip(a4); if (p) u4 = *p;
            p = t->FindClip(a5); if (p) u5 = *p;
            restored = true;
        }
        if (const Track* mt = project.FindTrack(tm.id)) regionsU = mt->midiClips;
    });
    CHECK(restored);
    CHECK(u1.startFrame == 10000 && u1.lengthFrames == 38000);
    // The deleted clip is back where it was, not merely back in the list.
    CHECK(u2.startFrame == 50000 && u2.lengthFrames == 5000);
    CHECK(u3.startFrame == 44000 && u3.lengthFrames == 8000);
    CHECK(u4.startFrame == 56000 && u4.lengthFrames == 14000
          && u4.sourceOffset == 0);
    CHECK(u5.startFrame == 80000 && u5.lengthFrames == 10000);
    CHECK(regionsU.size() == 2);
    if (regionsU.size() == 2) {
        CHECK(regionsU[0].id == m1 && regionsU[0].startFrame == 40000
              && regionsU[0].lengthFrames == 40000);
        CHECK(regionsU[0].notes.size() == 1
              && regionsU[0].notes[0].startFrame == 9000);
        CHECK(regionsU[1].id == m2 && regionsU[1].startFrame == 100000
              && regionsU[1].lengthFrames == 20000);
    }

    // --- leave the project as it was found -----------------------------------
    lock([&] {
        stack->Execute(std::make_unique<RemoveTrackCommand>(ta.id), project);
        stack->Execute(std::make_unique<RemoveTrackCommand>(tm.id), project);
        tv->ClearTimeRange();
    });
    win->PostMessage(kMsgUiRefresh);
    CHECK(WaitQuiet());
}
