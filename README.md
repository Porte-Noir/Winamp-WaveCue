# WaveCue — modern DJ tools and waveform plugin for classic Winamp

[![Download RC4](https://img.shields.io/badge/Download-RC4-24834b?style=for-the-badge)](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-win32.zip)
[![Download Beta](https://img.shields.io/badge/Download-Beta-e6aa26?style=for-the-badge)](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/wavecue-beta/WaveCue-v1.0.0-beta-win32.zip)

**Classic Winamp 5.x · Windows · 32-bit plugin**

[RC4 release notes](https://github.com/Porte-Noir/Winamp-WaveCue/releases/tag/v1.0.0-rc4) · [Matching source](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-source.zip) · [Checksums](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/SHA256SUMS.txt) · [Previous RC3](https://github.com/Porte-Noir/Winamp-WaveCue/releases/tag/v1.0.0-rc3)

WaveCue is a free, open-source General Purpose plug-in for classic Winamp. Prepare cue points, audition tracks on headphones, search a local collection and arrange a DJ set by key, BPM and energy. The waveform windows, Wave Catalogue and Set Planner share one DLL.

## What's new in RC4

- [Energy profiles](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/ENERGY_ANALYSIS.md) share one analysis pass. Choose V3, K1 (default) or experimental V4 under **Technical**.
- [Turbo Index](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/TURBO_INDEX.md) runs two, four or eight workers while playback is stopped. SQLite stores analysis metadata locally.
- Set Planner checks duplicate filenames and improves Smooth and Goofy sorting. The catalogue shows five energy levels while the planner retains three relative levels.
- Middle-click toggles headphone preview. Mouse navigation stays local to Winamp.

See the [RC4 notes](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/RELEASE_NOTES_RC4.md) for installation, changes and limitations.

RC4 is the recommended release candidate. The separate Beta download follows the beta branch. WaveCue is an independent community project with no affiliation to Winamp.

## How Porte-Noir developed Energy V3

RC3 was the first WaveCue release candidate to include energy analysis. It grew out of a decision Porte-Noir already made by ear when planning a set. **Which of these two tracks feels more intense?** Getting that order right matters most when a quiet passage leads into a peak.

Porte-Noir started with 200 tracks and made 490 decisive, non-repeated listening choices. The first model measured attacks, the balance of bass and treble, and sound density. The second added ten measurements, including how the spectrum changes over time and what happens during the loudest 15 seconds. V3 blends the two models and keeps BPM separate.

### What a blues track revealed

One blues recording sounded forceful to Porte-Noir but landed near the quiet end of the scale. Among 162 tracks, it had the **fourth-lowest** spectral change across the full mix. Looking at the highs alone, it ranked in the **top 25** for spectral change. A prominent bass part could be masking activity higher up.

That discrepancy prompted a fresh scan of **826 files**. The research tool measured seven characteristics independently in four frequency bands. Porte-Noir also completed **300 more listening comparisons**, including nine ties, and revisited two decisions after a second listen.

| Listening round | V3 agreed with the DJ | Low vs. High pairs only |
| --- | ---: | ---: |
| Original development set | 377 / 490 | 126 / 131 |
| Follow-up set | 213 / 291 | 49 / 51 |

These figures describe one DJ’s judgments. In the follow-up, V3 matched just 57 of 99 choices within the same tier. That makes the score most useful for shaping the broad rise and fall of a set. Close calls still reward a listen.

### Why RC3 kept V3

On 58 decisive comparisons held back for evaluation, V3 matched 47 choices. Two alternatives combining rhythm and timbre matched 45 and 48. The best gained one decision, too little to justify a more complex model. The 28 extra measurements remain in the research tool.

Performance mattered too. On the same 12 tracks, optimizing the FFT brought average research benchmark time from 8.17 to 1.26 seconds per track. Actual scan time in Winamp depends on the decoder, hardware and cache.

[Read the analysis methods, listening results and limitations](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/ENERGY_ANALYSIS.md)

## Screenshots

These earlier screenshots illustrate the layout. RC3 adds energy indicators and Live controls.

### WaveCue in classic Winamp

![WaveCue running alongside classic Winamp](screenshots/screenshot%20wavecue.jpg)

### WaveCue waveform windows

![WaveCue Actually Playing and Selected Track waveforms](screenshots/screenshot%20wavecue%20seul.jpg)

### Set Planner

![Set Planner for harmonic DJ set preparation](screenshots/screenshot%20planner%20seul.jpg)

## Download and install

1. Download the **RC4 Win32 ZIP** above.
2. Close Winamp completely.
3. Extract **gen_wavecue.dll** to the Winamp Plugins folder (commonly C:\Program Files (x86)\Winamp\Plugins\), replacing an older WaveCue DLL if necessary.
4. Restart Winamp. Find the plugin under **Options > Preferences > Plug-ins > General Purpose**.
5. Open **Set Planner** from WaveCue's preferences. It is built into the same DLL.

See [INSTALL.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/INSTALL.md) for updating, removing and troubleshooting.

## What does WaveCue add to Winamp?

WaveCue keeps the familiar Winamp interface and playlist workflow while adding preparation and mixing-oriented tools. It is especially suited to DJs, internet-radio presenters and music streamers who want to keep using classic Winamp rather than switch to a complete DJ application.

## WaveCue features

- Separate **Actually Playing** and **Selected Track** waveform views
- Manual or optional automatic waveform loading and local caching
- Persistent In/Out points, Auto In/Out and protected Seek mode
- Track preview, BPM analysis and musical keys in Camelot notation
- Visual streaming-delay indication
- Optional local Energy V3 analysis with three matching status lights on each waveform. Unavailable scores stay unlit. Blue means Low, green means Medium and magenta means High.
- Use the wheel to move the green cue cursor silently. Hold the middle button to audition, or use Shift+wheel for headphone preview.
- Set LINK IN and LINK OUT to loop backwards or jump forwards. AUTO triggers once. HOLD repeats the action on each crossing.
- Technical preferences can block wheel volume changes, playlist double-click playback and left/right arrow seeking.
- The local [Control API](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/CONTROL_API.md) is off by default. Enable it only for trusted desktop tools. Mouse navigation works independently.
- On-demand playlist duration estimate using saved cue points and compatible DirectSound crossfade/buffer settings
- Optional Early Cue-In for compatible local decoder and DirectSound combinations — [diagnostics and maintenance](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/EARLY_CUE_IN.md)
- Playback waveform loading remains independent of rapid selection changes

## Set Planner features

[Experimental Live mode](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/SET_PLANNER_LIVE.md) keeps the active Winamp occurrence locked while arranging the rest of the set.

- Import Winamp playlists without changing playback
- Sort all or selected tracks by harmonic transitions
- Color-coded transitions, BPM and Camelot key display
- Track locks, harmonic breaks, manual ordering, undo
- Per-position Default / Low / Medium / High energy targets with set-relative ranking
- A yellow triangle flags unusual energy values. They keep their outer tier while the other tracks define the reference scale.
- Smooth uses Medium as a bridge between Low and High, with exceptions for explicit targets.
- Global harmonic refinement across locked tracks and break markers while preserving their positions and valid jumps; red transitions are prioritized
- Explicit **Export to Winamp** when the set is ready, skipping missing local files
- Track numbers exclude planner-only markers

## Wave Catalogue features

Wave Catalogue is a lightweight local music search tool for DJ set preparation. It lets you find tracks by musical key and tempo across selected music folders, then add matching tracks directly to Set Planner without changing the current Winamp playlist or playback.

- Search by exact Camelot key, BPM (±10), or energy level, alone or combined
- Recognize half/double-tempo matches and highlight alternate-tempo matches in yellow
- Search multiple music folders and their subfolders; add or remove individual folders, or clear the selection
- Remember selected folders and the last location used by the folder picker, which supports Ctrl/Shift multi-selection
- Display matching tracks with their Camelot key, BPM and energy. Sort by key, tempo or energy and expand or collapse folder groups
- Open a track's location in Windows Explorer or transfer selected tracks in display order before the reserve. One Undo removes the batch.
- Use F11 for full screen and Esc to return to the window. Search progress and Cancel are available during loading.
- Index Folder in WaveCue preferences: analyze missing key, BPM and optionally energy metadata across separately selected folders, reusing existing analysis and working in the background
- Store lightweight analysis metadata locally; indexing does not require generating or saving a full waveform for every track

Open **Wave Catalogue** from WaveCue's preferences. Set up **Index Folder** to analyze music folders that have not yet been indexed, then select the folders to search in the catalogue and choose a key, BPM or energy level before clicking **Search**.

The project was developed by a French-speaking creator and includes several French-language interface options.

## Compatibility

- Classic Winamp 5.x **32-bit** on Windows, with General Purpose plugin support
- Local audio files, including MP3, FLAC, M4A, OGG and AIFF (subject to system decoder support)
- Cues and caches are stored locally under %APPDATA%\Winamp_WaveCue; original audio files are unchanged
- Windows 7 SP1 was an original target. Please report compatibility results for specific Windows and Winamp versions.

## License and corresponding source

The **combined plugin DLL is distributed under GNU GPL version 3**, because GPL-licensed components are statically linked: see [LICENSE](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/LICENSE). WaveCue-originated code previously carried MIT terms, preserved in [LICENSES/MIT-WaveCue-original.txt](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/LICENSES/MIT-WaveCue-original.txt). Third-party licensing and attribution: [THIRD_PARTY_NOTICES.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/THIRD_PARTY_NOTICES.md).

Every official binary ZIP is accompanied by a **matching corresponding-source ZIP** with libraries, build scripts and source. See [docs/SOURCE_BUILD.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/SOURCE_BUILD.md). Source for the generated binary is available for download alongside the executable.

### WaveCue Energy V3 attribution

> WaveCue Energy V3 — Original concept, research and perceptual calibration by Porte-Noir (2026).

Under section 7(b) of the [GNU GPLv3](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/LICENSE), when distributing copies or modified versions containing Porte-Noir’s contributions to [hybrid.hpp](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/src/hybrid.hpp) or [energy_probe.hpp](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/src/energy_probe.hpp), preserve this credit in the corresponding source. This term applies only to those contributions. It requires no splash screen or in-app credit.

## Credits

**Concept, direction, testing and validation:** Porte-Noir  
**AI-assisted development:** ChatGPT (OpenAI)

For WaveCue Energy V3, Poe (OpenAI’s ChatGPT) assisted with data analysis, simulations and implementation.

WaveCue Energy V4 — Porte-Noir led the design, listening tests and perceptual calibration. Poe (OpenAI’s ChatGPT) assisted with analysis, simulations and implementation. [RC4 source with V4 credits](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc4/WaveCue-v1.0.0-rc4-source-credits.zip).

Read [the story behind WaveCue](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/PROJECT_HISTORY.md).

## Version history

- [RC4 release notes](https://github.com/Porte-Noir/Winamp-WaveCue/releases/tag/v1.0.0-rc4) · [Changes since RC3](https://github.com/Porte-Noir/Winamp-WaveCue/compare/v1.0.0-rc3...v1.0.0-rc4)
- [RC3 release notes](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/RELEASE_NOTES_RC3.md) · [Changes since RC2](https://github.com/Porte-Noir/Winamp-WaveCue/compare/v1.0.0-rc2...v1.0.0-rc3)
- [RC2 release notes](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/RELEASE_NOTES_RC2.md)
- [RC4 source tree](https://github.com/Porte-Noir/Winamp-WaveCue/tree/v1.0.0-rc4) · [Build instructions](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc4/docs/SOURCE_BUILD.md)

## More information

Source and downloads: [GitHub releases](https://github.com/Porte-Noir/Winamp-WaveCue/releases).
