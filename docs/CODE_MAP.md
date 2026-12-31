# WaveCue maintenance map

Baseline: experimental build 379, commit 3bcbe03bdd16c9743ae208504825167ed0f0eb27.
The Win32 plugin still builds as a single DLL. The .inc files share the
private namespace of gen_wavecue.cpp. Include each once, in dependency
order. Do not add them to CMake as separate translation units.

## Where to make a change

| Task | Entry points in src/ |
| --- | --- |
| Preferences | preference_pages.inc builds the eight pages. preference_commands.inc handles edits. preferences.inc owns the window, drawing and routing. |
| Toolbar, markers, SEEK and SWITCH | wave_commands.inc, which includes navigation.inc for jog and controller commands |
| Foreground input and keyboard scope | mouse_routing.inc |
| Wheel, headphone toggle, mouse drag, keys and timers | wave_events.inc, dispatched by WaveWndProc in gen_wavecue.cpp |
| Wave layout, meters, badges and painting | wave_render.inc |
| Track changes, playback clock and history | playback.inc |
| Start position, LINK, HOLD and automatic OUT | cue_engine.inc |
| Folder discovery, cancellation and scheduling | catalogue_index.inc, which includes turbo_index.inc |
| Catalogue and planner | wave_library.inc and set_planner.inc |
| Audio, preview and energy | audio_decode.inc, preview_engine.inc, energy_stream.hpp, energy_cache.inc |

## Order matters

PollWinamp reads the current transport and requests a Turbo stop on Play.
Track identity follows the file path through playlist reordering. A fresh
start can occur on the same path after Stop. ResolvePlaybackStart gives
a pending manual position priority over automatic IN. While the decoder
is seeking, return before updating history. Once positioned, update the
clock but skip link and OUT decisions on that tick. A successful link seek
also ends the tick before automatic OUT. Preserve these early returns.

Preference commands consume only handled notifications. Unknown messages
fall through to DefWindowProc. Keep the existing numeric page IDs, persisted
INI keys, control API and cache versions stable across structural changes.

## Regression checks

Run the Windows workflow and compare with build 379 on the same installation.
Check all eight pages, switching profiles with cached titles, opening and
closing the catalogue, and planner selection. Check middle-click audition
after a wheel seek, Esc, selecting another file, and editing a cue. Test
manual and automatic starts on the same and different files, native seeks,
LINK and OUT near each other, Turbo during playback, and Play during Turbo.
Track the intermittent loss of sound separately. This refactor does not
establish its cause or change the decoder.
