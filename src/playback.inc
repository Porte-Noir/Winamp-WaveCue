void LoadPlayingTrack(const std::wstring& playPath) {
    if(g_mode==ModeSeek) g_mode=ModeNone;
    g_playingPath = playPath;
    g_playbackCues = LoadCues(playPath);
    ResetPlayingWave();
    g_playingMetaKey=-2; g_playingMetaBpm=-2; g_playingEnergy.reset();
    // Reuse cache first, then optionally decode the playing track when
    // Auto Load is enabled. Playback and IN/OUT are unaffected.
    if (!playPath.empty()) {
        if (_wcsicmp(playPath.c_str(), g_selectedPath.c_str()) == 0 && g_wave) {
            g_playingWave = g_wave;
            g_playingMetaKey=g_wave->harmonicKey;
            g_playingMetaBpm=g_wave->bpm;
        } else {
            FileStamp stamp{};
            if (ReadFileStamp(playPath, stamp)) {
                Task cacheTask{playPath, stamp, g_playGeneration.load(), true};
                ReadTrackMetadata(cacheTask,g_playingMetaKey,g_playingMetaBpm);
                g_playingWave = LoadCache(cacheTask);
                if(!g_playingWave)ReadEnergy(cacheTask,g_playingEnergy,&g_playingK1,false,&g_playingV4);
            }
        }
    }
    if (g_hwnd) {
        RefreshButtonLayout();
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
    if (g_autoAnalyzeSelection && !playPath.empty()) {
        FileStamp stamp{};
        if (ReadFileStamp(playPath, stamp)) {
            Task probe{playPath, stamp};
            ApplyAnalysisChoices(probe);
            if (!g_playingWave || !AnalysisComplete(*g_playingWave, probe))
                RequestPlayingLoad();
        }
    }
    g_skipSent = false;
    // The first notification may arrive before the decoder is ready or while
    // playback is still stopped/paused. Keep IN pending until it can be applied.
    g_startPending = !playPath.empty();
}

ULONGLONG UpdatePlaybackHistory(const std::wstring& playPath, bool active, int64_t observedMs) {
    // Bounded wall-clock history; supports live delay changes, pauses, seeks
    // and boundaries between different playlist tracks.
    const ULONGLONG stamp = GetTickCount64();
    if (active && observedMs >= 0 && !playPath.empty() &&
        (g_recentPlayback.empty() || stamp - g_recentPlayback.back().tick >= 70))
        g_recentPlayback.push_back({stamp, playPath, observedMs});
    while (!g_recentPlayback.empty() && stamp - g_recentPlayback.front().tick > 65000)
        g_recentPlayback.pop_front();
    UpdateDelayedPlayhead();
    return stamp;
}

void PollWinamp() {
    if (loopSeeking || g_manualStarting || !g_winamp || !IsWindow(g_winamp)) return;
    const int playing = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETLISTPOS));
    const std::wstring playPath = playing >= 0 ? PlaylistPath(playing) : L"";
    const int state = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_ISPLAYING));
    if(state==1 && g_turboActive.load()) RequestTurboStop(true);
    const bool active = state == 1 || state == 3;
    // The playlist position can change when items are reordered while the SAME
    // audio file continues playing. A new index is not a new playback event.
    const bool fileChanged = _wcsicmp(g_playingPath.c_str(), playPath.c_str()) != 0;
    const int64_t observedMs = active
        ? static_cast<int64_t>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETOUTPUTTIME)) : -1;
    if(fileChanged || !active || (g_wasStopped && state==1)) {
        // Stop ends a pass even when Winamp keeps the same playlist row.
        if(holds.transportChanged(g_playingPath,fileChanged,state==0) && g_hwnd)
            InvalidateRect(g_hwnd,nullptr,FALSE);
        loopRun={};
    }
    bool positioning=false;
    g_playingIndex = playing; // Always keep the current index for Seek.
    if (fileChanged) {
        LoadPlayingTrack(playPath);
    } else if (g_wasStopped && state == 1 && !playPath.empty()) {
        // Restarting the same track after Stop is a fresh playback event.
        g_startPending = true;
        g_skipSent = false;
    }
    if (!ResolvePlaybackStart(playPath, state, observedMs, positioning)) return;
    g_wasStopped = (state == 0);
    g_playheadMs = observedMs;
    const auto stamp = UpdatePlaybackHistory(playPath, active, observedMs);
    if(positioning) { loopRun.previous=-1; return; }
    ApplyPlaybackLinksAndOut(playPath, state, observedMs, stamp, active);
}
