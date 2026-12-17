# WaveCue + Set Planner — v1.0.0-rc2

Second public prerelease for classic 32-bit Winamp 5.x, promoted from the tested beta.

## What's new since RC1

### Wave Catalogue
- Search local music folders by Camelot key and BPM, including half/double-tempo matches.
- Select multiple folders, remember browsing locations, sort by key/BPM and navigate folder groups.
- Add results directly to Set Planner or open their location in Explorer.
- Background folder indexing stores lightweight, file-stamped key/BPM metadata without generating waveforms; existing analysis is reused.

### Set Planner
- Global harmonic optimization across unlocked positions, even across locked tracks and manual harmonic-break markers.
- Prioritize fewer red transitions, preserve locked positions and valid manual +2, -2, +7 and -7 jumps; jointly replace both neighbours of a break when useful.
- Sort All and Sort Selection respect fixed/unselected positions, reserve boundaries, and the optional Goofy mode.
- Number real tracks only; planner markers and End of Playlist no longer consume track numbers.
- Export skips unavailable local files and preserves the current Winamp playlist if no tracks are accessible.

### WaveCue and playback
- Optional Early Cue-In for compatible local MP3, FLAC, OGG Vorbis, MP4/M4A and AIFF decoder / DirectSound combinations, with status in General Preferences.
- On-demand playlist duration estimate using saved cue points, track durations and supported Winamp DirectSound crossfade/buffer settings.
- Playing-track waveform analysis has priority and continues when other tracks are selected rapidly.
- Improved metadata caching, foreground analysis priority, decoder/storage organization and preference layout.

## Compatibility and known limitations

- Classic **32-bit Winamp 5.x** on Windows; Windows 7 SP1 remains a target. Format and Early Cue-In support depend on the installed input/output plugins. Unsupported combinations retain the ordinary cue-in path.
- The playlist clock is an estimate. Actual playback duration and third-party video renderers may differ because of their buffering, fade implementation, changed cues and track data.
- Harmonic optimization uses a bounded search: some red transitions may remain, especially with fixed tracks and conflicting jumps.
- The release includes the DLL's actual Authenticode status and SHA-256 digest. The DLL is not claimed to be code-signed; checksums do not establish publisher identity.

## Install

Download **WaveCue-v1.0.0-rc2-win32.zip** from Assets. Close Winamp, replace gen_wavecue.dll in its Plugins directory, then restart Winamp. WaveCue, Set Planner and Wave Catalogue are integrated in this one DLL.

See [INSTALL.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc2/INSTALL.md) for installation and removal. Compare the ZIP with SHA256SUMS.txt and consult BUILD-INFO.txt inside the binary archive.

## License and corresponding source

WaveCue's combined DLL is distributed under **GNU GPL version 3**. Download **WaveCue-v1.0.0-rc2-source.zip** for the matching source, dependency sources, build recipes and patches; the automatically generated GitHub source archives are not the complete corresponding source.

See [THIRD_PARTY_NOTICES.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc2/THIRD_PARTY_NOTICES.md) and [docs/SOURCE_BUILD.md](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc2/docs/SOURCE_BUILD.md).

## Credits

**Concept, direction, testing and validation:** Porte-Noir  
**AI-assisted development:** ChatGPT (OpenAI)

This is a prerelease; reproducible bug reports are welcome through GitHub Issues.
