# Early Cue-In maintenance guide

Baseline on 2026-12-24 — WaveCue experimental build 318, commit
`0ece2ce9bd1641c32af3717b0e1324e7abe5b046`. This guide describes the
32-bit Winamp plug-in. The owner reported smooth manual starts on that build.
The host versions below are test targets. Record results per installation.

## Inspect a system

Enable WaveCue Auto and **General Preferences → Early Cue-In (DirectSound)**.
General shows the installed count. **Technical → Early Cue-In Diagnostics**
shows the output interface and five native input modules. The display updates
on the UI thread about once per second while either page is open. It reads
installation state and the selected output. It never opens a file for testing,
loads an absent DLL or creates a listening history.

| Display | Interpretation and next check |
| --- | --- |
| v16 / v17 | Decimal output interface number. Record the DLL file version separately. |
| Active | DirectSound selected, automation enabled, at least one decoder attached. |
| Attached | WaveCue installed its Play callback. Verify actual seeking by ear. |
| Not loaded | DLL absent from the process. Check the Winamp input list and retry after opening a local file. |
| Not attached | DLL loaded. Wait for the next installation attempt, then inspect InstallDecoderCueHook if persistent. |
| Inactive | Loaded while master automation or the output path is unavailable. |
| Not selected | Another output is selected, even if DirectSound remains resident. |
| Waiting for Winamp / Waiting for output | Selection or module initialization is pending. |
| Unavailable | Inspect InstallCueOutputGate validation. Retry after a restart. |
| Disabled | Enable the option in General Preferences. |

An attached module can remain pinned after an output change. A different
decoder may handle the same extension. Restart Winamp after replacing DLLs.
For a bug report, include the Technical panel and test record below. Omit
personal paths and track names.

## Source map and invariants

Start in [gen_wavecue.cpp](../src/gen_wavecue.cpp). Search by symbol, as line
numbers change. The display rules live in [early_diagnostics.hpp](../src/early_diagnostics.hpp).

1. UpdateCueGateStatus retries initialization. InstallCueOutputGate checks
   IPC_GETOUTPUTPLUGIN (625), out_ds.dll, winampGetOutModule and the owner
   of the output table and callbacks. Some versions delegate to in_wm.dll.
   Preserve module ownership, page checks, pinning, atomic callback swaps,
   rollback and RemoveCueOutputGate. Avoid hard-coded executable addresses.
2. InstallDecoderCueHook checks winampGetInModule2 and the input table.
   In Win32, Play and SetOutputTime are at byte offsets 56 and 84. Output
   Open and Flush are at 36 and 68. Keep the static assertions. Re-derive
   all layouts from the matching SDK before any port to another architecture.
3. CueDecoderPlay matches a local filename on the UI thread. An unexpired
   manual target from StartAtPosition wins over saved Auto IN, including
   zero. SWITCH and SEEK from stop use this path. Live SEEK, LINK jumps
   and headphone preview have separate paths. Keep their timing independent.
4. g_earlyRequest packs decoder index plus one in the high 32 bits and
   target milliseconds in the low 32 bits. CueOutputOpen consumes it once,
   opens the real output and requests a seek before returning. The decoder
   may defer the seek. CueOutputWrite silences initial PCM in a copy until
   Flush, bounded by five seconds of PCM bytes. Preserve unsigned 8-bit
   silence, the 8192-byte block limit and the original write return value.
   Keep UI work, allocation, logging and file access out of audio callbacks.
5. CueOutputFlush releases the gate. Only an exact target match confirms
   the seek. CueOutputClose clears pending audio state. PollWinamp uses
   manualStartAction in navigation.hpp to avoid a second manual seek.
   Pending manual confirmations get up to 350 ms after playback is ready.
   The standard Winamp seek remains the fallback. Preserve the separate
   automatic IN handling and test both paths after changes.

## SDK references

The following source snapshot provides a reference for the interfaces.
Check the actual installed modules when targeting another release.

- [OUT.H](https://github.com/alexfreud/winamp/blob/0954e03b3acbc11b6c90298598db6b6469568d72/Src/Winamp/OUT.H)
  defines 0x10 and 0x11. The latter uses a Unicode description.
- [IN2.H](https://github.com/alexfreud/winamp/blob/0954e03b3acbc11b6c90298598db6b6469568d72/Src/Winamp/IN2.H)
  defines 0x100 and 0x101. Check filename Unicode flag 0x0F000000
  separately from the Init return flag 0xF0000000.
- [DirectSound entry point](https://github.com/alexfreud/winamp/blob/0954e03b3acbc11b6c90298598db6b6469568d72/Src/Plugins/Output/out_ds/wa2.cpp)
  shows the optional GetDS delegation.

| Format | DLL | Seek mechanism in reference source |
| --- | --- | --- |
| FLAC | in_flac.dll | Queued APC on the playback thread |
| MP3 | in_mp3.dll | seek_needed flag on the decode thread |
| OGG / OGA | in_vorbis.dll | seek_to request and Flush on success |
| M4A | in_mp4.dll | m_needseek and seekEvent |
| AIFF / AIF / AIFC | in_wave.dll | Queued APC on the audio thread |

To add a decoder, verify its behavior when asked to seek inside output Open.
Update g_cueDecoders, extension matching (including the index-specific AIFC
case), installation and removal template calls together. Check panel height
before adding a sixth row. Keep unsupported modules on the ordinary path.

## Regression checklist

Run tests/test_core.cpp with C++17 and the Windows x86 workflow. The portable
tests cover display rules and seek decisions. Actual callbacks and audio need
a Windows host. Start with Winamp 5.666, 5.8 and 5.9.2, then 5.9 and earlier
builds as available. Test Windows 7 SP1 where supported.

- [ ] For each format, use a local file with an unmistakable opening. Set
      IN at 20 s, then check cold start and automatic next track.
- [ ] SWITCH at 40 s and SEEK from stop at 30 s. Listen for leaked intro,
      duplicate jumps and extended silence. Repeat at zero with IN saved.
- [ ] Check live SEEK, LOOP, JUMP, SET OUT fades and isolated preview.
- [ ] Toggle master Auto and Early Cue-In independently. Switch output
      away and back while stopped. Reopen Technical and check the count.
- [ ] Check a missing decoder, a filename containing accents and a restart.
      Confirm ordinary playback remains usable when early start is unavailable.

Append one row per actual test. Keep failures and the fixing commit together.

| Date | WaveCue SHA | OS / Winamp build | out_ds version / ABI | Input DLL / version | Test and audible result | Follow-up |
| --- | --- | --- | --- | --- | --- | --- |
