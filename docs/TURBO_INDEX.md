# Turbo Index (experimental)

In Preferences > Wave Catalogue, select folders using the existing folder picker
and open Turbo. Choose x2, x4 or x8 and Start. These options specify the number
of simultaneous analysis workers; they do not guarantee a particular speedup.
The CPU meter reports total system CPU utilization. The window displays queued
and completed tracks, estimated remaining time and errors. Escape or Stop
cancels cooperatively; Closing during indexing also cancels. The usual
Index Folder action retains its previous serial scheduling. Turbo removes the
10,000-pending-track-per-run cap and discovers the files off the UI thread.

Turbo uses the same decoder, harmonic probe, V3/K1/V4 energy and BTrack calculation
as normal indexing. Both indexers produce all three energy profiles in one
pass when Analyze energy is enabled, even if the active profile is V3 or K1.
A complete cache can be projected to any profile without re-decoding.
Older partial or outdated energy records are backfilled without rerunning
valid Key/BPM analysis. The normal playback/selected waveform worker remains
separate. FFTW plan creation and destruction are serialized using the
libKeyFinder planner mutex, while independent transforms execute concurrently.
The workers run at below-normal Windows thread priority. CPU or disk saturation
may slow other applications. Stop playback before starting Turbo. Starting
playback requests cancellation of the scan.

## Database and upgrades

The cache folder contains metadata.sqlite3 (SQLite 3.51.3, static). Key, BPM,
energy version, score, K1 promotion and the alternate BPM preference share a
row by the existing path hash. Independently stamped analysis columns allow
partial updates. Waveforms remain in .wfc and cue files remain in their
original location outside the cache.

Legacy .wfc.meta, .wfc.energy and .wfc.fast files are imported on access only
when their corresponding database values are absent, preserving the current
stamp and energy version validation. Leave the originals in place during
testing. A fresh cache uses SQLite directly. The plugin falls back to the
previous format if it cannot open SQLite; Turbo will report this condition
and refuse to start. No migration deletes old records or requires decoding
audio. Close Winamp before copying the directory or changing versions so
SQLite can flush and close its journal. For a clean test, rename the old
cache directory while Winamp is closed and keep it as a backup.

Suggested benchmark: the same 200 audio files and a new cache for each run,
first normal Index Folder, then Turbo x2, x4 and x8. Compare elapsed time,
the completed and failed counters, and Key/BPM/energy values. A system's
number of logical processors, disk media and codec mix determine throughput.
