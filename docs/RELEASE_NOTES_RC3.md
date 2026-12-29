# WaveCue + Set Planner 1.0.0 RC3

This pre-release brings Energy V3, Live set planning, headphone navigation and the updated Wave Catalogue to classic **32-bit Winamp 5.x**. It uses the playback and analysis code from [build #346](https://github.com/Porte-Noir/Winamp-WaveCue/actions/runs/52468072221), rebuilt with RC3 version information.

[Download the Win32 plug-in](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc3/WaveCue-v1.0.0-rc3-win32.zip) · [Complete source with dependencies](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc3/WaveCue-v1.0.0-rc3-source.zip) · [SHA-256 checksums](https://github.com/Porte-Noir/Winamp-WaveCue/releases/download/v1.0.0-rc3/SHA256SUMS.txt)

## What changed since RC2

### Plan the energy of a set

- Enable **Energy** in **Preferences → Analysis**. WaveCue measures 15 audio characteristics locally and caches the result separately from cues, key and BPM. No account or external analysis service is required.
- Read the waveform and catalogue lights as **blue** for Low, **green** for Medium and **magenta** for High. An unlit indicator means the score is unavailable.
- Set Planner ranks tracks within the active set. Even an acoustic set can have its own high points. Choose Low, Medium or High for a numbered position, or leave it at Default. A yellow triangle identifies an unusually high or low score that is excluded from the reference distribution.
- **Smooth** uses a Medium track to bridge Low and High. An explicit target can allow a direct arrival. Locks and harmonic constraints still apply.

### Rework the queue during playback

With Shuffle off, enable **Live** to lock the playing track at the top of the plan and arrange what comes next. **Export Live** asks for confirmation, removes earlier playlist entries and keeps the current track followed by the planned queue, including reserve tracks. It checks for playlist changes and guards the last 20 seconds before a known ending or active Auto OUT.

Switching modes replaces the current plan. Save a playlist copy before trying Live. If Winamp interrupts an export, inspect the queue before continuing. [Live mode guide](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/docs/SET_PLANNER_LIVE.md)

### Find and add several tracks

- Search by energy alone or combine it with Camelot key and BPM. **Index Folder** can analyze energy in the background. Catalogue searches show progress and can be cancelled.
- Resize the window or use **F11** for full screen and **Esc** to leave it.
- Use **Ctrl+click** for separate tracks or **Shift+click** for a range. **Add to Planner** inserts the selection in display order before the reserve. Folder headings are skipped. One **Undo** reverses the batch.

### Cue, audition and repeat

- Navigate Selected Track silently with the wheel. Hold the middle button to audition from the green cursor, or use **Shift+wheel** for headphone preview. The catalogue, planner and preferences keep their own scrolling.
- Connect **LINK IN** to **LINK OUT** for a backward LOOP or a forward JUMP. AUTO performs one traversal. HOLD repeats the action on each crossing. The playlist clock includes automatic links and excludes manual HOLD time.
- SEEK and SWITCH can start at the chosen point on supported decoder and DirectSound combinations. **Preferences → Early Cue-In** now shows attachment and output diagnostics. The [local Control API](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/docs/CONTROL_API.md) documents these controls and the optional integration interface.

## Research behind RC3

Porte-Noir calibrated Energy V3 through paired listening comparisons. A follow-up examined 28 additional measurements across four frequency bands. The alternative formulas showed no consistent advantage on the reserved comparisons, so RC3 keeps the same V3 weights and cache format. [Methods and listening results](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/docs/ENERGY_ANALYSIS.md)

## Installation and limits

Close Winamp, extract **gen_wavecue.dll** from the Win32 ZIP into the Winamp **Plugins** folder and restart. All tools are in one DLL. Existing cue files stay in place. Windows 7 SP1 remains a target. Preview routing, seek timing and Early Cue-In depend on the installed devices and plug-ins. Test transitions on your setup before a live set.

[Installation](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/INSTALL.md) · [Early Cue-In](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/docs/EARLY_CUE_IN.md) · [Build instructions](https://github.com/Porte-Noir/Winamp-WaveCue/blob/v1.0.0-rc3/docs/SOURCE_BUILD.md) · [Full changes since RC2](https://github.com/Porte-Noir/Winamp-WaveCue/compare/v1.0.0-rc2...v1.0.0-rc3)

The combined DLL is distributed under GPLv3. Use the **source.zip** linked above for the matching third-party sources and build recipes.
