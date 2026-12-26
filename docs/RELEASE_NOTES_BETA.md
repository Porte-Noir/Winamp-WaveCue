# WaveCue v1.0.0-beta — Energy V3 (26 December 2026)

A rolling prerelease for classic 32-bit Winamp 5.x. RC2 remains available unchanged.

## New in this beta

- Optional local Energy V3 analysis under Preferences > Analysis. No account, network service or API key is required for the analysis.
- Three matching status lights beside each waveform: black for unavailable, green for Low, yellow for Medium, red for High.
- Persistent, versioned energy cache separate from waveform, key and BPM metadata. Source audio is unchanged.
- Set Planner: Default / Low / Medium / High target per track position, with relative energy ranking within the active set. Energy requests take precedence over BPM preferences within the planner's harmonic and lock constraints.
- Smooth: avoid direct Low–High transitions in either direction, using Medium as a bridge. A satisfied explicit target can authorize its own arrival. If a valid arrangement cannot be found, the planner warns instead of silently exporting an incompatible order.
- Wave Catalogue: energy level search beside BPM and energy analysis during Index Folder when enabled. Cached changes refresh the catalogue. Existing metadata can be reused.
- Includes the preceding experimental playback/navigation work: improved headphone preview and mouse navigation, Loop/Hold, Control API, and Early Cue-In maintenance and diagnostics. See the corresponding documentation.
- Export to Winamp remains an explicit action; its button is at the bottom right.

## Research status

V3 remains the selected engine. In the 200-track development pool, 377 of 490 decisive, non-repeated comparisons agreed with the creator's preference after one corrected answer. Among 131 Low-vs-High comparisons, 126 agreed. On the 94 validation decisions consulted during development, 70 agreed. These are development results, not an independent accuracy guarantee or an absolute energy scale.

The proposed adaptive high-frequency correction did not improve validation, and a strong setting increased extreme inversions. No V4 coefficient change is included. Chosic and SoundStat were exploratory reference sources; neither is a runtime dependency. See [Energy analysis](https://github.com/Porte-Noir/Winamp-WaveCue/blob/beta/docs/ENERGY_ANALYSIS.md).

## Installation and testing

Close Winamp, then replace gen_wavecue.dll in its Plugins folder with the DLL from the Win32 ZIP. Restart Winamp. Enable Energy in Analysis if desired. Existing cues remain in the local cache area. Indexing large libraries may take time; evaluate cold-cache performance on your own hardware. Compatibility remains a beta target, especially across Winamp 5.x and Windows 7 configurations.

The release includes matching complete source, GPLv3 license notices and SHA-256 checksums. See [INSTALL](https://github.com/Porte-Noir/Winamp-WaveCue/blob/beta/INSTALL.md), [Control API](https://github.com/Porte-Noir/Winamp-WaveCue/blob/beta/docs/CONTROL_API.md), [Early Cue-In](https://github.com/Porte-Noir/Winamp-WaveCue/blob/beta/docs/EARLY_CUE_IN.md), and [Source build](https://github.com/Porte-Noir/Winamp-WaveCue/blob/beta/docs/SOURCE_BUILD.md).
