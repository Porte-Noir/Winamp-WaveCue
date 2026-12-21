# Experimental WaveCue control v1

Based on experimental/preview-wheel. Native navigation works with the API off.
On a loaded Selected Track, roll the mouse wheel with the pointer over the selected waveform or Playlist Editor. The Winamp UI thread routes
wheel input even when its playlist has keyboard focus. The first silent step starts at zero. The green target turns blue in
Preview. Orange shows the headphone position. SET IN and SET OUT commit the
target while visible. Esc cancels navigation and preview. Otherwise the old
click-to-place workflow remains available after timeout. A selected track
change clears the target. Seeking the headphones waits for 300 ms of idle
time. The target remains stationary while the headphone position advances.
Editing cues updates normal Auto IN/OUT rules, including for the live file.

Selection alone is silent even if a previous version saved FollowPlaylist=1.
Choose a separate headphone output in Audio Preview. With the pointer over
Playlist Editor or Selected Track, Shift + wheel starts headphone preview at
the resulting cursor position. Release Shift to continue seeking with the wheel.
For an uncached track the first gesture starts at zero and requests the waveform.
Esc or a different selected track stops preview. Ctrl + wheel over the playlist or selected waveform sends native scroll
commands to the Playlist Editor (40256 up, 40257 down). Verify on a list
longer than the viewport, with the cursor away from the list boundaries.
Check that the track selection, preview position and player volume stay unchanged.

BlockPlaylistDoubleClick defaults to 1. The Audio Preview checkbox converts
standard left double-clicks inside Playlist Editor to ordinary clicks while
WaveCue is loaded. This also affects other double-click actions in that editor.
Keyboard playback and custom skin gestures are outside this guard.
Off air, play A, select B, double-click B and drag it. Check A keeps playing,
then audition B with Shift + wheel. Verify Esc, switching tracks, both guard
settings and persistence after restart with the actual Winamp skin.

Audio Preview preferences keep the original fixed step and inversion.
Acceleration is opt-in for the mouse and on for jog commands. With WaveCue
closed, optional preview.ini overrides under [Navigation] are TimeoutMs
(5000, range 1000-60000), MinStepMs (250), MaxStepMs (15000, ceiling 30000),
and RampMs (jog only, 400, range 100-1000). Accelerated mouse input uses
MouseRampMs (220, range 100-1000) and MouseFineTicks (3, range 1-12).
The first three notches stay at 250 ms by default. Speed is estimated
over up to three recent intervals. MouseFastMs (25) and MouseSlowMs (70)
set the fast and slow endpoints. The middle speed holds at 3 seconds
per notch after the fine steps, from 2/9 to 7/9 of the interval range
(35–60 ms by default), bounded by MinStepMs and MaxStepMs. Both sides
interpolate linearly to the adjacent speed. With default settings,
the fourth through eighth steps at full speed are 7.75, 9.75, 11.75,
13.75 and 15 seconds. A three-interval average of 70 ms or more, or one
interval of at least 95 ms, restores fine control.

| Constant interval | Five notches | Six notches |
| --- | --- | --- |
| 25 ms or less | 18.25 s | 30 s |
| 35–60 ms | 6.75 s | 9.75 s |
| 70–90 ms | 1.25 s | 1.5 s |

A pause of MouseRampMs or a reversal resets the gesture.

With acceleration enabled the NAV status shows the notch count and mean
interval across the whole gesture while the cursor is visible. This reading
is for calibration, not the rolling speed estimate. Windows may group input
events (marked ~). A first batch with no timing reference stays precise.
Compare several slow and fast strokes before changing the INI thresholds.
Fixed mode keeps the saved distance per notch.

ProtectWheelVolume defaults to 1. The Audio Preview checkbox blocks standard
mouse wheel messages to the main player while WaveCue is loaded. Other
applications, independent skin handlers and multimedia keys are outside
this protection. Test off air at low volume with the intended skin.
For jog commands only, faster events increase the step exponentially
up to the maximum at 40 ms intervals. First pulse, reversal, or source change
uses the minimum. Send one signed tick per detent after MIDI normalization.

## Local Win32 interface

Enable local control API under Audio Preview only on a trusted desktop.
Any local program able to message this window can edit cues and control
playback. Disabled by default. No network listener or MIDI port is opened.
Use src/control_v1.hpp and the Winamp process ID to identify the matching
top-level WinampWaveCueWindow1 when running multiple instances. Example
for a single instance from a controller worker thread:

    namespace api = wavecue::control;
    HWND window = FindWindowW(api::windowClass, nullptr);
    UINT message = RegisterWindowMessageW(api::message);
    DWORD_PTR result = 0;
    if (window && message && SendMessageTimeoutW(window, message,
        api::Navigate, LPARAM(-1), SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &result)) {
        // Nonzero result means accepted.
    }

Use a single ordered worker. A timeout means unknown outcome. Avoid automatic
retries. WPARAM is the command ID, LPARAM a signed scalar, zero when unused.
No pointers or strings. Zero reply means disabled, unavailable or rejected.
Commands return 1 on acceptance. Playback commands are queued asynchronously.

| ID | Operation | Value or reply |
|---|---|---|
| 1 | Version | 1 |
| 2, 3 | SelectedRow, PlayingRow | first selected row or current playlist position, 1-based. Position can exist while stopped |
| 4 | PlaylistSize | count |
| 5 | CursorMs | milliseconds plus one, zero when hidden |
| 10 | Navigate | -127 to +127 steps, nonzero. Requires loaded selection and idle or preview mode |
| 11, 12 | SetIn, SetOut | requires visible cursor and valid cue range |
| 13 | CancelCursor | cancel target and pending preview jump |
| 14, 15 | PreviewStart, PreviewStop | start at target or zero using configured endpoint, or stop and clear |
| 16 | PreviewVolume | headphone percent 0-100 |
| 20-24 | Previous, Play, PauseToggle, Stop, Next | explicit live transport commands |

No playlist reordering or selection writes in v1. Avoid changing the live
playback position to simulate editor selection.

## Winamp 5.x / Windows 7 acceptance checks

- With API off, test fixed steps, inversion, partial detents, timeout, old
  click placement and Esc. Verify API version returns zero.
- Turn acceleration on. Test slow, rapid and reverse motion near both ends.
- Play A, select B, monitor B on separate headphones. Check the target stays
  put after the preview jump. Set both cues on B and verify A continues.
- Change selection during a pending jump. Check neither target nor cue leaks.
- With Explorer foreground, enable the interface and query version and rows
  from a controller. Check Navigate and cue placement preserve keyboard focus.
- Test live transport separately off air. Disable API and repeat version query.
