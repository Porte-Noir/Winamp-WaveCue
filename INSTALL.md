# Installing WaveCue + Set Planner

## Install or update

1. Download the RC3 **win32.zip** from [WaveCue releases](https://github.com/Porte-Noir/Winamp-WaveCue/releases).
2. Exit Winamp completely.
3. Extract **gen_wavecue.dll** from the archive into your Winamp **Plugins** folder (commonly C:\Program Files (x86)\Winamp\Plugins\). Replace the previous WaveCue DLL if updating.
4. Restart classic **32-bit Winamp 5.x**.
5. Open **Options > Preferences > Plug-ins > General Purpose** to find WaveCue. Open its preferences to access Set Planner.

Set Planner is integrated into the WaveCue DLL. It does not require a second program.

## First use

For energy analysis, enable **Energy** in WaveCue preferences under **Analysis**. Use **Index Folder** to populate the local catalogue. Keep a playlist backup before using Live. Switching modes discards the current plan, and confirmed Live export removes playlist entries before the playing track. See SET_PLANNER_LIVE.md in the Win32 ZIP.

## Uninstall

1. Close Winamp.
2. Remove **gen_wavecue.dll** from Winamp's Plugins folder.
3. Optional: to erase saved cue points and analysis cache, remove **%APPDATA%\Winamp_WaveCue**. This permanently removes WaveCue's saved local data.

## Troubleshooting

Ensure your Winamp version is 32-bit, and verify the plugin appears under General Purpose plugins after restart. Media Foundation and other Windows components affect format support. Compare the ZIP's SHA-256 digest with SHA256SUMS.txt in Releases. The binary archive includes BUILD-INFO.txt and DLL-SHA256SUMS.txt so you can inspect the actual signing status and verify the DLL. A checksum is an integrity check, not a publisher signature. Report unexpected antivirus alerts; avoid disabling antivirus protections.
