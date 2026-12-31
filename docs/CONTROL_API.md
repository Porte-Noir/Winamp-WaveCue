# Experimental WaveCue control v1

SEEK is available when the upper waveform has a duration, including while
stopped. Click SEEK, then click ACTUALLY PLAYING. When stopped this starts
the current track at the chosen position, overriding automatic IN once.
During playback or pause it sends a seek only. A different playlist selection
does not change the target. Switching the current file cancels armed SEEK.

With master automation and Early Cue-In enabled, SWITCH and SEEK from stop
use the clicked time instead of the saved IN at decoder open on supported
local files with DirectSound. A confirmed flush avoids a second seek.
Pending decoder requests get up to 350 ms after playback becomes ready
before the next poll uses the ordinary Winamp seek as a fallback.
Test both commands on a track with a distinctive intro and a different
saved IN. Check zero, a later position, and normal Play after Stop.

Native navigation works with the API off.
In General Preferences, **Navigate waveform outside WaveCue** defaults to off
(`NavigateOutsideWaveCue=0` in the Navigation section of preview.ini).
Click WaveCue to focus it and use the wheel or middle-button audition over
its window. Winamp and Playlist Editor keep their normal wheel behavior.
Enable the option to restore foreground-wide navigation: when Winamp
(including its skin windows) or WaveCue is in front and WaveCue is visible,
the wheel navigates Selected Track regardless of pointer location.
Preferences, Set Planner, Wave Catalogue, their popups, standard dialogs
and menus keep their own scrolling when active. Continuous preview can
keep playing when focus changes; use its usual stop controls or return to
the navigation scope and middle-click again.

A temporary WH_MOUSE_LL hook routes wheel and middle-button input while
a navigation window is active. It posts commands with the original wheel timestamps.
If unavailable, messages delivered directly to Winamp still use the local route.
The first silent step starts at zero. Green is the silent cue cursor.
During headphone preview orange tracks playback and remains the cue source
even after the navigation timeout. Blue marks only the next seek. After
the configured delay (default 300 ms) without wheel input the jump starts. Blue clears when audio starts.
During PREVIEW, click SET IN, SET OUT, LINK IN or LINK OUT, then click the selected waveform
to place the cue without seeking or cancelling a queued jump. Click the same
button again to cancel. An invalid placement leaves the button armed.
Shift-click any of these buttons to use orange immediately, as do API commands 11/12 and 30/31.
These cursor actions require an audible position. Silent NAV still uses green.
Esc stops preview and restores a saved green start if present. A selection change clears both. After the silent
cursor expires, click-to-place is available again.
Editing cues updates normal Auto IN/OUT rules, including for the live file.

During preview, DELETE (or the Delete key with WaveCue focused) arms
one marker deletion. Click IN, OUT or a cue to remove it. A miss keeps
deletion armed. Press DELETE again to cancel. Neither action interrupts
headphones or changes a queued jump. Esc still stops preview.

With the green cursor visible, click the middle mouse button within the
active navigation scope to start continuous headphone preview from that
position. A second click returns green to that exact starting position
and restarts its timeout, even after wheel or waveform seeks. Without a
green start, middle-click stop keeps the last audible or opening position. An unplayed queued jump is cancelled. Releasing the button
has no effect, and no Shift modifier or mouse capture is needed. While
preview is active the wheel navigates as usual. The same toggle stops a
preview started with PREVIEW or Shift + wheel. Esc, selection changes and
closing WaveCue retain their usual stop behavior.

Selecting a track is silent.
Choose a separate headphone output in Audio Preview. Shift + wheel starts headphone preview at
the resulting cursor position. Release Shift to continue seeking with the wheel.
For an uncached track the first gesture starts at zero and requests the waveform.
Esc or a different selected track stops preview.

BlockPlaylistDoubleClick defaults to 0. The General Preferences checkbox converts
standard left double-clicks inside Playlist Editor to ordinary clicks while
WaveCue is loaded. This also affects other double-click actions in that editor.
Keyboard playback and custom skin gestures are outside this guard.
Off air, play A, select B, double-click B and drag it. Check A keeps playing,
then audition B with Shift + wheel over focused WaveCue. Verify Esc, switching tracks,
all guard settings and persistence after restart with the actual Winamp skin.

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

ProtectWheelVolume defaults to 0. The General Preferences checkbox blocks standard
mouse wheel messages to the main player while WaveCue is loaded. Other
applications, independent skin handlers and multimedia keys are outside
this protection. BlockArrowSeek also defaults to 0. Previously saved preferences
are retained. Test off air at low volume with the intended skin.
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
| 30, 31 | LoopIn, LoopOut | place LINK IN, LINK OUT respectively at orange or green |
| 32 | ToggleLoopHold | toggle selected file HOLD |
| 33 | ToggleAutoLoop | toggle automatic link on the selected track |

No playlist reordering or selection writes in v1. Avoid changing the live
playback position to simulate editor selection.

## Main playback links

The circular button beside AUTO enables both kinds of link and keeps its
setting across restarts. WaveCue master automation must also be enabled.
While the switch is off, both waveforms still show links and editing is
available. Neither transport nor playlist timing applies the link.

Playback crosses LINK IN and seeks to LINK OUT. A backward link is a violet
LOOP, a forward link is a yellow JUMP. Equal positions are invalid.
Completing a pair enables AUTO for one traversal per playback. An earlier
active cue OUT takes priority. A jump past that limit is ignored.
The playlist estimate adds one automatic loop or subtracts one automatic
skip. Manual HOLD time is excluded. Recalculate after editing.

HOLD enables every crossing of LINK IN on the selected file. Arm it before playback
or after an AUTO jump, even with AUTO off. A LOOP returns automatically.
For JUMP, use SEEK to return before LINK IN for each new test. Playback
continues forward after LINK OUT. Multiple files can be prepared independently.
A successful link seek under HOLD marks that file as fired. Stopping or leaving the track clears
only a fired HOLD. Pause preserves it. Skipping a prepared file before it repeats preserves it.
Esc or closing the panel releases a fired HOLD on the playing track.
Deleting a boundary clears HOLD. Moving the markers preserves it.
All HOLD states are memory-only and reset on plugin shutdown.

Cue files store LINK_IN and LINK_OUT in milliseconds and LINK_AUTO as 0/1.
Old experimental LI, LO and LA keys are ignored. Normal cue keys are unchanged.

The jump uses Winamp IPC_JUMPTOTIME. No extra audio buffer or crossfade is
added. Output latency, decoder seek accuracy and Windows timers can cause
gaps or overshoot. Allow room before EOF and test off air.

## Winamp 5.x / Windows 7 acceptance checks

- Clear the playlist selection. HOLD should dim with LINK IN/OUT and ignore
  clicks. Select a track with a waveform and valid links. Arm HOLD while
  stopped with the LINK module off. Deselect and reselect it to verify the
  armed state is preserved.
- Arm HOLD on B and C while A plays. Skip B before LINK IN and verify it
  stays armed. Return to B, let it repeat, then switch to A. Verify B clears
  and C stays armed. Repeat with Stop then Play on B instead of switching to A.
  Verify Pause keeps HOLD. Restart Winamp and verify C clears while links remain.
- Test both marker orders on the same track. Check forward jumps with AUTO
  enabled, disabled and with the circular switch off. Verify the headphone
  preview ignores both directions and playlist time reflects the active link.

- With Navigate waveform outside WaveCue off, scroll a long Playlist Editor
  list while it is focused; confirm the waveform cursor and playback stay put.
  Focus WaveCue explicitly and test wheel, Shift + wheel and middle-click over
  WaveCue, then hover another window; verify no tracker movement there.
  Enable the option and repeat with Winamp, Playlist Editor and WaveCue in
  front in turn, over the title, toolbar and desktop. Verify both routing modes.
  Middle-click twice, including quick clicks and during a queued preview seek:
  each press toggles once, no release stops playback, and the second press
  cancels the pending jump and restores the original green cursor. Test focus changes,
  track changes, Esc, the Preview button and ordinary scrolling in Explorer.
  Verify ordinary scrolling in Preferences and the catalogue.
  Restart and verify the saved scope; with a clean preview.ini, verify all
  three playback protection checkboxes and external navigation start unchecked.
- Open a long Set Planner list with no selected rows. Scroll before clicking
  a row, after clicking the background, after dragging the scrollbar and
  after using Import. Verify the selection, WaveCue cursor and volume stay
  unchanged. Repeat with several rows selected and with a non-scrolling list.
- With API off, test fixed steps, inversion, partial detents, timeout, old
  click placement and Esc. Verify API version returns zero.
- Turn acceleration on. Test slow, rapid and reverse motion near both ends.
- Play A, select B, monitor B on separate headphones. Click SET IN and place
  it away from orange. Verify uninterrupted playback and the clicked position.
  Repeat with LINK IN and LINK OUT with loop playback off and on. Verify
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
