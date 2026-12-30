// Native integration proof for the independent browser, editor and console.
static void TestCommercialWorkspace(MainWindow* win, Project& project,
                                     CommandStack& stack, MainWindow::PeakMap& peaks) {
    std::printf("commercial workspace ...\n");
    HideOtherWindows(win);
    const float oldScale = ThemeScaleOverride();
    SetThemeScaleOverride(1.0f);
    ApplyThemeToAllWindows();
    BScreen screen;
    const BRect display = screen.Frame();
    if (win->Lock()) {
        win->MoveTo(20, 35);
        win->ResizeTo(std::min(1200.0f, display.Width() - 40),
                      std::min(760.0f, display.Height() - 90));
        win->Unlock();
    }
    Track midi = MakeMidiTrack(project,
        {{60, 95, 0, 12000}, {64, 90, 24000, 12000},
         {67, 100, 48000, 18000}, {72, 92, 72000, 18000}}, "Keys");
    midi.colorIndex = 2;
    CHECK(LockedAddTrack(win, project, midi));
    Track bus;
    bus.id = project.NextTrackId(); bus.type = TrackType::Bus;
    bus.name = "Music bus"; bus.colorIndex = 3;
    CHECK(LockedAddTrack(win, project, bus));
    const char* path = "/tmp/haiku_daw_commercial_ui.wav";
    WavWriter writer;
    CHECK(writer.Open(path, 48000, 2));
    std::vector<int16_t> signal(48000 * 8);
    for (size_t i = 0; i < signal.size() / 2; i++) {
        const int16_t value = (int16_t)(std::sin(i * 0.0288) * 8500);
        signal[i * 2] = value; signal[i * 2 + 1] = value;
    }
    CHECK(writer.WriteInt16(signal.data(), signal.size()));
    CHECK(writer.Close());
    Track audio;
    audio.id = project.NextTrackId(); audio.type = TrackType::Audio;
    audio.name = "Rhythm"; audio.colorIndex = 0; audio.output = bus.id;
    Clip clip; clip.id = project.NextClipId(); clip.startFrame = 0;
    clip.lengthFrames = 48000 * 4; clip.sourcePath = path;
    audio.clips.push_back(clip);
    CHECK(LockedAddTrack(win, project, audio));
    WavSource source;
    CHECK(source.Open(path));
    if (win->Lock()) { peaks[path].Build(source); win->Unlock(); }
    BMessage choose(kMsgTrackSelected); choose.AddInt64("track", midi.id);
    win->PostMessage(&choose);
    BMessage open(kMsgOpenEditor); open.AddInt64("track", midi.id);
    open.AddInt64("clip", midi.midiClips.front().id);
    win->PostMessage(&open);
    BMessage samples(MSG_BROWSER_PAGE); samples.AddInt32("index", 0);
    win->PostMessage(&samples);
    if (!win->BrowserShown()) win->PostMessage(MSG_TOGGLE_BROWSER);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool ready = win->FindView("roll") && win->FindView("samplebrowserview");
        win->Unlock(); return ready;
    }));
    snooze(200000);
    auto geometry = [&] {
        if (!win->Lock()) return false;
        BView* browser = win->FindView("browser");
        BView* dock = win->FindView("dock");
        auto* bar = dynamic_cast<TransportBar*>(win->TransportBarView());
        bool okay = browser && dock && bar;
        auto* sampleView = win->FindView("samplebrowserview");
        auto* list = sampleView ? dynamic_cast<BListView*>(sampleView->FindView("list")) : nullptr;
        if (list) {
            BFont font; list->GetFont(&font);
            okay = okay && std::fabs(font.Size() - Themed(kDesignFontSize)) < .01f;
        } else okay = false;
        if (okay) {
            const BRect b = browser->ConvertToScreen(browser->Bounds());
            const BRect d = dock->ConvertToScreen(dock->Bounds());
            const BRect client = win->ConvertToScreen(win->Bounds());
            okay = d.right < b.left && b.right <= display.right
                   && d.bottom < display.bottom
                   && d.bottom <= client.bottom && b.bottom <= client.bottom
                   && bar->TimeWellRect().IsValid()
                   && bar->TimeWellRect().right < bar->Bounds().right;
        }
        win->Unlock(); return okay;
    };
    CHECK(WaitFor(geometry));
    PianoRollView* roll = nullptr;
    if (win->Lock()) {
        roll = dynamic_cast<PianoRollView*>(win->FindView("roll"));
        CHECK(roll && roll->NoteAreaForTest().Contains(
            BPoint(Themed(80), roll->PitchCenterYForTest(60))));
        if (roll) for (const MidiNote& note : midi.midiClips.front().notes) {
            const BPoint point(roll->XForFrameForTest(note.startFrame + note.lengthFrames / 2),
                               roll->PitchCenterYForTest(note.pitch));
            const BRect area = roll->NoteAreaForTest();
            if (!area.Contains(point))
                std::printf("  note %d at %.1f,%.1f outside %.1f,%.1f,%.1f,%.1f\n",
                            note.pitch, point.x, point.y, area.left, area.top, area.right, area.bottom);
            CHECK(area.Contains(point));
        }
        // The ruler is a separate inert band; clicking it cannot add a note.
        if (roll) {
            const int count = roll->NoteCount();
            roll->MouseDown(BPoint(Themed(90), roll->GridTopForTest() - Themed(6)));
            roll->MouseUp(BPoint(Themed(90), roll->GridTopForTest() - Themed(6)));
            CHECK(roll->NoteCount() == count);
        }
        win->Unlock();
    }
    Shot("commercial-workspace-editor");
    win->PostMessage(MSG_DOCK_MIXER);
    MixerStripsView* console = nullptr;
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        console = dynamic_cast<MixerStripsView*>(win->FindView("dockedmixer"));
        const bool ready = console && console->Strips().size() == project.Tracks().size()
                           && win->FindView("samplebrowserview") && !win->FindView("roll");
        win->Unlock(); return ready;
    }));
    CHECK(WaitFor(geometry));
    if (console && win->Lock()) {
        int index = -1;
        for (size_t i = 0; i < console->Strips().size(); i++)
            if (console->Strips()[i].trackId == audio.id) index = (int)i;
        CHECK(index >= 0);
        if (index >= 0) CHECK(console->Strips()[(size_t)index].outLabel == bus.name);
        stack.Execute(std::make_unique<SetMasterGainCommand>(0.75f), project);
        project.transport.playhead = 0;
        win->Unlock();
    }
    win->PostMessage(kMsgUiRefresh);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool okay = console && std::fabs(console->MasterGain() - .75f) < .001f;
        win->Unlock(); return okay;
    }));
    win->PostMessage(MSG_PLAY);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool metered = console && console->PeakFor(audio.id).first > .01f;
        win->Unlock(); return metered;
    }));
    Shot("commercial-workspace-console");
    win->PostMessage(MSG_STOP);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool silent = console && console->PeakFor(audio.id).first == 0;
        win->Unlock(); return silent;
    }));
    // A short window hides the requested inspector, then restores it when
    // sufficient room returns without needing another menu toggle.
    if (win->Lock()) { win->ResizeTo(900, 420); win->Unlock(); }
    snooze(200000);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool compact = !win->FindView("inspector") && win->BrowserShown();
        win->Unlock(); return compact;
    }));
    CHECK(WaitFor(geometry));
    if (console && win->Lock()) {
        CHECK(console->Bounds().Height() >= console->MinSize().Height());
        const BRect client = win->ConvertToScreen(win->Bounds());
        CHECK(client.Contains(console->ConvertToScreen(console->ControlRect(
            0, MixerStripsView::Control::Mute))));
        BView* scroll = console->FindView("mixerh");
        if (scroll && !client.Contains(scroll->ConvertToScreen(scroll->Bounds()))) {
            const BRect bounds = scroll->ConvertToScreen(scroll->Bounds());
            std::printf("  console scrollbar %.1f,%.1f..%.1f,%.1f; client %.1f,%.1f..%.1f,%.1f\n",
                bounds.left, bounds.top, bounds.right, bounds.bottom,
                client.left, client.top, client.right, client.bottom);
        }
        CHECK(scroll && client.Contains(scroll->ConvertToScreen(scroll->Bounds())));
        win->Unlock();
    }
    Shot("commercial-workspace-compact");
    if (win->Lock()) { win->ResizeTo(1200, 760); win->Unlock(); }
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool expanded = win->FindView("inspector") != nullptr;
        win->Unlock(); return expanded;
    }));
    // Reflow the actual parent layout, not just the theme's numerical metrics.
    SetThemeScaleOverride(1.5f);
    ApplyThemeToAllWindows();
    snooze(250000);
    CHECK(WaitFor(geometry));
    Shot("commercial-workspace-150");
    SetThemeScaleOverride(oldScale);
    ApplyThemeToAllWindows();
    BMessage editor(MSG_DOCK_PAGE); editor.AddInt32("index", 0);
    win->PostMessage(&editor);
    snooze(200000);
    CHECK(WaitFor([&] {
        if (!win->Lock()) return false;
        const bool ready = win->FindView("roll") && win->FindView("samplebrowserview");
        win->Unlock(); return ready;
    }));
    // The temporary showcase is not user work; leave shutdown free of a
    // Save/Discard prompt and the next theme test independent of dirty state.
    if (win->Lock()) { stack.MarkSaved(); win->Unlock(); }
}
