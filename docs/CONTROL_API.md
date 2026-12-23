# Experimental WaveCue control v1

Native navigation works with the API off.
When Winamp (including its skin windows) or WaveCue is in front and WaveCue is visible,
the wheel navigates Selected Track regardless of pointer location, including
over another window. The foreground process determines routing, regardless
of pointer coordinates. Preferences, Set Planner, Wave Catalogue, their
popups, standard dialogs and menus keep their own scrolling when active. Switching applications ends a middle-button
audition. Continuous preview still uses its usual stop controls.

A temporary WH_MOUSE_LL hook routes wheel and middle-button input while
a navigation window is active. It posts commands with the original wheel timestamps.
If unavailable, messages delivered directly to Winamp still use the local route.
The first silent step starts at zero. Green is the silent cue cursor.
During headphone preview orange tracks playback and remains the cue source
even after the navigation timeout. Blue marks only the next seek. After
the configured delay (default 300 ms) without wheel input the jump starts. Blue clears when audio starts.
During PREVIEW, click SET IN, SET OUT, LOOP IN or LOOP OUT, then click the selected waveform
to place the cue without seeking or cancelling a queued jump. Click the same
button again to cancel. An invalid placement leaves the button armed.
Shift-click any of these buttons to use orange immediately, as do API commands 11/12 and 30/31.
These cursor actions require an audible position. Silent NAV still uses green.
Esc or a selection change clears navigation and preview. After the silent
cursor expires, click-to-place is available again.
Editing cues updates normal Auto IN/OUT rules, including for the live file.

During preview, DELETE (or the Delete key with WaveCue focused) arms
one marker deletion. Click IN, OUT or a cue to remove it. A miss keeps
deletion armed. Press DELETE again to cancel. Neither action interrupts
headphones or changes a queued jump. Esc still stops preview.

With the green cursor visible, hold the middle mouse button anywhere to listen from green. Orange advances while green
stays fixed. Release anywhere to stop and restart the green cursor timeout.
To keep listening, tap Shift while holding the middle button, or hold Shift before
middle-clicking. Release both in either order. The same headphone stream continues
without a seek or restart. Esc or PREVIEW stops it. Wheel motion is ignored during
a momentary hold and resumes once continuous preview takes over. Esc or changing tracks cancels the
probe and clears the cursor. This gesture leaves continuous preview alone.

Selecting a track is silent.
Choose a separate headphone output in Audio Preview. Shift + wheel starts headphone preview at
the resulting cursor position. Release Shift to continue seeking with the wheel.
For an uncached track the first gesture starts at zero and requests the waveform.
Esc or a different selected track stops preview.

BlockPlaylistDoubleClick defaults to 1. The Technical checkbox converts
standard left double-clicks inside Playlist Editor to ordinary clicks while
WaveCue is loaded. This also affects other double-click actions in that editor.
Keyboard playback and custom skin gestures are outside this guard.
Off air, play A, select B, double-click B and drag it. Check A keeps playing,
then audition B with Shift + wheel. Verify Esc, switching tracks, both guard
settings and persistence after restart with the actual Winamp skin.

Audio Preview preferences keep the original fixed step and inversion.
Mouse acceleration defaults to on. Existing Acceleration settings take
precedence. Turn acceleration off to choose a fixed step. Jog commands
keep their own acceleration.

In Audio Preview, use Apply timing to save all six values in milliseconds.
Reset timing immediately restores only those six defaults. The first four
values set the fast, medium and fine ranges with linear transitions between
them. Launch pause (MouseLaunchMs, 80) ends the initial burst. Seek delay
(PreviewSeekMs, 300, range 10–2000) controls headphone jumps independently.
Pending jumps keep the delay in effect when scheduled.

With WaveCue
closed, optional preview.ini overrides under [Navigation] are TimeoutMs
(5000, range 1000-60000), MinStepMs (250), MaxStepMs (15000, ceiling 30000),
and RampMs (jog only, 400, range 100-1000). Accelerated mouse input uses
MouseRampMs (220, range 100-1000) as the gesture timeout.

With acceleration enabled, a forward mouse wheel stroke starting at zero
advances 10 seconds per notch within the configured step limits. Six notches
cover one minute. By default an interval of 80 ms or more or a reversal ends this
initial burst. It can start again only from zero. The first event of a
batch starting at zero uses the same rate for every notch. Fixed steps
and controller jog commands are unaffected.

Away from zero the first event after a pause, reversal or source change uses
the fine step. Subsequent steps depend only on rotation speed. The latest
interval and previous smoothed interval have equal weight. A slow interval
brakes immediately. Events with identical timestamps retain the last step.
A first batch with no timing estimate uses the minimum for each detent.

| Steady interval | Step after first | Six notches |
| --- | --- | --- |
| 25 ms or less | 5.95 s | 30 s |
| 35–55 ms | 1.90 s | 9.75 s |
| 65 ms or more | 0.25 s | 1.5 s |

MouseFastMs (25) and MouseSlowMs (65) define the endpoints.
MouseMidStartMs (35) and MouseMidEndMs (55) define the medium range.
MouseRapidStepMs
(5950) is limited by MinStepMs and MaxStepMs. One fixed green readout shows NAV for the current position or JUMP for a
pending destination. Times display elapsed tenths. Cue placement and the API
retain millisecond precision. Fixed mode keeps the saved step.

ProtectWheelVolume defaults to 1. The Technical checkbox blocks standard
mouse wheel messages to the main player while WaveCue is loaded. Other
applications, independent skin handlers and multimedia keys are outside
this protection. Test off air at low volume with the intended skin.
For jog commands only, faster events increase the step exponentially
up to the maximum at 40 ms intervals. First pulse, reversal, or source change
uses the minimum. Send one signed tick per detent after MIDI normalization.

## Local Win32 interface

Enable local control API under Technical only on a trusted desktop.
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
| 5 | CursorMs | orange or green milliseconds plus one, zero if unavailable |
| 10 | Navigate | -127 to +127 steps, nonzero. Requires loaded selection and idle or preview mode |
| 11, 12 | SetIn, SetOut | requires orange or green cursor and valid cue range |
| 13 | CancelCursor | cancel target and pending preview jump |
| 14, 15 | PreviewStart, PreviewStop | start at target or zero using configured endpoint, or stop and clear |
| 16 | PreviewVolume | headphone percent 0-100 |
| 20-24 | Previous, Play, PauseToggle, Stop, Next | explicit live transport commands |
| 30, 31 | LoopIn, LoopOut | place selected loop boundary at orange or green |
| 32 | ToggleLoopHold | toggle live repetition once per press |
| 33 | ToggleAutoLoop | toggle one repeat on the selected track |

No playlist reordering or selection writes in v1. Avoid changing the live
playback position to simulate editor selection.

## Main playback loops

The footer labels AUTO LOOP as AUTO. The two-arrow button to its right switches loop playback on
or off. It starts off and remembers the choice across tracks and restarts
(LoopModule in the Navigation section of preview.ini). While off, playback
and the playlist clock ignore repetitions. Both waveforms still show loops.
Editing and AUTO LOOP remain available, including API commands 30, 31 and
33. HOLD stays clickable and displays HOLD : LOOP OFF without arming a repeat.
Command 32 returns zero. Regular cue settings remain active.
Switching off clears HOLD and cancels pending loop checks without deleting
markers or the per-track AUTO LOOP setting. Recalculate playlist time after
changing the switch. Master automation must also be on for live jumps.

Place LOOP IN and LOOP OUT on Selected Track by clicking the waveform or
using the green or orange cursor. The violet markers can be dragged or
removed with DELETE. Completing the pair enables AUTO LOOP. The cue file
stores both times in milliseconds (LI, LO) and the AUTO LOOP flag (LA).

Only the main Winamp transport jumps. Passing LOOP OUT triggers one repeat
per playback with AUTO LOOP enabled. Placing a marker behind playback does
not seek. HOLD toggles continuous repeats for the currently playing selection,
even with AUTO LOOP off. Click again to finish the current pass. HOLD can be
released while browsing another song. It clears on stop, track change, Esc,
closing WaveCue, changing loop settings or disabling master automation.
The master switch gates both modes. An earlier active cue OUT takes priority.
At equal times the loop runs before cue OUT. Playlist total estimates one
automatic repeat and excludes manual HOLD time.

The jump uses Winamp IPC_JUMPTOTIME. No extra audio buffer or crossfade is
added. Output latency, decoder seek accuracy and Windows timers can cause
gaps or overshoot. Allow room before EOF and test off air.

## Winamp 5.x / Windows 7 acceptance checks

- With the two-arrow switch off, place, drag and delete loop markers, then
  save a pair with AUTO LOOP on. Verify playback crosses OUT without jumping
  and reopening the track shows both markers. Click HOLD and check that it looks enabled, shows LOOP OFF and stays unlatched.
  Enable loop playback and verify HOLD is still off.
- Enable the two-arrow button. Set two loop markers on B while A plays. Verify preview passes OUT normally.
  Play B and verify one repeat. Toggle HOLD on and off across several passes.
  Restart and check the two positions and AUTO LOOP survive while HOLD is off.
- Test matching cue OUT and LOOP OUT, then move cue OUT earlier. Check master
  off, SEEK past the boundary, DELETE and the narrowest window size.

- With Winamp, Playlist Editor and WaveCue in front in turn, test wheel,
  Shift + wheel and middle hold over the title, toolbar and desktop.
  Switch to Explorer during a hold. Verify headphones stop and Explorer scrolls.
  Verify ordinary scrolling in Preferences and the catalogue.
- Open a long Set Planner list with no selected rows. Scroll before clicking
  a row, after clicking the background, after dragging the scrollbar and
  after using Import. Verify the selection, WaveCue cursor and volume stay
  unchanged. Repeat with several rows selected and with a non-scrolling list.
- With API off, test fixed steps, inversion, partial detents, timeout, old
  click placement and Esc. Verify API version returns zero.
- Turn acceleration on. Test slow, rapid and reverse motion near both ends.
- Play A, select B, monitor B on separate headphones. Click SET IN and place
  it away from orange. Verify uninterrupted playback and the clicked position.
  Repeat with LOOP IN and LOOP OUT with loop playback off and on. Verify
  Shift-click captures orange, and a second plain click cancels placement.
  Cancel SET OUT with a second click. Shift-click SET IN while blue is
  pending and check it follows orange. After the jump verify blue disappears.
  Wait past the timeout, Shift-click SET OUT at orange and verify A continues.
- During preview, arm DELETE, miss a marker, then remove it. Verify orange
  keeps moving, the next normal click seeks and a second DELETE cancels
  when armed. Repeat with the keyboard. Check silent deletion stays active.
- Change selection during a pending jump. Check neither target nor cue leaks.
- With Explorer foreground, enable the interface and query version and rows
  from a controller. Check Navigate and cue placement preserve keyboard focus.
- Test live transport separately off air. Disable API and repeat version query.
