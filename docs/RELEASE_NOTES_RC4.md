# WaveCue + Set Planner 1.0.0 RC4

Pre-release for classic **32-bit Winamp 5.x**. RC4 uses the plug-in code tested in [build #383](https://github.com/Porte-Noir/Winamp-WaveCue/actions/runs/53061245837), rebuilt with RC4 version information.

[Download the Win32 plug-in](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-win32.zip) · [Complete source with dependencies](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-source.zip) · [SHA-256 checksums](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/SHA256SUMS.txt)

## Updating from RC3

Exit Winamp, back up **%APPDATA%\Winamp_WaveCue**, then replace **gen_wavecue.dll** in the Winamp Plugins folder and restart. Keep your existing cache and cues. To fill in older or incomplete energy records, enable **Analyze energy** and run **Index Folder** once on your music folders. A complete record supports all three profiles.

## What changed since RC3

### Energy and Wave Catalogue

- Choose **V3**, **K1** (default) or experimental **V4** under Preferences → Technical. V3 keeps the original score. K1 accounts for rhythmic impact near classification boundaries. V4 adjusts for density and impact and limits the effect of promotions.
- The catalogue distinguishes **Chill, Low, Medium, High and Full-On**. The waveform lights also distinguish the extremes. Set Planner keeps **Low, Medium and High** relative to the active set.
- Listening comparisons across electronic, acoustic, blues and heavier material helped calibrate the profiles. A strong kick, sustained density and perceived tempo can lead to different judgments. These labels are a DJ preparation aid.
- Open the cache folder from Technical. SQLite stores key, BPM and energy metadata locally. Waveforms and cue files stay separate. Older metadata is read on demand.

### Set Planner

- When importing duplicate filenames, choose whether to keep them. Sorting large selections now shows progress.
- Smooth treats a Medium bridge as a preference when the available tracks make it difficult. Goofy balances runs of Camelot B tracks with tempo continuity. Locks and explicit targets still matter.

### Indexing large collections

- **Preferences → Wave Catalogue → Turbo** offers 2, 4 or 8 concurrent workers, CPU load, progress, active files, estimated time remaining and failure reporting. Worker counts are not guaranteed speed multipliers.
- Stop playback before starting Turbo. Starting playback requests a stop. Esc and Stop cancel after current operations finish. Completed analyses remain cached. Ordinary Index Folder remains available.

### Playback, preview and responsiveness

- Middle-click toggles headphone preview. Stopping preview returns the navigation cursor to its starting point.
- WaveCue reuses waveform drawing coordinates and batches drawing operations. Mouse handling now uses Winamp's own messages. This addressed reported pointer stutter during playback on the Windows 7 test system. Other applications keep their own mouse input.
- Improved opening of certain MP3 files with nonstandard ID3v2.3 text tags. Some older files can still fail to decode.
- Preferences, waveform controls, indexing and playback logic are organized into separate source modules. Installation still requires only one DLL.

## Testing and credits

The Windows build runs automated tests before packaging. Manual checks included waveform navigation, headphone preview and playback on Windows 7. Hardware, Winamp skins and audio drivers vary. Please report regressions with your Winamp version, output plug-in and steps to reproduce.

WaveCue Energy V3 — Original concept, research and perceptual calibration by Porte-Noir (2026). Poe (OpenAI’s ChatGPT) assisted with analysis, simulations and implementation.

WaveCue Energy V4 — Porte-Noir led the design, listening tests and perceptual calibration. Poe (OpenAI’s ChatGPT) assisted with analysis, simulations and implementation.

[RC4 source with V4 credits](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-source-credits.zip) adds attribution to source comments and documentation only. The original packages and DLL are unchanged.

Distributed under GPLv3. Use the complete source ZIP linked above for the matching dependency sources and build instructions. See BUILD-INFO.txt for the DLL signing status.
