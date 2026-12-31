// The real plugin's own meters and spectrum must see the MIDI instrument's
// audio. Engine/tap diagnostics alone cannot prove a direct-access editor is
// reading the instance that the host actually feeds.
#pragma once

#ifdef DAW_HAVE_LV2
#include <MessageQueue.h>

namespace lv2_audio_feed_test {

struct Pixels {
    bool valid = false;
    int input = 0;
    int output = 0;
    int spectrum = 0;
    double peakHz = 0.0;
};

inline bool MeterInk(rgb_color c) {
    const int r = c.red, g = c.green, b = c.blue;
    return (g > r + 35 && g > b + 35)
        || (r > b + 70 && g > b + 60 && std::abs(r - g) < 65)
        || (r > g + 70 && r > b + 70);
}

inline Pixels ReadPixels(BWindow* editor, BView* container) {
    using namespace commercial_native_test;
    const auto bitmap = Capture(editor, container);
    Pixels result;
    if (!bitmap) return result;
    result.valid = true;
    const int width = (int)bitmap->Bounds().Width() + 1;
    const int height = (int)bitmap->Bounds().Height() + 1;
    int peakX = -1, peakY = height;
    // These published 4K EQ 2 design regions exclude the gray meter frames,
    // labels and white EQ response. The broad lower meter area also works
    // with its newer 640-high design, which compacts the control band.
    auto count = [&](float x0, float y0, float x1, float y1, bool spectrum) {
        int matching = 0;
        const int left = std::max(0, (int)std::ceil(x0 * width / 960.0f));
        const int right = std::min(width - 1, (int)std::floor(x1 * width / 960.0f));
        const int top = std::max(0, (int)std::ceil(y0 * height / 670.0f));
        const int bottom = std::min(height - 1, (int)std::floor(y1 * height / 670.0f));
        for (int y = top; y <= bottom; y++) {
            for (int x = left; x <= right; x++) {
                const rgb_color c = Pixel(*bitmap, x, y);
                const bool ink = spectrum ? ((int)c.blue > (int)c.red + 12
                                              && (int)c.green > (int)c.red + 5)
                                          : MeterInk(c);
                if (ink) {
                    matching++;
                    if (spectrum && y < peakY) { peakX = x; peakY = y; }
                }
            }
        }
        return matching;
    };
    result.input = count(11, 249, 31, 653, false);
    result.output = count(929, 249, 949, 653, false);
    result.spectrum = count(13, 62, 947, 169, true);
    if (peakX >= 0)
        result.peakHz = 20.0 * std::pow(1000.0,
            (peakX * 960.0 / width - 9.0) / (951.0 - 9.0));
    return result;
}

inline BView* DeepestView(BView* view, BPoint screenPoint) {
    for (int32 i = view->CountChildren() - 1; i >= 0; i--) {
        BView* child = view->ChildAt(i);
        if (!child->IsHidden()
            && child->Bounds().Contains(child->ConvertFromScreen(screenPoint)))
            return DeepestView(child, screenPoint);
    }
    return view;
}

inline bool ClickFft(BWindow* editor, BView* container) {
    if (editor->LockWithTimeout(1000000) != B_OK) return false;
    const BRect bounds = container->Bounds();
    const BPoint screenPoint = container->ConvertToScreen(BPoint(
        bounds.left + (bounds.Width() + 1) * 735.0f / 960.0f,
        bounds.top + (bounds.Height() + 1) * 27.0f / 670.0f));
    BView* target = DeepestView(container, screenPoint);
    const BPoint where = target->ConvertFromScreen(screenPoint);
    BMessenger messenger(target);
    editor->Unlock();
    BMessage move(B_MOUSE_MOVED);
    move.AddPoint("where", where);
    move.AddInt32("transit", B_INSIDE_VIEW);
    move.AddInt32("buttons", 0);
    const bool moved = messenger.SendMessage(&move) == B_OK;
    BMessage down(B_MOUSE_DOWN);
    down.AddPoint("where", where);
    down.AddInt32("buttons", B_PRIMARY_MOUSE_BUTTON);
    down.AddInt32("modifiers", 0);
    down.AddInt32("clicks", 1);
    down.AddInt64("when", system_time());
    const bool pressed = messenger.SendMessage(&down) == B_OK;
    // Give the native GL view a frame with the button pressed; two events in
    // one looper batch could otherwise never reach ImGui's rendered frame.
    snooze(100000);
    BMessage up(B_MOUSE_UP);
    up.AddPoint("where", where);
    up.AddInt32("buttons", 0);
    up.AddInt32("modifiers", 0);
    up.AddInt64("when", system_time());
    const bool released = messenger.SendMessage(&up) == B_OK;
    return moved && pressed && released;
}

} // namespace lv2_audio_feed_test

static void TestLv2AudioAnalysis(MainWindow* win, Project& project,
                                 CommandStack& stack) {
    using namespace lv2_audio_feed_test;
    std::printf("real LV2 editor MIDI audio analysis ...\n");
    const std::string uri = "https://dusk-audio.github.io/plugins/4k-eq-2";
    Lv2Host::Instance().ScanAll();
    bool installed = false;
    for (const Lv2PluginInfo& plugin : Lv2Host::Instance().Plugins())
        if (plugin.uri == uri) installed = true;
    if (!installed || !Lv2UiWindow::HasNativeUi(uri)) {
        std::printf("  SKIP: 4K EQ 2 native editor is not installed; "
                    "engine audio-feed regression remains independent of this fixture\n");
        return;
    }

    win->PostMessage(MSG_STOP);
    auto playbackState = [&](bool expected) {
        if (win->LockWithTimeout(200000) != B_OK) return false;
        const bool playing = win->IsPlaying();
        win->Unlock();
        return playing == expected;
    };
    auto isPlaying = [&] { return playbackState(true); };
    CHECK(WaitFor([&] { return playbackState(false); }));
    const char* const trackName = "lv2-analysis-A4";
    Track fixture;
    std::vector<std::tuple<TrackId, bool, bool>> savedTracks;
    Transport savedTransport;
    bool savedState = false;
    bool added = false;
    if (win->LockWithTimeout(1000000) == B_OK) {
        savedTransport = project.transport;
        savedState = true;
        fixture = MakeMidiTrack(project,
            {{69, 100, 0, (Frame)(project.sampleRate * 30)}}, trackName);
        fixture.instrument.synth.sustain = 1.0f;
        fixture.fx.push_back(MakeInsertDesc(EffectType::Lv2, uri));
        fixture.soloed = true;
        for (Track& track : project.Tracks()) {
            savedTracks.emplace_back(track.id, track.muted, track.soloed);
            track.muted = true;
            track.soloed = false;
        }
        project.transport.loopEnabled = false;
        project.transport.playhead = 0;
        added = project.AddTrack(fixture);
        win->Unlock();
    }
    CHECK(added);
    win->PostMessage(kMsgUiRefresh);

    auto restore = [&] {
        if (!savedState) return;
        if (win->LockWithTimeout(1000000) != B_OK) {
            CHECK(false);
            return;
        }
        for (const auto& saved : savedTracks) {
            if (Track* track = project.FindTrack(std::get<0>(saved))) {
                track->muted = std::get<1>(saved);
                track->soloed = std::get<2>(saved);
            }
        }
        if (added)
            stack.Execute(std::make_unique<RemoveTrackCommand>(fixture.id), project);
        project.transport = savedTransport;
        win->Unlock();
        win->PostMessage(kMsgUiRefresh);
    };
    if (!added) { restore(); return; }

    BMessage open(kMsgOpenFxEditor);
    open.AddInt64("track", (int64)fixture.id);
    open.AddInt32("fx", 0);
    win->PostMessage(&open);
    BWindow* editor = nullptr;
    CHECK(WaitFor([&] {
        for (int32 i = 0; i < be_app->CountWindows(); i++) {
            BWindow* candidate = be_app->WindowAt(i);
            if (candidate && !candidate->IsHidden()
                && std::strstr(WindowTitle(candidate), trackName)) {
                editor = candidate;
                return true;
            }
        }
        return false;
    }, 15000000));
    if (!editor) { restore(); return; }
    BView* container = nullptr;
    if (editor->LockWithTimeout(1000000) == B_OK) {
        container = editor->FindView("container");
        editor->Activate(true);
        editor->Unlock();
    }
    CHECK(container != nullptr);
    const BMessenger editorMessenger(editor);
    auto removeInsert = [&] {
        BMessage edit(kMsgApplyFx);
        edit.AddInt64("track", (int64)fixture.id);
        EncodeFxChain(edit, {});
        win->PostMessage(&edit);
        CHECK(WaitFor([&] { return !editorMessenger.IsValid(); }, 15000000));
    };
    if (!container) { removeInsert(); restore(); return; }

    snooze(500000);
    const Pixels baseline = ReadPixels(editor, container);
    CHECK(baseline.valid);
    Shot("lv2-analysis-stopped-before");
    win->PostMessage(MSG_PLAY);
    CHECK(WaitFor(isPlaying, 5000000));
    Pixels playing;
    CHECK(WaitFor([&] {
        playing = ReadPixels(editor, container);
        return playing.valid && playing.input > baseline.input + 20
            && playing.output > baseline.output + 20;
    }, 8000000));

    auto spectrumVisible = [&] {
        playing = ReadPixels(editor, container);
        return playing.valid && playing.spectrum > baseline.spectrum + 12;
    };
    bool spectrum = WaitFor(spectrumVisible, 4000000);
    // FFT visibility is editor-local and plugins may remember it. Drive its
    // real native child view; never fabricate a spectrum or inspect tap data.
    for (int attempt = 0; !spectrum && attempt < 2; attempt++) {
        CHECK(ClickFft(editor, container));
        spectrum = WaitFor(spectrumVisible, 2000000);
    }
    CHECK(spectrum);
    // The analyzer fills over the blocks that follow the first visible
    // spectrum frame: wait for the A4 (440 Hz) peak instead of reading
    // whichever frame the toggle happened to expose.
    CHECK(WaitFor([&] {
        playing = ReadPixels(editor, container);
        return playing.valid && playing.peakHz >= 350.0 && playing.peakHz <= 550.0;
    }, 3000000));
    CHECK(isPlaying());
    std::printf("  plugin pixels stopped/live: IN %d/%d OUT %d/%d FFT %d/%d peak %.1f Hz\n",
                baseline.input, playing.input, baseline.output, playing.output,
                baseline.spectrum, playing.spectrum, playing.peakHz);
    Shot("lv2-analysis-playing-A4");

    // A stalled editor must neither accumulate audio messages nor hold up
    // the window looper/audio callback. Read the real queue while the editor
    // cannot dispatch it, then prove the engine clock still advances.
    bool editorLocked = editor->LockWithTimeout(1000000) == B_OK;
    CHECK(editorLocked);
    if (editorLocked) {
        Frame before = 0, after = 0;
        bool responsiveBefore = win->LockWithTimeout(200000) == B_OK;
        CHECK(responsiveBefore);
        if (responsiveBefore) { before = win->EnginePlayhead(); win->Unlock(); }
        snooze(500000);
        BMessageQueue* queue = editor->MessageQueue();
        CHECK(queue != nullptr);
        if (queue && queue->Lock()) {
            int audioMessages = 0;
            while (queue->FindMessage(kMsgFxAudio, audioMessages)) audioMessages++;
            CHECK(audioMessages <= 1);
            std::printf("  stalled editor: %d queued audio messages\n", audioMessages);
            queue->Unlock();
        } else CHECK(false);
        const bool responsiveAfter = win->LockWithTimeout(200000) == B_OK;
        CHECK(responsiveAfter);
        if (responsiveAfter) { after = win->EnginePlayhead(); win->Unlock(); }
        CHECK(responsiveBefore && responsiveAfter && after > before);
        editor->Unlock();
    }
    CHECK(WaitFor([&] {
        const Pixels recovered = ReadPixels(editor, container);
        return recovered.valid && recovered.input > baseline.input + 20
            && recovered.output > baseline.output + 20
            && recovered.spectrum > baseline.spectrum + 12;
    }, 3000000));
    // Saving must still flush a direct-access editor while its worker is
    // processing audio; this reaches the actual mirror/state lock path.
    BMessage flush(kMsgLv2UiFlush), reply;
    CHECK(editorMessenger.SendMessage(&flush, &reply, 200000, 200000) == B_OK);

    win->PostMessage(MSG_STOP);
    CHECK(WaitFor([&] { return playbackState(false); }));
    Pixels stopped;
    CHECK(WaitFor([&] {
        stopped = ReadPixels(editor, container);
        return stopped.valid
            && stopped.input <= std::max(baseline.input + 8, playing.input / 4)
            && stopped.output <= std::max(baseline.output + 8, playing.output / 4)
            && stopped.spectrum <= std::max(baseline.spectrum + 8, playing.spectrum / 4);
    }, 8000000));
    std::printf("  plugin pixels after Stop: IN %d OUT %d FFT %d\n",
                stopped.input, stopped.output, stopped.spectrum);
    Shot("lv2-analysis-stopped-after");
    removeInsert();
    restore();
}
#endif
