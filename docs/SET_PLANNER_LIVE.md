# Set Planner — Live mode (experimental)

## Use

1. Start playback in Winamp with Shuffle off.
2. Tick **Live** beside Smooth. The planner imports the actual playing playlist
   occurrence and all following entries, ignoring earlier positions. The
   current occurrence is the first row, marked **LIVE**, locked against
   sorting, dragging, removal, unlock and target changes.
3. Arrange the remaining set, including tracks added from Wave Catalogue,
   using the usual harmonic, energy, Smooth and manual controls.
4. Select **Export Live** and confirm. The current occurrence stays in
   Winamp and becomes playlist entry 1. The remaining planned songs (including
   reserve songs, as in the normal export) follow it; planner markers are omitted.
5. On the next song, use **Import / Refresh** to start a new Live plan. If the
   playlist or playing occurrence has changed, export refuses the stale plan.

The checkbox is retained while the planner window is hidden; it starts off
when the plugin is restarted. Changing mode immediately imports a new plan
and discards the previous plan; undo is scoped to the current Live import.
Unticking Live returns to the standard complete-playlist workflow.
No automatic export occurs.

## Safety design

- The snapshot includes the full Winamp playlist and current occurrence index,
  plus the actual decoder filename and active playback status checked through
  the Winamp IPC. Duplicate paths are distinguished by playlist index.
- No global playlist clear, simulated keyboard, Stop, Play, seek, or change
  of playback position is issued by Live export.
- The native playlist-window IPC_PE_DELETEINDEX (104, selector in wParam)
  performs the same individual entry removal used internally by Crop Selected.
  The currently playing entry is never the deletion target. To avoid a gap
  in the queue, the new tail is appended and verified **before** deleting the
  original non-anchor entries in descending index order. The final playlist
  is checked for the expected order and anchor. The SDK and operation can
  be reviewed in Winamp's ipc_pe.h and Pledit.cpp.
- Live requires a valid native playlist window on the same UI thread, active
  playback (or pause), and Shuffle off. A 20-second guard before the known
  natural end or enabled WaveCue Auto OUT protects the transition; refresh
  on the next song if too late. Paused playback is accepted.
- The complete original snapshot is rechecked after confirmation. Missing
  planned files or an unsatisfied Smooth constraint stop export. An unexpected
  Winamp operation stops further changes and asks the user to inspect the queue;
  partial additions/deletions can remain. A rejected append or late crop can roll back verified appended entries before any original entries are deleted. No clear/stop/restart recovery is attempted.
- Live import accepts up to 2,000 remaining entries and a 10,000-entry
  full playlist. Existing cache and audio formats remain unchanged.
- These controls do not assert that a confirmed operation is free of audio
  glitches on every Winamp/output-plugin version. Test before public mixing.
  Shuffle must remain off; repeat/loop behavior is left to Winamp and WaveCue.

## Validation

Portable tests in tests/live_plan.cpp use a fake native playlist, checking
duplicate occurrences, repeated export, final-track export, stale transport,
append failure, unexpected deletion failure and late transition guard. The
Windows DLL and a real Winamp session still require testing:

- Play a track halfway through a playlist, including repeated filenames.
- Tick Live, reorder, add a Catalogue track, attempt to remove/unlock the
  first row, then export. Observe elapsed playback time and audio continuity.
- Wait for the next track during confirmation; export should refuse.
- Check Auto OUT, a paused track, Shuffle, and the next natural transition.
- Verify that the normal export works when Live is unchecked.
