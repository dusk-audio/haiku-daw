cmake_minimum_required(VERSION 3.16)
project(haiku_daw VERSION 1.0.0 LANGUAGES CXX)

# The signature and the project-file type, for both the generated header and
# the resource the binary carries (they must be set before the configure_file
# calls below, which expand them).
set(DAW_APP_SIGNATURE "application/x-vnd.DuskAudio-HaikuDAW")
set(DAW_PROJECT_MIME "application/x-dawproj")

# The version lives in one place (here) and reaches the code through a
# generated header: the About box, --version and the packaging recipe all read
# the same numbers, so they cannot drift.
configure_file(cmake/Version.h.in ${CMAKE_BINARY_DIR}/generated/Version.h @ONLY)
configure_file(haiku-daw.rdef.in ${CMAKE_BINARY_DIR}/generated/haiku-daw.rdef @ONLY)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

# Optional AddressSanitizer/UBSan for the fuzz corpora (and everything else).
# Off by default so the normal ctest loop stays fast; the fuzz tests still catch
# hangs/aborts without it, but ASan is what catches silent OOB reads.
option(DAW_SANITIZE "Build with -fsanitize=address,undefined" OFF)
if(DAW_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

# The model layer is kit-free (STL only) so it builds on any host. Keep it
# in its own library target; engine/ui targets (which link Haiku kits) will
# depend on this but never the reverse.
add_library(daw_model
    src/model/Project.cpp
    src/model/Commands.cpp
    src/model/PeakCache.cpp     # kit-free min/max waveform envelope
    src/model/ProjectIO.cpp     # kit-free project save/load
    src/model/MediaCleanup.cpp  # kit-free unused-media + archive planning
    src/model/Automation.cpp    # kit-free breakpoint automation lanes
    src/model/RegionOps.cpp     # kit-free clip region DSP (peak/reverse/silence)
    src/model/RegionJobs.cpp    # the region ops + freeze as worker-thread jobs (M4.4)
    src/model/RangeEdit.cpp     # kit-free time-range slicing (M2.4)
    src/model/SmfIO.cpp         # kit-free Standard MIDI File reader/writer
    src/model/MidiOps.cpp       # kit-free MIDI note transforms (quantize/humanize/legato)
    src/model/MidiLearn.cpp     # kit-free MIDI learn target validation + pruning
    src/model/ProjectTimebase.cpp # kit-free frame rescale for a sample-rate change
    src/model/ProjectResample.cpp # kit-free media conversion at another rate
    src/app/AppSettings.cpp     # kit-free app settings text serializer
    src/app/ThemePalette.cpp    # kit-free theme palette derivation (T1)
    src/app/ProjectTemplates.cpp # kit-free template discovery (M3.7)
    src/engine/WavSource.cpp    # kit-free RIFF/WAVE reader, host-testable
    src/engine/WavWriter.cpp    # kit-free RIFF/WAVE writer, host-testable
    src/engine/Resampler.cpp    # kit-free linear SRC, host-testable
    src/engine/Exporter.cpp     # kit-free offline mix -> WAV, host-testable
    src/engine/Metronome.cpp    # kit-free click generator, host-testable
    src/dsp/Biquad.cpp          # kit-free biquad filter effect
    src/dsp/Delay.cpp           # kit-free feedback delay effect
    src/dsp/Reverb.cpp          # kit-free Schroeder reverb + DuskVerb engines
    src/dsp/duskverb/DattorroPlateVintage.cpp   # DuskVerb plate (verbatim port)
    src/dsp/duskverb/DattorroTank.cpp           # DuskVerb Dattorro tank (verbatim)
    src/dsp/duskverb/OctaveGEQDesign.cpp        # DuskVerb octave GEQ design (verbatim)
    src/dsp/duskverb/FDNReverb.cpp              # DuskVerb FDN / AccurateHall (verbatim)
    src/dsp/Compressor.cpp      # kit-free dynamics compressor
    src/dsp/Eq.cpp              # kit-free 5-band EQ (Multi-Q filter math)
    src/dsp/Loudness.cpp        # kit-free BS.1770 LUFS + true-peak meter
    src/dsp/Limiter.cpp         # kit-free offline look-ahead true-peak limiter
    src/dsp/LookaheadLimiter.cpp # kit-free live look-ahead limiter (reports PDC latency)
    src/dsp/Saturator.cpp       # kit-free tape saturation (tape-echo port)
    src/dsp/Gate.cpp            # kit-free noise gate / expander
    src/dsp/Widener.cpp         # kit-free M/S stereo widener
    src/dsp/Stretch.cpp         # kit-free WSOLA time-stretch (M7.2)
    src/dsp/EffectFactory.cpp   # EffectDesc -> IEffect
    src/dsp/SincResampler.cpp   # kit-free windowed-sinc SRC for the offline path
    src/synth/Synth.cpp         # kit-free polyphonic sine synth
    src/synth/SampleBank.cpp    # kit-free loaded-soundfont store + cache
    src/synth/SfzParser.cpp     # kit-free SFZ -> LoadedInstrument
    src/synth/Sampler.cpp       # kit-free stateless multisample player
    src/synth/Sf2Reader.cpp     # kit-free SF2 metadata reader (DuskStudio port)
    src/synth/Sf2ToRegions.cpp  # kit-free SF2 preset -> regions + PCM
    src/synth/InstrumentFactory.cpp # InstrumentDesc -> IInstrument
    src/midi/MidiRecorder.cpp   # kit-free live-MIDI -> MidiClip note pairing
    src/engine/AiffSource.cpp   # native AIFF/AIFF-C reader
    src/engine/AudioFormats.cpp # sniff + the reader/sink choice tables
    src/engine/AudioSinkFactory.cpp # MakeAudioSink (the WAV sink lives here)
)
target_include_directories(daw_model PUBLIC src)
target_include_directories(daw_model PUBLIC ${CMAKE_BINARY_DIR}/generated)

# --- compressed audio formats (libFLAC, libvorbis) ---------------------
# Both on by default and both DEGRADE rather than fail, like DAW_LV2 above: with
# the library missing (or the option forced OFF) that format's sources are not
# compiled at all, DAW_HAVE_<FMT> is not defined, the factories refuse the
# format with an explicit message ("this build has no FLAC support") and the
# export dialog does not offer it. Nothing half-works: a format is either there
# end to end or not there.
#
# Unlike LV2 these link INTO daw_model, because the Exporter -- which lives
# there and must stay host-testable -- is what needs the encoders; the codec
# cannot sit in a target the model layer never sees. The model layer stays
# kit-free either way (no Haiku library, no Media Kit); it just gains a codec
# dependency when one is found.
option(DAW_FLAC "Read and write FLAC via libFLAC (auto-disabled when the library is missing)" ON)
option(DAW_VORBIS "Read and write Ogg Vorbis via libvorbis (auto-disabled when the library is missing)" ON)

set(DAW_FLAC_ENABLED OFF)
if(DAW_FLAC)
    find_path(DAW_FLAC_INCLUDE_DIR FLAC/stream_decoder.h)
    find_library(DAW_FLAC_LIBRARY FLAC)
    if(DAW_FLAC_INCLUDE_DIR AND DAW_FLAC_LIBRARY)
        set(DAW_FLAC_ENABLED ON)
        message(STATUS "FLAC support enabled (${DAW_FLAC_LIBRARY})")
    else()
        message(STATUS "libFLAC not found - building without FLAC support")
    endif()
endif()

set(DAW_VORBIS_ENABLED OFF)
if(DAW_VORBIS)
    find_path(DAW_VORBIS_INCLUDE_DIR vorbis/vorbisfile.h)
    find_library(DAW_VORBISFILE_LIBRARY vorbisfile)
    find_library(DAW_VORBISENC_LIBRARY vorbisenc)
    find_library(DAW_VORBIS_LIBRARY vorbis)
    find_library(DAW_OGG_LIBRARY ogg)
    if(DAW_VORBIS_INCLUDE_DIR AND DAW_VORBISFILE_LIBRARY
       AND DAW_VORBISENC_LIBRARY AND DAW_VORBIS_LIBRARY AND DAW_OGG_LIBRARY)
        set(DAW_VORBIS_ENABLED ON)
        message(STATUS "Ogg Vorbis support enabled (${DAW_VORBISFILE_LIBRARY})")
    else()
        message(STATUS "libvorbis not found - building without Ogg Vorbis support")
    endif()
endif()

if(DAW_FLAC_ENABLED)
    target_sources(daw_model PRIVATE
        src/engine/FlacSource.cpp    # libFLAC stream decoder -> IAudioSource
        src/engine/FlacSink.cpp)     # libFLAC stream encoder -> IAudioSink
    target_include_directories(daw_model PRIVATE ${DAW_FLAC_INCLUDE_DIR})
    target_link_libraries(daw_model PUBLIC ${DAW_FLAC_LIBRARY})
    # PUBLIC: DAW_HAVE_FLAC is what gates the concrete sinks behind
    # MakeAudioSink and lets AudioFormats report the format as available, so
    # everything linking the model layer must see the same answer.
    target_compile_definitions(daw_model PUBLIC DAW_HAVE_FLAC=1)
endif()

if(DAW_VORBIS_ENABLED)
    target_sources(daw_model PRIVATE
        src/engine/VorbisSource.cpp  # libvorbisfile -> IAudioSource
        src/engine/VorbisSink.cpp)   # vorbisenc + libogg -> IAudioSink
    target_include_directories(daw_model PRIVATE ${DAW_VORBIS_INCLUDE_DIR})
    target_link_libraries(daw_model PUBLIC
        ${DAW_VORBISFILE_LIBRARY} ${DAW_VORBISENC_LIBRARY}
        ${DAW_VORBIS_LIBRARY} ${DAW_OGG_LIBRARY})
    target_compile_definitions(daw_model PUBLIC DAW_HAVE_VORBIS=1)
endif()

# --- LV2 plugin hosting (lilv) ----------------------------------------
# On by default, but it DEGRADES rather than fails: with lilv absent no LV2 code
# is compiled, the EffectFactory hook is never registered, and an
# EffectType::Lv2 insert loads as an index-aligned nullptr hole in the chain —
# the same graceful path an unavailable native add-on already takes. So a project
# saved on a machine with LV2 still opens everywhere else, minus the effect.
# -DDAW_LV2=OFF forces that stub path even where lilv IS installed, which is what
# the Haiku VM currently builds (HaikuPorts has lilv, it just isn't installed).
# daw_model itself never links lilv: the LV2 host is its own target so the
# kit-free model layer stays dependency-free.
option(DAW_LV2 "Host LV2 plugins via lilv (auto-disabled when lilv is missing)" ON)
set(DAW_LV2_ENABLED OFF)
if(DAW_LV2)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(LILV lilv-0)
    endif()
    if(LILV_FOUND)
        set(DAW_LV2_ENABLED ON)
        message(STATUS "LV2 hosting enabled (lilv ${LILV_VERSION})")
    else()
        message(STATUS "lilv not found - building without LV2 support")
    endif()
endif()

if(DAW_LV2_ENABLED)
    add_library(daw_lv2 src/plugin/Lv2Host.cpp)
    target_include_directories(daw_lv2 PUBLIC src ${LILV_INCLUDE_DIRS})
    target_link_directories(daw_lv2 PUBLIC ${LILV_LIBRARY_DIRS})
    target_link_libraries(daw_lv2 PUBLIC daw_model ${LILV_LIBRARIES})
    # PUBLIC so anything linking this target (the app's factory registration,
    # and the effects editor's param listing later) compiles its LV2 branch only
    # where the host actually exists.
    target_compile_definitions(daw_lv2 PUBLIC DAW_HAVE_LV2=1)
endif()

# Host-buildable tests. Run with: ctest  (or the binaries directly)
enable_testing()
add_executable(model_tests tests/model_tests.cpp)
target_link_libraries(model_tests PRIVATE daw_model)
add_test(NAME model_tests COMMAND model_tests)

# The palette derivation: the tokens of both modes, and the contrast the
# System-mode rules have to keep on a light and a dark system panel.
add_executable(theme_palette_tests tests/theme_palette_tests.cpp)
target_link_libraries(theme_palette_tests PRIVATE daw_model)
add_test(NAME theme_palette_tests COMMAND theme_palette_tests)

add_executable(commandstack_tests tests/commandstack_tests.cpp)
target_link_libraries(commandstack_tests PRIVATE daw_model)
add_test(NAME commandstack_tests COMMAND commandstack_tests)

add_executable(takenames_tests tests/takenames_tests.cpp)
target_link_libraries(takenames_tests PRIVATE daw_model)
add_test(NAME takenames_tests COMMAND takenames_tests)

# Multichannel capture addressing (M5): which device channel a take reads, the
# take sample format, and the de-interleave out of the shared capture block.
add_executable(channelsplit_tests tests/channelsplit_tests.cpp)
target_link_libraries(channelsplit_tests PRIVATE daw_model)
add_test(NAME channelsplit_tests COMMAND channelsplit_tests)

add_executable(wav_tests tests/wav_tests.cpp)
target_link_libraries(wav_tests PRIVATE daw_model)
add_test(NAME wav_tests COMMAND wav_tests)

# The other file formats: AIFF/AIFC parsing, the by-content sniff, and the
# FLAC / Ogg Vorbis round trips through the real sinks (each guarded by its own
# DAW_HAVE_* define, so the binary is honest about what the build can do).
add_executable(formats_tests tests/formats_tests.cpp)
target_link_libraries(formats_tests PRIVATE daw_model)
add_test(NAME formats_tests COMMAND formats_tests)

add_executable(peak_tests tests/peak_tests.cpp)
target_link_libraries(peak_tests PRIVATE daw_model)
add_test(NAME peak_tests COMMAND peak_tests)

add_executable(wavwriter_tests tests/wavwriter_tests.cpp)
target_link_libraries(wavwriter_tests PRIVATE daw_model)
add_test(NAME wavwriter_tests COMMAND wavwriter_tests)

add_executable(resampler_tests tests/resampler_tests.cpp)
target_link_libraries(resampler_tests PRIVATE daw_model)
add_test(NAME resampler_tests COMMAND resampler_tests)

# The offline resampler (M4.5): aliasing rejection and passband flatness
# measured against the linear one, plus the streaming/identity contract.
add_executable(sinc_resampler_tests tests/sinc_resampler_tests.cpp)
target_link_libraries(sinc_resampler_tests PRIVATE daw_model)
add_test(NAME sinc_resampler_tests COMMAND sinc_resampler_tests)

add_executable(effect_tests tests/effect_tests.cpp)
target_link_libraries(effect_tests PRIVATE daw_model)
add_test(NAME effect_tests COMMAND effect_tests)

add_executable(synth_tests tests/synth_tests.cpp)
target_link_libraries(synth_tests PRIVATE daw_model)
add_test(NAME synth_tests COMMAND synth_tests)

add_executable(sfz_parser_tests tests/sfz_parser_tests.cpp)
target_link_libraries(sfz_parser_tests PRIVATE daw_model)
add_test(NAME sfz_parser_tests COMMAND sfz_parser_tests)

add_executable(sampler_tests tests/sampler_tests.cpp)
target_link_libraries(sampler_tests PRIVATE daw_model)
add_test(NAME sampler_tests COMMAND sampler_tests)

add_executable(sf2_tests tests/sf2_tests.cpp)
target_link_libraries(sf2_tests PRIVATE daw_model)
add_test(NAME sf2_tests COMMAND sf2_tests)

add_executable(instrument_io_tests tests/instrument_io_tests.cpp)
target_link_libraries(instrument_io_tests PRIVATE daw_model)
add_test(NAME instrument_io_tests COMMAND instrument_io_tests)

# RunInsertSlot itself, block by block: delay-line state carried ACROSS blocks
# and a bypass toggle mid-stream — the live-only case no whole-render test can
# reach, testable here only because the engine and Exporter now share it.
add_executable(insertslot_tests tests/insertslot_tests.cpp)
target_link_libraries(insertslot_tests PRIVATE daw_model)
add_test(NAME insertslot_tests COMMAND insertslot_tests)

# FX insert slots: per-insert bypass / wet-dry mix, their optional `fxin` /
# `masterfxin` lines, and the EffectType::Lv2 factory hook.
add_executable(fx_insert_tests tests/fx_insert_tests.cpp)
target_link_libraries(fx_insert_tests PRIVATE daw_model)
add_test(NAME fx_insert_tests COMMAND fx_insert_tests)

# Insert bypass / wet-dry through the real render graph, asserted sample-exactly
# against dry and fully-wet reference bounces (32-bit float, so no dither).
add_executable(fx_insert_render_tests tests/fx_insert_render_tests.cpp)
target_link_libraries(fx_insert_render_tests PRIVATE daw_model)
add_test(NAME fx_insert_render_tests COMMAND fx_insert_render_tests)

# LV2 port mapping: topology classification, param slot ordering, latency-port
# precedence, block chunking. Pure data -> plan logic with no lilv in it, so it
# is built and run UNCONDITIONALLY — including on machines with no LV2 at all,
# which is exactly where a regression in it would otherwise go unnoticed.
add_executable(lv2_portmap_tests tests/lv2_portmap_tests.cpp)
target_link_libraries(lv2_portmap_tests PRIVATE daw_model)
add_test(NAME lv2_portmap_tests COMMAND lv2_portmap_tests)

# The native editor's port/slot numbering and its inbound-value policy. Both
# live in a kit-free header (src/plugin/Lv2UiMap.h) precisely so they can be
# tested here: the window that uses them is Haiku-only, and these are the rules
# that decide whether a knob moves the parameter it is labelled with.
add_executable(lv2_ui_map_tests tests/lv2_ui_map_tests.cpp)
target_link_libraries(lv2_ui_map_tests PRIVATE daw_model)
add_test(NAME lv2_ui_map_tests COMMAND lv2_ui_map_tests)

# Which native plugin editors are open, and what a chain edit means for each.
# Kit-free (src/plugin/FxWatchTable.h) because the MainWindow that owns one
# cannot be built here, and these are the rules that decide whether an editor
# keeps driving the insert it was opened on.
add_executable(fx_watch_tests tests/fx_watch_tests.cpp)
target_link_libraries(fx_watch_tests PRIVATE daw_model)
add_test(NAME fx_watch_tests COMMAND fx_watch_tests)

# Bounded real-time insert audio -> private plugin editor DSP queues.
add_executable(fx_audio_feed_tests tests/fx_audio_feed_tests.cpp)
target_link_libraries(fx_audio_feed_tests PRIVATE daw_model)
add_test(NAME fx_audio_feed_tests COMMAND fx_audio_feed_tests)

# The real thing against whatever LV2 plugins the machine has: scan, filter,
# instantiate, process. Skips (and passes) when no hostable plugin is installed.
if(DAW_LV2_ENABLED)
    add_executable(lv2_host_tests tests/lv2_host_tests.cpp)
    target_link_libraries(lv2_host_tests PRIVATE daw_lv2)
    add_test(NAME lv2_host_tests COMMAND lv2_host_tests)

    # --- A real LV2 bundle, built by us, purely as a test fixture ----------
    # lv2_host_tests can only assert INVARIANTS, because it runs against
    # whatever each machine happens to have installed — and the two dev machines
    # have entirely different sets while CI would have neither. That left the
    # MonoDual path, non-zero latency and the rejection paths all dependent on
    # luck. These five plugins have exactly-known behaviour, so lv2_fixture_tests
    # asserts on VALUES and gets the same answer everywhere.
    #
    # Never installed: LV2_PATH is pointed at the build tree for that one test.
    set(DAW_LV2_FIXTURE_ROOT "${CMAKE_BINARY_DIR}/lv2fixture")
    add_library(daw_test_plugins MODULE tests/lv2fixture/daw_test_plugins.cpp)
    set_target_properties(daw_test_plugins PROPERTIES
        PREFIX "" OUTPUT_NAME "daw_test_plugins" SUFFIX ".so"
        LIBRARY_OUTPUT_DIRECTORY "${DAW_LV2_FIXTURE_ROOT}/daw_test.lv2")
    target_include_directories(daw_test_plugins PRIVATE ${LILV_INCLUDE_DIRS})

    # The .ttl files ARE the plugin as far as lilv is concerned: the port
    # descriptions, ranges and properties all live there, not in the binary. So
    # they are build OUTPUTS with a declared dependency on their sources, not a
    # POST_BUILD copy hung off the library.
    #
    # POST_BUILD was the obvious thing and was wrong: it only runs when the .so
    # itself relinks, so editing a .ttl left the built bundle stale and the tests
    # silently kept asserting against the OLD metadata. That cost a confusing
    # round of "the test says this port isn't toggled, but the TTL says it is".
    set(DAW_LV2_FIXTURE_BUNDLE "${DAW_LV2_FIXTURE_ROOT}/daw_test.lv2")
    set(_fixture_ttl_outputs "")
    foreach(_ttl manifest.ttl plugins.ttl)
        add_custom_command(
            OUTPUT  "${DAW_LV2_FIXTURE_BUNDLE}/${_ttl}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${DAW_LV2_FIXTURE_BUNDLE}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/lv2fixture/${_ttl}"
                    "${DAW_LV2_FIXTURE_BUNDLE}/${_ttl}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/lv2fixture/${_ttl}"
            COMMENT "Updating LV2 fixture ${_ttl}")
        list(APPEND _fixture_ttl_outputs "${DAW_LV2_FIXTURE_BUNDLE}/${_ttl}")
    endforeach()
    add_custom_target(daw_test_plugins_ttl DEPENDS ${_fixture_ttl_outputs})
    add_dependencies(daw_test_plugins daw_test_plugins_ttl)

    add_executable(lv2_fixture_tests tests/lv2_fixture_tests.cpp)
    target_link_libraries(lv2_fixture_tests PRIVATE daw_lv2)
    add_dependencies(lv2_fixture_tests daw_test_plugins)
    add_test(NAME lv2_fixture_tests COMMAND lv2_fixture_tests)

    # LV2 inserts through the real render graph, bounced to WAV and compared
    # sample-exactly. The only test covering MakeEffect -> chain -> RunInsertSlot
    # -> Exporter with a real plugin, and the only one covering PDC across the
    # LV2 boundary. Shares the fixture and its LV2_PATH.
    add_executable(lv2_render_tests tests/lv2_render_tests.cpp)
    target_link_libraries(lv2_render_tests PRIVATE daw_lv2)
    add_dependencies(lv2_render_tests daw_test_plugins)
    add_test(NAME lv2_render_tests COMMAND lv2_render_tests)

    # Plugin state and presets against the fixture's stateful plugin: save and
    # restore asserted on the AUDIO it produces, the factory's load path, the
    # bundled preset's discovery, and the user preset store. Shares the fixture
    # and its LV2_PATH.
    add_executable(lv2_state_tests tests/lv2_state_tests.cpp)
    target_link_libraries(lv2_state_tests PRIVATE daw_lv2)
    add_dependencies(lv2_state_tests daw_test_plugins)
    add_test(NAME lv2_state_tests COMMAND lv2_state_tests)

    # LV2_PATH = our fixture + the system SPEC bundles.
    #
    # The spec bundles are not optional decoration. With the fixture dir alone,
    # lilv has no lv2core to resolve the plugin-class hierarchy against and takes
    # a path that leaks a node inside lilv_world_load_plugin_classes (caught by
    # ASan, reproducible, and absent as soon as the spec dir is on the path). It
    # is also simply not a world any real host ever sees. pkg-config knows where
    # the bundles live, which keeps this working across distros and on Haiku.
    #
    # The system dir also contains whatever plugins the machine has, so the test
    # scopes every count to its OWN four URIs rather than to the world total —
    # that keeps the assertions deterministic without faking the environment.
    pkg_get_variable(DAW_LV2_BUNDLE_DIR lv2 lv2dir)
    if(DAW_LV2_BUNDLE_DIR)
        set(DAW_LV2_TEST_PATH "${DAW_LV2_FIXTURE_ROOT}:${DAW_LV2_BUNDLE_DIR}")
    else()
        message(STATUS "lv2 bundle dir not found via pkg-config - "
                       "lv2_fixture_tests will run against the fixture alone")
        set(DAW_LV2_TEST_PATH "${DAW_LV2_FIXTURE_ROOT}")
    endif()
    # The host's Haiku default path uses setenv(overwrite=0), so this wins there
    # too and the test sees the same world on both platforms.
    set_tests_properties(lv2_fixture_tests lv2_render_tests lv2_state_tests
        PROPERTIES ENVIRONMENT "LV2_PATH=${DAW_LV2_TEST_PATH}")
endif()

add_executable(projectio_tests tests/projectio_tests.cpp)
target_link_libraries(projectio_tests PRIVATE daw_model)
add_test(NAME projectio_tests COMMAND projectio_tests)

# Plugin state in the project: the base64 codec and the append-only `fxstate` /
# `masterfxstate` lines, including the patched-file compat both directions. No
# lilv here on purpose — the format is the model layer's, and this is where a
# byte lost in it would show up.
add_executable(fx_state_io_tests tests/fx_state_io_tests.cpp)
target_link_libraries(fx_state_io_tests PRIVATE daw_model)
add_test(NAME fx_state_io_tests COMMAND fx_state_io_tests)

# The DAW's own preset files (kit-free header): format, directory-per-plugin
# isolation, path-hostile names, and the torn/foreign-file policy.
add_executable(preset_store_tests tests/preset_store_tests.cpp)
target_link_libraries(preset_store_tests PRIVATE daw_model)
add_test(NAME preset_store_tests COMMAND preset_store_tests)

add_executable(grid_tests tests/grid_tests.cpp)
target_link_libraries(grid_tests PRIVATE daw_model)
add_test(NAME grid_tests COMMAND grid_tests)

# The arrange window's snap values (M2.3): the grid the menu offers, its labels
# and the beat-space snap through the tempo map.
add_executable(snapgrid_tests tests/snapgrid_tests.cpp)
target_link_libraries(snapgrid_tests PRIVATE daw_model)
add_test(NAME snapgrid_tests COMMAND snapgrid_tests)

# Package 51: the piano roll's kit-free rules — the model-⇄-roll sync decision
# (the stale-list bug), the commit gate, the region window, snapping in the
# region's own space, the lane addressing (bend included), the CC lane's point
# editing and the toolbar's layout.
add_executable(rolledit_tests tests/rolledit_tests.cpp)
target_link_libraries(rolledit_tests PRIVATE daw_model)
add_test(NAME rolledit_tests COMMAND rolledit_tests)

# The arrange editing commands M2.1-2.3 add: Glue's two joins, the slip edit.
add_executable(arrange_cmd_tests tests/arrange_cmd_tests.cpp)
target_link_libraries(arrange_cmd_tests PRIVATE daw_model)
add_test(NAME arrange_cmd_tests COMMAND arrange_cmd_tests)

# The M2.4/M2.5 model work: fade shapes, the time-range slice/delete/insert
# arithmetic and the clip-depth commands.
add_executable(range_edit_tests tests/range_edit_tests.cpp)
target_link_libraries(range_edit_tests PRIVATE daw_model)
add_test(NAME range_edit_tests COMMAND range_edit_tests)

# The arrangement view's kit-free rules (package 50-ux-timeline,
# src/model/ArrangeLogic.h): the draw-order hit rule, the loop range the L key
# adopts, the scrollbar step maths, which selection Delete acts on — plus the
# marker move command the marker lane's drag runs.
add_executable(arrange_logic_tests tests/arrange_logic_tests.cpp)
target_link_libraries(arrange_logic_tests PRIVATE daw_model)
add_test(NAME arrange_logic_tests COMMAND arrange_logic_tests)

# The M2.6 model work: duplicating a whole track (fresh clip ids) and folding
# a lane.
add_executable(track_depth_tests tests/track_depth_tests.cpp)
target_link_libraries(track_depth_tests PRIVATE daw_model)
add_test(NAME track_depth_tests COMMAND track_depth_tests)

# The kit-free rules the UI's refresh and identity bookkeeping rests on
# (package 52): which open windows belong to the project on screen, whether a
# console is showing the model's track layout, and how a parameter's value
# becomes text.
add_executable(ui_rules_tests tests/ui_rules_tests.cpp)
target_link_libraries(ui_rules_tests PRIVATE daw_model)
add_test(NAME ui_rules_tests COMMAND ui_rules_tests)

add_executable(dsp_extra_tests tests/dsp_extra_tests.cpp)
target_link_libraries(dsp_extra_tests PRIVATE daw_model)
add_test(NAME dsp_extra_tests COMMAND dsp_extra_tests)

# The WSOLA time-stretcher (M7.2) itself, plus the model-side stretch policy
# (the ratio a stretch-to-fit drag derives from a trimmed clip's own span).
add_executable(stretch_tests tests/stretch_tests.cpp)
target_link_libraries(stretch_tests PRIVATE daw_model)
add_test(NAME stretch_tests COMMAND stretch_tests)

add_executable(exporter_tests tests/exporter_tests.cpp)
target_link_libraries(exporter_tests PRIVATE daw_model)
add_test(NAME exporter_tests COMMAND exporter_tests)

# The stretch stage on the exporter's clip path: a stretched clip bounces to
# the expected timeline length and content, and a trimmed clip consumes exactly
# its referenced span of source — checked against a source whose later material
# is a marker that must never sound.
add_executable(exporter_stretch_tests tests/exporter_stretch_tests.cpp)
target_link_libraries(exporter_stretch_tests PRIVATE daw_model)
add_test(NAME exporter_stretch_tests COMMAND exporter_stretch_tests)

# The export job surface: format (bit depth + dither), the timeline range,
# progress, cancellation, and the temp+rename write.
add_executable(exporter_job_tests tests/exporter_job_tests.cpp)
target_link_libraries(exporter_job_tests PRIVATE daw_model)
add_test(NAME exporter_job_tests COMMAND exporter_job_tests)

add_executable(exporter_pdc_tests tests/exporter_pdc_tests.cpp)
target_link_libraries(exporter_pdc_tests PRIVATE daw_model)
add_test(NAME exporter_pdc_tests COMMAND exporter_pdc_tests)

# External sidechain keys (package 05): a track's post-fader output keying
# another track's compressor/gate insert — the routing, the PDC alignment, the
# post-fader mute/fader semantics, and the fxsc serialization.
add_executable(sidechain_tests tests/sidechain_tests.cpp)
target_link_libraries(sidechain_tests PRIVATE daw_model)
add_test(NAME sidechain_tests COMMAND sidechain_tests)

add_executable(metronome_tests tests/metronome_tests.cpp)
target_link_libraries(metronome_tests PRIVATE daw_model)
add_test(NAME metronome_tests COMMAND metronome_tests)

add_executable(automation_tests tests/automation_tests.cpp)
target_link_libraries(automation_tests PRIVATE daw_model)
add_test(NAME automation_tests COMMAND automation_tests)

# Automation write / touch / latch (62): the kit-free WriteSession rules, the
# mode clamp, the undoable mode command and the exporter's agreement with the
# committed lane.
add_executable(autowrite_tests tests/autowrite_tests.cpp)
target_link_libraries(autowrite_tests PRIVATE daw_model)
add_test(NAME autowrite_tests COMMAND autowrite_tests)

add_executable(routing_tests tests/routing_tests.cpp)
target_link_libraries(routing_tests PRIVATE daw_model)
add_test(NAME routing_tests COMMAND routing_tests)

add_executable(pdc_tests tests/pdc_tests.cpp)
target_link_libraries(pdc_tests PRIVATE daw_model)
add_test(NAME pdc_tests COMMAND pdc_tests)

add_executable(framedelay_tests tests/framedelay_tests.cpp)
target_link_libraries(framedelay_tests PRIVATE daw_model)
add_test(NAME framedelay_tests COMMAND framedelay_tests)

# The engine-graph swap's kit-free half (M4.1): the atomic graph slot + its
# reclaim thread (where a bug is a use-after-free or a leaked graph, so the
# stress loop is meant to run under ASan), the stream-rebase arithmetic, and
# RingBuffer::Skip. Header-only, no library needed — but the reclaim thread
# needs a threading library, which daw_model's link already carries.
add_executable(engine_graph_tests tests/engine_graph_tests.cpp)
target_link_libraries(engine_graph_tests PRIVATE daw_model)
add_test(NAME engine_graph_tests COMMAND engine_graph_tests)

# The seamless loop's kit-free half (M4.2): the callback's block splitter, the
# disk thread's pass walker, the loop-aware in-place join — and the property
# that ties them together (what the walker produces is what the transport
# visits), which is what makes a stream's ring hand the callback the right
# audio after a seam.
add_executable(stream_loop_tests tests/stream_loop_tests.cpp)
target_link_libraries(stream_loop_tests PRIVATE daw_model)
add_test(NAME stream_loop_tests COMMAND stream_loop_tests)

# The stream pool's kit-free half (M4.3): the fixed set of fill threads (one
# worker per stream, always; Stop joins; no work is lost) and the order a build
# starts them in (which clip the transport needs next, loop included).
add_executable(stream_pool_tests tests/stream_pool_tests.cpp)
target_link_libraries(stream_pool_tests PRIVATE daw_model)
add_test(NAME stream_pool_tests COMMAND stream_pool_tests)

add_executable(midicontrol_tests tests/midicontrol_tests.cpp)
target_link_libraries(midicontrol_tests PRIVATE daw_model)
add_test(NAME midicontrol_tests COMMAND midicontrol_tests)

# MIDI learn (spec 63): the kit-free binding list, the 0..127 mapping, the
# learn session, the snapshot counter gate and the command's undo exactness.
add_executable(midilearn_tests tests/midilearn_tests.cpp)
target_link_libraries(midilearn_tests PRIVATE daw_model)
add_test(NAME midilearn_tests COMMAND midilearn_tests)

# MIDI expression (package 32): bend as an integrated ratio (verified against a
# sample-by-sample reference, so a phase jump cannot pass), the mod wheel's
# vibrato depth, and the CC64 sustain policy in both its live and offline forms.
add_executable(midi_expression_tests tests/midi_expression_tests.cpp)
target_link_libraries(midi_expression_tests PRIVATE daw_model)
add_test(NAME midi_expression_tests COMMAND midi_expression_tests)

# The MIDI transform math (package 04): quantize strength/swing/triplets and
# tempo changes, humanize determinism, legato, and the region-window rules.
add_executable(midiops_tests tests/midiops_tests.cpp)
target_link_libraries(midiops_tests PRIVATE daw_model)
add_test(NAME midiops_tests COMMAND midiops_tests)

add_executable(crossfade_tests tests/crossfade_tests.cpp)
target_link_libraries(crossfade_tests PRIVATE daw_model)
add_test(NAME crossfade_tests COMMAND crossfade_tests)

add_executable(tempomap_tests tests/tempomap_tests.cpp)
target_link_libraries(tempomap_tests PRIVATE daw_model)
add_test(NAME tempomap_tests COMMAND tempomap_tests)

add_executable(recordplan_tests tests/recordplan_tests.cpp)
target_link_libraries(recordplan_tests PRIVATE daw_model)
add_test(NAME recordplan_tests COMMAND recordplan_tests)

add_executable(appsettings_tests tests/appsettings_tests.cpp)
target_link_libraries(appsettings_tests PRIVATE daw_model)
add_test(NAME appsettings_tests COMMAND appsettings_tests)

# Cleanup Unused Media / Archive Project: the two kit-free rules behind the File
# menu commands (which files in the project's folder no clip uses; what an
# archive copies where), exercised against a real fixture folder.
add_executable(media_cleanup_tests tests/media_cleanup_tests.cpp)
target_link_libraries(media_cleanup_tests PRIVATE daw_model)
add_test(NAME media_cleanup_tests COMMAND media_cleanup_tests)

# Project Settings (M3.6): the meter/notes commands and their round trip, the
# timeline rescale a sample-rate change performs (against every frame-bearing
# field), the undo's exactness, and the media conversion's own output.
add_executable(project_settings_tests tests/project_settings_tests.cpp)
target_link_libraries(project_settings_tests PRIVATE daw_model)
add_test(NAME project_settings_tests COMMAND project_settings_tests)

# The New Project templates (M3.7): the discovery rules, and -- the one that
# matters -- that the .dawproj files this repository ships parse and build the
# shape they promise. It reads data/templates from the SOURCE tree, so a broken
# template fails here rather than in a user's File > New.
add_executable(project_templates_tests tests/project_templates_tests.cpp)
target_link_libraries(project_templates_tests PRIVATE daw_model)
target_compile_definitions(project_templates_tests PRIVATE
    DAW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME project_templates_tests COMMAND project_templates_tests)

add_executable(loudness_tests tests/loudness_tests.cpp)
target_link_libraries(loudness_tests PRIVATE daw_model)
add_test(NAME loudness_tests COMMAND loudness_tests)

# The meter maths (M3.3): the dB scale, peak hold, the RMS/correlation window
# and the clip latch — header-only and kit-free, so the UI and these tests read
# the same code. And the one keyboard map (M3.2): its own consistency (nothing
# bound twice, every row named) plus the text the help window shows.
add_executable(meter_tests tests/meter_tests.cpp)
target_link_libraries(meter_tests PRIVATE daw_model)
add_test(NAME meter_tests COMMAND meter_tests)

add_executable(keymap_tests tests/keymap_tests.cpp)
target_link_libraries(keymap_tests PRIVATE daw_model)
add_test(NAME keymap_tests COMMAND keymap_tests)

add_executable(limiter_tests tests/limiter_tests.cpp)
target_link_libraries(limiter_tests PRIVATE daw_model)
add_test(NAME limiter_tests COMMAND limiter_tests)

add_executable(lookahead_limiter_tests tests/lookahead_limiter_tests.cpp)
target_link_libraries(lookahead_limiter_tests PRIVATE daw_model)
add_test(NAME lookahead_limiter_tests COMMAND lookahead_limiter_tests)

add_executable(smoothing_tests tests/smoothing_tests.cpp)
target_link_libraries(smoothing_tests PRIVATE daw_model)
add_test(NAME smoothing_tests COMMAND smoothing_tests)

add_executable(saturator_tests tests/saturator_tests.cpp)
target_link_libraries(saturator_tests PRIVATE daw_model)
add_test(NAME saturator_tests COMMAND saturator_tests)

add_executable(gate_tests tests/gate_tests.cpp)
target_link_libraries(gate_tests PRIVATE daw_model)
add_test(NAME gate_tests COMMAND gate_tests)

add_executable(widener_tests tests/widener_tests.cpp)
target_link_libraries(widener_tests PRIVATE daw_model)
add_test(NAME widener_tests COMMAND widener_tests)

add_executable(regionops_tests tests/regionops_tests.cpp)
target_link_libraries(regionops_tests PRIVATE daw_model)
add_test(NAME regionops_tests COMMAND regionops_tests)

add_executable(smfio_tests tests/smfio_tests.cpp)
target_link_libraries(smfio_tests PRIVATE daw_model)
add_test(NAME smfio_tests COMMAND smfio_tests)

# The transport's time formats and their inverse (M3.1): header-only, kit-free.
add_executable(time_display_tests tests/time_display_tests.cpp)
target_link_libraries(time_display_tests PRIVATE daw_model)
add_test(NAME time_display_tests COMMAND time_display_tests)

add_executable(midi_tests tests/midi_tests.cpp)
target_link_libraries(midi_tests PRIVATE daw_model)
add_test(NAME midi_tests COMMAND midi_tests)

# Live-input routing (which keyboard/channel reaches which track). Header-only
# and kit-free, so it needs no library at all.
add_executable(midirouting_tests tests/midirouting_tests.cpp)
target_link_libraries(midirouting_tests PRIVATE daw_model)
add_test(NAME midirouting_tests COMMAND midirouting_tests)

# Adversarial fuzz corpora: malformed WAV / project input must fail cleanly,
# never crash / hang / OOM. Run under ASan for teeth: cmake -DDAW_SANITIZE=ON.
add_executable(wavsource_fuzz_tests tests/wavsource_fuzz_tests.cpp)
target_link_libraries(wavsource_fuzz_tests PRIVATE daw_model)
add_test(NAME wavsource_fuzz_tests COMMAND wavsource_fuzz_tests)

add_executable(projectio_fuzz_tests tests/projectio_fuzz_tests.cpp)
target_link_libraries(projectio_fuzz_tests PRIVATE daw_model)
add_test(NAME projectio_fuzz_tests COMMAND projectio_fuzz_tests)

# Fuzz corpora must terminate quickly; a short CTest timeout turns any accidental
# non-terminating loop (a regression in the parsers' bounds) into a test failure
# instead of a hung CI. Generous vs the ~1 s they actually take.
set_tests_properties(wavsource_fuzz_tests projectio_fuzz_tests
                     PROPERTIES TIMEOUT 60)

# --- the project templates (M3.7) -------------------------------------
# File > New's templates are ordinary .dawproj files in data/templates. The app
# finds them BESIDE ITS BINARY in a build tree and in the installation's data
# directory when packaged, so the build has to put them in the first of those:
# this is the project's first copy/install rule. A declared OUTPUT per file
# (not a POST_BUILD copy) so editing a template re-copies it -- the lesson the
# LV2 fixture's .ttl files taught.
set(DAW_TEMPLATE_FILES
    data/templates/empty.dawproj
    data/templates/band.dawproj
    data/templates/producer.dawproj)
set(_daw_template_outputs "")
foreach(_tpl IN LISTS DAW_TEMPLATE_FILES)
    get_filename_component(_tpl_name "${_tpl}" NAME)
    set(_tpl_out "${CMAKE_BINARY_DIR}/data/templates/${_tpl_name}")
    add_custom_command(
        OUTPUT "${_tpl_out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "${CMAKE_BINARY_DIR}/data/templates"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${_tpl}" "${_tpl_out}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_tpl}"
        COMMENT "Copying template ${_tpl_name}")
    list(APPEND _daw_template_outputs "${_tpl_out}")
endforeach()
add_custom_target(daw_templates DEPENDS ${_daw_template_outputs})

# --- Haiku-only targets: the Media Kit engine and its driver ----------
# CMake sets HAIKU=TRUE when building on Haiku. On other hosts these are
# skipped so the model layer + tests still build for fast iteration.
if(HAIKU)
    add_library(daw_engine
        src/engine/Engine.cpp
        src/engine/DeviceLatency.cpp  # what the device costs, in frames
        src/engine/Recorder.cpp
        src/midi/MidiPort.cpp       # Midi Kit 2 adapter (external MIDI I/O)
    )
    target_include_directories(daw_engine PUBLIC src)
    # -lbe (app/interface), -lmedia (BSoundPlayer/BMediaRecorder),
    # -lmidi2 (Midi Kit 2: BMidiRoster/BMidiLocalProducer/Consumer), -lroot.
    # WavSource + WavWriter are kit-free and live in daw_model.
    target_link_libraries(daw_engine PUBLIC daw_model be media midi2 root)

    # Opens an LV2 plugin's OWN GUI in a Haiku window. A prototype, not part of
    # the app: it is how the native-UI path gets developed and watched without
    # the engine, model and undo stack attached. Needs lilv, so it is skipped
    # when LV2 support is off.
    if(DAW_LV2_ENABLED)
        add_executable(lv2_ui_host prototypes/lv2_ui_host/main.cpp)
        target_include_directories(lv2_ui_host PRIVATE ${LILV_INCLUDE_DIRS})
        target_link_directories(lv2_ui_host PRIVATE ${LILV_LIBRARY_DIRS})
        target_link_libraries(lv2_ui_host PRIVATE ${LILV_LIBRARIES} be root)
    endif()

    # --- The live LV2 editor, engine side ---------------------------------
    # Engine.cpp links the Media Kit, so the publishing half of the
    # engine -> editor path can only be built and run here. Needs lilv (the
    # insert under test is a real plugin) and an audio output device; it says
    # so and passes where there is none, like the other target-dependent tests.
    if(DAW_LV2_ENABLED)
        add_executable(lv2_live_editor_tests tests/lv2_live_editor_tests.cpp)
        target_link_libraries(lv2_live_editor_tests PRIVATE daw_engine daw_lv2)
        add_test(NAME lv2_live_editor_tests COMMAND lv2_live_editor_tests)
        # It skips (exit 77) without a plugin to host or an audio device to open;
        # without this, "the engine could not open an output" would be reported
        # as a pass.
        set_tests_properties(lv2_live_editor_tests PROPERTIES SKIP_RETURN_CODE 77)

        add_executable(lv2_audio_feed_tests tests/lv2_audio_feed_tests.cpp)
        target_link_libraries(lv2_audio_feed_tests PRIVATE daw_engine daw_lv2)
        add_dependencies(lv2_audio_feed_tests daw_test_plugins)
        add_test(NAME lv2_audio_feed_tests COMMAND lv2_audio_feed_tests)
        set_tests_properties(lv2_audio_feed_tests PROPERTIES
            SKIP_RETURN_CODE 77 ENVIRONMENT "LV2_PATH=${DAW_LV2_TEST_PATH}")
    endif()

    add_executable(play_clip prototypes/play_clip/main.cpp)
    target_link_libraries(play_clip PRIVATE daw_engine)

    add_executable(mix_project prototypes/mix_project/main.cpp)
    target_link_libraries(mix_project PRIVATE daw_engine)

    add_executable(record_clip prototypes/record_clip/main.cpp)
    target_link_libraries(record_clip PRIVATE daw_engine)

    # MIDI loopback: producer -> our consumer -> MidiRecorder. Proves the Midi
    # Kit 2 adapter end-to-end with no hardware (a keyboard stand-in).
    add_executable(midi_loop prototypes/midi_loop/main.cpp)
    target_link_libraries(midi_loop PRIVATE daw_engine)

    # --- The app: timeline UI (milestone 4) ---------------------------
    # The UI as a library, so `daw` is a main() around it and the functional
    # tests can build the REAL windows: they construct MainWindow and post the
    # same messages the widgets post, instead of a person clicking. (A GUI
    # process launched over SSH does reach app_server on this VM -- that is
    # what made this possible; see docs/agent-prompts/09-ui-functional-tests.md.)
    add_library(daw_ui STATIC
        src/ui/TimelineView.cpp
        src/ui/InspectorView.cpp
        src/ui/MainWindow.cpp
        src/ui/ProjectDocument.cpp
        src/ui/TransportController.cpp
        src/ui/RecordController.cpp
        src/ui/RenderJobs.cpp
        src/ui/PeakLoader.cpp        # waveform envelopes off the window thread (M4.4)
        src/ui/TransportBar.cpp
        src/ui/MeterView.cpp
        src/ui/ShortcutsWindow.cpp   # the keyboard map, on screen (M3.2)
        src/ui/EffectsWindow.cpp
        src/ui/PluginBrowser.cpp
        src/ui/SendsWindow.cpp
        src/ui/InstrumentWindow.cpp
        src/ui/PianoRoll.cpp
        src/ui/ExportWindow.cpp
        src/ui/ExportProgressWindow.cpp
        src/ui/QuantizeWindow.cpp
        src/ui/MixerWindow.cpp
        src/ui/HistoryWindow.cpp
        src/ui/MarkersWindow.cpp
        src/ui/PreferencesWindow.cpp   # the Preferences window (M3.5)
        src/ui/ProjectSettingsWindow.cpp # the Project Settings window (M3.6)
        src/ui/NewProjectWindow.cpp    # File > New with templates (M3.7)
        src/ui/RenameWindow.cpp
        src/ui/SampleBrowser.cpp
        src/ui/widgets/DawControlLook.cpp
        src/ui/widgets/DawSegments.cpp
        src/storage/BfsAttr.cpp
        src/plugin/PluginHost.cpp
    )
    target_include_directories(daw_ui PUBLIC src)
    # -lbe (Application/Interface Kit), -ltracker (BFilePanel). daw_engine
    # pulls in daw_model + media.
    target_link_libraries(daw_ui PUBLIC daw_engine be tracker)

    # Brings in DAW_HAVE_LV2, which is what gates the registration in main.cpp.
    # Lv2UiWindow hosts a plugin's own GUI, so it needs lilv AND the Interface
    # Kit; it only exists in an LV2-enabled build.
    if(DAW_LV2_ENABLED)
        target_sources(daw_ui PRIVATE src/ui/Lv2UiWindow.cpp)
        target_link_libraries(daw_ui PUBLIC daw_lv2)
    endif()

    add_executable(daw src/main.cpp)
    target_link_libraries(daw PRIVATE daw_ui)
    # The New Project templates sit beside the binary (data/templates), which
    # is how a build-tree run finds them (M3.7).
    add_dependencies(daw daw_templates)

    # An installed app: the package's data directory. The recipe's INSTALL()
    # carries the same copy, because it copies the binary by hand instead of
    # running `make install`.
    install(DIRECTORY data/templates DESTINATION data/haiku-daw)

    # Attach the app's resource (signature, version, file types, app flags) to
    # the binary: Deskbar and the package manager read the version off the
    # executable, and Tracker uses the signature to know it is an application.
    # mimeset then copies those resources into the file's ATTRIBUTES and enters
    # the app in the MIME database -- the roster reads the attributes, not the
    # resources, so without it a build-tree `daw` is a launch-flagless stranger:
    # `open project.dawproj` would not find it (or would start a second one).
    # All three ship with Haiku, so a build that cannot find one of them would
    # produce a silently un-signed, un-versioned, un-typed binary -- a packaging
    # bug, not a configuration choice. Fail the configure and name what is
    # missing. (This whole block is inside if(HAIKU): a kit-free host build
    # never builds the app target and is unaffected.)
    find_program(DAW_RC rc)
    find_program(DAW_XRES xres)
    find_program(DAW_MIMESET mimeset)
    set(_daw_missing_tools "")
    if(NOT DAW_RC)
        list(APPEND _daw_missing_tools rc)
    endif()
    if(NOT DAW_XRES)
        list(APPEND _daw_missing_tools xres)
    endif()
    if(NOT DAW_MIMESET)
        list(APPEND _daw_missing_tools mimeset)
    endif()
    if(_daw_missing_tools)
        message(FATAL_ERROR
            "Cannot attach the app resource: ${_daw_missing_tools} not found. "
            "rc, xres and mimeset are part of Haiku (/boot/system/bin) and the "
            "build needs all three -- without them the binary has no signature, "
            "no version and no file types, and Tracker cannot hand it a "
            ".dawproj. Install them, or fix PATH, and configure again.")
    endif()
    add_custom_command(TARGET daw POST_BUILD
        COMMAND ${DAW_RC} -o ${CMAKE_BINARY_DIR}/generated/daw.rsrc
                ${CMAKE_BINARY_DIR}/generated/haiku-daw.rdef
        COMMAND ${DAW_XRES} -o $<TARGET_FILE:daw>
                ${CMAKE_BINARY_DIR}/generated/daw.rsrc
        COMMAND ${DAW_MIMESET} -A $<TARGET_FILE:daw>
        COMMENT "Attaching the app resource (signature, version, types)")

    # Functional tests for the UI: a BApplication, the real windows, and
    # messages posted the way the widgets post them. Needs a reachable
    # app_server, so it SKIPS (exit 77) where there is none rather than
    # reporting a pass for a window that never opened.
    add_executable(ui_functional_tests tests/ui_functional_tests.cpp)
    target_link_libraries(ui_functional_tests PRIVATE daw_ui)
    # The New Project flow's templates (M3.7): the suite runs from the build
    # tree and opens the dialog for real.
    add_dependencies(ui_functional_tests daw_templates)
    add_test(NAME ui_functional_tests COMMAND ui_functional_tests)
    # TIMEOUT: a window test that wedges (a prompt nobody answers, a lock held)
    # must fail the suite rather than block ctest forever. The suite grew a lot
    # with the UX packages (four packages' worth of dialog-driving checks and
    # ~20 screenshots): MEASURED at 6 min 15 s on the VM, so the cap is 15 min.
    # A run that wedges still fails rather than hanging ctest.
    set_tests_properties(ui_functional_tests PROPERTIES SKIP_RETURN_CODE 77
                         TIMEOUT 900)

    # --- Sample effect add-on (plugin ABI demo) -----------------------
    # A Haiku shared add-on (.so) the host loads at runtime. Only needs the
    # kit-free IEffect/PluginApi headers, so it links nothing from the app.
    add_library(tremolo_plugin MODULE src/plugin/sample/TremoloPlugin.cpp)
    set_target_properties(tremolo_plugin PROPERTIES
        PREFIX "" OUTPUT_NAME "tremolo" SUFFIX ".so")
endif()
