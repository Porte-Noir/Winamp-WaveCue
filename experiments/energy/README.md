# WaveCue — Energy research prototype V0.1

Standalone experiment, GPL-3.0-or-later (same as WaveCue). Does not load Winamp,
change its decoder, alter tracks, write tags, send network requests, play audio,
or modify the stable/beta branches. The energy score is provisional, uncalibrated,
and must not be represented as a validated measure of musical intensity.

## Windows: analyze an existing local collection

The isolated GitHub Actions workflow compiles a Win32 package using Visual
Studio 2022, static CRT, Win7 API target. Windows 7 actual runtime compatibility
has not been verified. Get the **WaveCue-Energy-Prototype-Win32** artifact from the
energy research workflow run. Extract the ZIP to any folder.

From Command Prompt (cmd.exe), run the scanner using your existing local
FFmpeg build, the directory of music you choose, and a new report path:

    wavecue_energy_scan.exe "C:\Tools\ffmpeg.exe" "D:\Music\Test" "D:\energy.csv"

Replace the example paths with your own. FFmpeg must be compatible with your
Windows installation. The scanner reads MP3, FLAC, OGG, AIFF, M4A, WAV, Opus,
AAC and WMA recursively (decoder support depends on FFmpeg). It skips directory
junctions, existing output CSVs, failed or too-short files, and never alters
the audio. A report already in use or previously saved is not overwritten.
A failed/truncated FFmpeg decode does not receive a score. The scanner is a
research utility; run it while not streaming or mixing. Do not upload audio.
Only send the CSV if you want us to compare your tracks with public metadata.
Relative paths are included for identification; remove identifying folder
names or substitute track identifiers if required.

The CSV contains `status`, `valid`, a provisional score in 0…1, five
normalized features, decoded and active duration, and elapsed time. Missing
energy stays blank, never zero. No library metadata or filenames are published
automatically. The scan is read-only except for writing the specified CSV.

The portable raw PCM CLI also works (use cmd.exe, not old PowerShell's text
pipeline):

    ffmpeg.exe -nostdin -v error -i "D:\Music\track.flac" -map 0:a:0 -ac 2 -ar 22050 -c:a pcm_f32le -f f32le pipe:1 | wavecue_energy.exe 22050 2

Prefer the scanner because it checks FFmpeg's exit code, whereas cmd.exe
usually reports only the process at the end of a pipe.

## Technical choices

- Reuse decoded PCM in a future WaveCue analysis worker; prototype processes
  samples in streaming blocks, bounded memory, no song-sized buffer.
- Stereo FFT powers are summed, preventing inter-channel phase cancellation.
  Portable radix-2 FFT for the lab; WaveCue can later reuse FFTW3. Probe accepts
  16–192 kHz mono/stereo; scanner fixes 22.05 kHz stereo for comparability.
- Six broad spectral bands (30–8,000 Hz), Hann analysis, ~93 ms FFT, 50% overlap.
- Positive spectral variation and level change proxy for attacks; rate and
  strength kept separate. Bass share, upper-frequency share and relative
  density are other features. These are proxies, not instrument separation.
- A fixed 1 dB histogram conditions frame statistics by the track's own 90th
  percentile, excluding frames 30 dB below it (and numerical silence).
  Uniform gain is not intended to determine energy. This approximation is not
  LUFS; adopt libebur128 only if independent evaluation supports its value.
- Initial weights 30% attack rate / 25% attack strength / 15% bass / 15%
  upper frequencies / 15% density. They are **untrained engineering guesses**.
- Percentile ranks for known tracks in the active set, averaged ties; all
  identical scores become .5. Unknown values are distinct. Slot costs are
  monotonic for Low/High and minimal at .5 for Medium. Default costs zero.
  Unknown cost .5 is a provisional neutral penalty, not an energy estimate.
  A future planner should explicitly handle missing data and honor locks,
  harmonic breaks, reserved tracks and absolute position targets in both
  beam and refinement phases.

## Calibrate with reference metadata, not external audio

AcousticBrainz's public download is CC0 and may supply mood-model probabilities
as noisy proxies (aggressive, relaxed, party). They do not define a universal
energy scale; record provenance, matching MusicBrainz recording IDs and the
exact proxy definition. Data: https://acousticbrainz.org/download and
https://acousticbrainz.org/data . For independent validation, MTG-Jamendo
energetic / relaxing tags and precomputed descriptors are another possible
reference; see https://github.com/MTG/mtg-jamendo-dataset#license .
Its metadata is subject to noncommercial conditions: do not incorporate its
data or derived production model without appropriate clearance. No reference
data is bundled or downloaded by this prototype.

Use authorized local recordings with exact reference matches, or reference
features compatible with the actual runtime extractor. Avoid inferring clip
audio from metadata. Do not conflate different mixes/masters or use reference
labels from an unmatched recording. Prepare a CSV containing:

    track,artist,genre,reference

`track` is the exact relative name from the scan. `reference` is an externally
derived 0…1 label (or binary positive/negative label); `artist` is a group to
keep recordings from the same artist out of both train and test, and `genre`
is a label used to compare songs within similar styles. This Python script is
for development machines only (no Python dependency in the Win32 engine):

    python calibrate.py energy.csv references.csv

It holds out 25% of artists, fits a nonnegative sum-one weight vector using
pairwise within-genre rankings, and reports held-out agreement against the
provisional baseline and density-only baseline. Minimum input checks are
40 matched tracks and 8 artists; target several hundred artists/tracks
across genres. Pair sampling is bounded and deterministic. Near matches in
reference labels are ignored. The smoke test uses fabricated numeric data;
it proves the calibration procedure operates, not musical validity.
Use a second independent test (artists, recordings and ideally source)
before adopting weights; report within-genre results and uncertainty.
No reference model has been fit yet.

## Build / verify offline

    cmake -S experiments/energy -B energy-build
    cmake --build energy-build --config Release
    ctest --test-dir energy-build -C Release --output-on-failure

Windows: add `-G "Visual Studio 17 2022" -A Win32` at configure.
Linux (without cmake): `g++ -std=c++17 -O3 test_probe.cpp -o energy_test`
from this directory. Run `energy_test --benchmark` for DSP-only timing.

Local diagnostics: deterministic numerical vectors, no music or playback.
Test silence/short clips, gain change, anti-phase stereo, silence padding,
onset contrast, mono and 48k, chunk independence, rank ties, unknown scores,
and slot preferences. Build & benchmark on the actual Windows 7 machine
before integrating. Prefer an analysis preference default OFF and a separate
versioned energy sidecar keyed by file size and modification time, leaving
existing cache entries intact. Measure on-target CPU, latency and playback
stability. When OFF there should be no probe instantiation or energy decode,
then verify that in the plugin's actual worker and all indexing paths.
