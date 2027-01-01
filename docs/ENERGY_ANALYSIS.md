# Energy analysis — V3, K1 and V4

WaveCue Energy V4 — Porte-Noir led the design, listening tests and perceptual calibration. Poe (OpenAI’s ChatGPT) assisted with analysis, simulations and implementation.

## Purpose and workflow

Energy is a subjective DJ preparation aid. WaveCue calculates a continuous ordinal score locally from decoded audio. The waveform and catalogue lights use fixed thresholds; the planner ranks known scores among its active tracks, so a quiet set can still contain its own Low, Medium and High tracks. Unknown scores remain unclassified. A manual planner target belongs to a numbered position and does not rewrite the audio score. BPM and harmonic key remain separate transition criteria.

## Current profiles and storage

Technical selects V3 (raw), K1 (default, rhythmic promotions) or V4
(density/impact correction and bounded promotions). The selected profile
only controls the displayed score: each enabled energy analysis calculates
and stores all three profiles from a single audio pass. Index Folder and
Turbo both require a complete, compatible V3/K1/V4 record even when V3 or K1
is selected. Switching profiles reuses that record and needs no new scan.
Older incomplete or stale records are selectively backfilled; complete
records, valid Key/BPM and cues are preserved. Unusable signals with a
completed analysis remain unclassified across all profiles. All three use the
same five catalogue tiers. The lower boundaries of Low, Medium, High and Full On
are 9.727, 10.044, 11.070 and 11.750. Unknown is unlit. See energy_lamps.hpp.
The planner uses relative thirds (33/34/33), blending a promotion 90% of
the way to its threshold before ranking. Manual BPM changes affect tempo
transitions. The impact detector works directly from audio.

All decoders finalize energy in FinishDecodedWave. Keep the V3 descriptor
order aligned with hybrid.hpp. SQLite stores the base score and K1 status in
tracks and joins the optional variant from energy4_v1. Keep compatibility
with legacy file records and version the cache when score semantics change.

## V3 implementation and historical RC3 thresholds

- `src/energy_probe.hpp`: five descriptors (attack rate, attack strength, bass share, upper-band share, density), stereo analysis at 22,050 Hz.
- `src/hybrid.hpp`: ten additional descriptors from stereo PCM at 20 kHz, FFT windows of 1,024 samples with a 400-sample hop. The retained V3 score is a fixed weighted sum of 15 inputs, obtained from a 40/60 blend of the V1 and V2 pairwise models. Coefficients and input ordering are defined in this header. No direct BPM multiplier.
- `src/energy_stream.hpp`: streaming resampling and accumulation, using the decoded audio path.
- `src/energy_cache.inc`: separate .wfc.energy record with file size, modification stamp, model version, validity and raw score. Atomic replacement; stale, corrupt or non-finite records are rejected. Update the model/cache version if score semantics change.
- `src/energy_lamps.hpp`: fixed thresholds 10.144690088308888 and 11.074640113862625 (tertiles of the 200-track calibration pool); unavailable = 0, Low = 1, Medium = 2, High = 3. RC3 uses blue (#0040FF), green (#00FF00) and magenta (#FE01F1) respectively for Low, Medium and High. Unavailable scores retain the unlit lens.
- `src/set_planner.inc`, `src/planner_search.hpp`: relative tiers and position targets; protected transitions, locks and harmonic constraints remain part of the objective. Smooth minimizes direct jumps between opposite energy extremes, using a measured Medium as a bridge whenever possible. A matched explicit target authorizes the arrival, and unknowns cannot hide a jump. If constraints or the available tracks make a jump unavoidable, the best complete order is kept and may be exported normally.
- `src/wave_library.inc`: fixed-tier catalogue filter and revision-aware refresh.

## Calibration and limits

The creator compared pairs according to perceived intensity. The development pool contains 200 tracks from two local collections; 520 questionnaire rows include repeats, ties and passes. There are 490 decisive non-repeated judgments after selection, including one corrected response. At the fixed V3 weights, 377 agree (76.9%), including 126/131 opposite-tier pairs, 163/213 adjacent-tier pairs and 88/146 same-tier pairs. A 40-track reserved subset contributes 70/94 agreements, but was consulted repeatedly during research; an untouched evaluation is still needed. The comparisons identify inversions, not absolute rating errors.

Chosic reference screenshots covered 23 tracks. Excluding two uncertain versions, 20 decisive pairs could be compared: 9 agreements for both, 4 for Chosic alone, 6 disagreements for both, 1 Chosic tie with a V3 disagreement. The sample targets known weak cases, so it is not representative. SoundStat was also investigated with limited matching and network/runtime issues. WaveCue does not depend on either service.

Adaptive high-band suppression conditioned on attacks was tested at four strengths:

| Strength | Agreements / 490 | Opposite-tier inversions |
| --- | ---: | ---: |
| None (V3) | 377 | 5/131 |
| 25% | 376 | 5/128 |
| 50% | 377 | 5/128 |
| 100% | 375 | 7/127 |

All four resulted in 70/94 on the reserved subset. V3 is retained. Further research should evaluate genuinely complementary rhythmic measurements on unseen tracks, preserve a baseline, and measure both overall accuracy and extreme inversions. The 12-track bench measured 8.17 s for the initial prototype and 1.26 s for the optimized FFT bench, not a verified end-to-end plugin latency. The target is under three seconds per track on the user's hardware; measure cold and warm cache performance.

## RC3 listening study

A second questionnaire paired 162 selected tracks with each other and with older reference tracks. The DJ completed 300 comparisons. Nine ties were set aside. Two answers changed after listening again. The following counts use those revisions.

| Comparison group | V3 agreements | Decisions |
| --- | ---: | ---: |
| Calibration | 166 | 233 |
| Reserved, within the new selection | 34 | 43 |
| Reserved, against reference tracks | 13 | 15 |
| Total | 213 | 291 |

Across the 291 decisions, V3 agreed on 49 of 51 pairs spanning Low and High, 107 of 141 across adjacent tiers and 57 of 99 within one tier. These groups use the fixed thresholds above. Several comparisons share tracks and all reflect one DJ's preferences.

A separate research scanner measured seven additional features in each of four frequency bands across 826 files. On the 58 decisive reserved comparisons, the rhythm/timbre model that favored the stronger dimension matched 45 choices, the lighter blend matched 48 and V3 matched 47. A one-choice lead for the lighter blend gives little evidence of a reliable improvement. RC3 keeps V3. The extra 28 measurements remain outside the plug-in.

## Tests and maintenance

Portable focused tests are in tests/energy_integration.cpp (stream and target priorities), tests/energy_cache.cpp (cache validity), tests/energy_lamps.cpp (thresholds), and tests/smooth.cpp (constraints and target exceptions). Run them with assertions enabled. Build Win32 with the usual Windows workflow. Preserve the single-DLL installation, optional analysis, existing cues, and playback responsiveness. Test MP3, FLAC, M4A, OGG, AIFF, unusual Unicode names, decode errors, and large catalogue indexing. Do not infer energy when analysis was unavailable.

The creator's raw questionnaire, track metadata, external screenshots and research archive are retained privately. They are not part of the public GPL source package. No claim of priority over other open-source music analysis projects is made.

## Unusually high or low energy

A yellow warning triangle appears beside High or Low in the Energy column.
With at least eight measured active tracks, the planner flags scores whose
distance from the median exceeds the larger of 1.4 raw V3 units and
3.5 × 1.4826 × median absolute deviation. These are provisional tuning choices.
One pass removes flagged values from the reference distribution before
computing the usual tie-aware thirds. Flagged tracks retain the corresponding
outer tier for sorting and Smooth. Unmeasured tracks and reserve entries stay
outside the calculation. The stored scores and waveform lights are unchanged.

### Chill promotion calibration (follow-up)

The K1 minimum eligible V3 score is 9.250 (previously 9.400); the Chill/Low boundary remains 9.727. Existing slow-run and sustained-impact requirements still apply. V4 keeps the 75% density/impact correction and its one-tier bound, but a proven K1 Chill-to-Low promotion survives a V4 correction that would otherwise return the track to Chill. In this case the adjusted score is floored at the minimum eligibility score if necessary and the ordinary promotion is retained. V3 mode keeps its original unpromoted score.

Replay of 989 filename/duration-deduplicated experimental scan entries: K1 adds 20 Chill-to-Low promotions, including two tracks from the 55-track Chill sample. With preservation, V4 adds 28 compared with the prior V4. No previously available decisive pairwise comparison changes correctness. These are simulations from exported measurements and not independently labeled results for all 989 entries. The two newly provided recordings, The Umlauts — Another Fact and Daft Punk — Get Lucky, were also verified with the actual analysis code and a 16-bit PCM FFmpeg decode: both now reach Low in K1 and V4, with their original V3 scores preserved.

Cache compatibility: old negative K1 results in [9.250, 9.400) and existing unpromoted V4 results in that band are selectively queued for analysis when needed. Positive cached K1 promotions can protect existing V4 records immediately. The SQLite V4 promotion integer uses bit 2 for the updated decision policy; the file-cache V4 version is 0x57450476. Only raw scores in the newly eligible band need the new direct-K1 record version (0x57450404). Other cached analyses, metadata, tempo choices and cues remain valid. With Analyze energy enabled, run Index Folder or Turbo to backfill pending records.
