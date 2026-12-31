// Return false while a decoder seek is pending. Do not advance the clock or fire OUT then.
bool ResolvePlaybackStart(const std::wstring& playPath, int state, int64_t observedMs, bool& positioning) {
    // One-time SWITCH or stopped SEEK position takes precedence over automatic IN.
    if (g_switchPendingMs >= 0) {
        if (GetTickCount64() > g_switchPendingUntil) {
            g_switchPendingMs = -1;
            g_switchPendingPath.clear();
        } else if (state == 1 && observedMs >= 0 &&
                   _wcsicmp(playPath.c_str(), g_switchPendingPath.c_str()) == 0) {
            positioning=true;
            const int64_t targetMs = g_switchPendingMs;
            const auto now=GetTickCount64();
            if(!g_manualReadyTick) g_manualReadyTick=now;
            const bool same=g_cueHookLive.load() && g_cueHookAuto.load() &&
                _wcsicmp(playPath.c_str(),g_earlyCuePath.c_str())==0;
            const bool pending=g_earlyRequest.load()!=0 || g_earlyExpectedFlush.load()==targetMs;
            const auto action=wavecue::manualStartAction(targetMs,same,g_earlyConfirmed.load(),
                                                         pending,now-g_manualReadyTick);
            g_startPending=false;
            if(action==wavecue::StartAction::AwaitDecoder) {
                g_wasStopped=false;
                loopRun.previous=-1;
                return false;
            }
            g_switchPendingMs=-1;
            g_switchPendingPath.clear();
            if(action==wavecue::StartAction::Seek) {
                if(same) g_earlyRequest.store(0);
                SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(targetMs),IPC_JUMPTOTIME);
            }
            // Prevent an immediate OUT skip when entering beyond an OUT cue.
            g_skipSent = g_playbackCues.end_ms >= 0 &&
                         targetMs >= g_playbackCues.end_ms;
        }
    }
    if (g_startPending && state == 1 && observedMs >= 0) {
        g_startPending = false;
        // Never jump backwards if the plug-in was opened mid-track, or if the
        // current playlist entry merely moved to another position.
        if (g_masterAuto && observedMs <= 2000 && g_playbackCues.auto_apply &&
            g_playbackCues.start_ms > 0) {
            const bool alreadyConfirmed = g_earlyInEnabled &&
                g_earlyConfirmed.load() == g_playbackCues.start_ms &&
                _wcsicmp(playPath.c_str(), g_earlyCuePath.c_str()) == 0;
            positioning=true;
            if (!alreadyConfirmed)
                SendMessageW(g_winamp, WM_WA_IPC,
                             static_cast<WPARAM>(g_playbackCues.start_ms), IPC_JUMPTOTIME);
        }
    }
    return true;
}

void ApplyPlaybackLinksAndOut(const std::wstring& playPath, int state, int64_t observedMs, ULONGLONG stamp, bool active) {
    if(loopModule && state==1 && observedMs>=0 && !g_skipSent) {
        loopRun.hold=holds.armed(playPath);
        if(loopRun.awaitingSeek(g_playbackCues,observedMs,stamp)) return;
        if(loopRun.observe(g_playbackCues,g_masterAuto,observedMs)) {
            loopSeeking=true;
            const auto result=SendMessageW(g_winamp,WM_WA_IPC,
                static_cast<WPARAM>(g_playbackCues.link_out),IPC_JUMPTOTIME);
            loopSeeking=false;
            if(result==0) {
                if(loopRun.hold) holds.fired(playPath);
                // Only a backward seek must wait for a timestamp below LINK IN.
                if(g_playbackCues.has_loop()) loopRun.seekDeadline=GetTickCount64()+1000;
                if(g_hwnd) SetTimer(g_hwnd,loopTimer,15,nullptr);
                return;
            }
            loopRun.hold=false;
            g_status=L"LINK : Winamp a refuse le saut.";
            if(g_hwnd) InvalidateRect(g_hwnd,nullptr,FALSE);
        }
        // Wake near LINK IN without permanently increasing the 170 ms polling rate.
        const auto left=g_playbackCues.link_in-observedMs;
        if(g_hwnd && left>0 && left<=220 && loopRun.enabled(g_playbackCues,g_masterAuto))
            SetTimer(g_hwnd,loopTimer,static_cast<UINT>(left),nullptr);
    }
    if (g_masterAuto && g_playbackCues.auto_apply && state == 1 && g_playbackCues.end_ms >= 0 && !g_skipSent &&
        g_playheadMs >= g_playbackCues.end_ms) {
        g_skipSent = true;
        PostMessageW(g_winamp, WM_COMMAND, WINAMP_BUTTON5, 0);
    }
    if (!active) g_skipSent = false;
}
