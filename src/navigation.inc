// Called on the WaveCue window thread only. No system-wide input hooks.
bool CursorVisible() {
    return navigation.active(GetTickCount(),cursorTimeout);
}

bool NavigateSelected(int steps, bool jog, DWORD wheelTime=0) {
    if(!steps || !g_wave || PlotDuration()<=0 || g_dragging ||
       (g_mode!=ModeNone && g_mode!=ModePreview)) return false;
    const bool listen=g_mode==ModePreview;
    const auto cursor=CurrentCursor();
    auto origin=listen?cursor.cue:-1;
    if(listen && wheelTarget<0) {
        if(origin<0) origin=cursor.pending;
        if(origin>=0) navigation.position=origin;
    }
    if(origin<0) origin=0;
    if(listen && !SetTimer(g_hwnd,wheelTimer,wheelTiming.seek,nullptr)) return false;
    const auto now=GetTickCount();
    if(jog!=lastJog) navigation.direction=0;
    lastJog=jog;
    navigation.move(steps,jog?now:wheelTime,origin,PlotDuration(),(jog || accelerateWheel)?0:wheelSteps[wheelIndex],
                    minStep,maxStep,jog?rampMs:mouseRampMs,cursorTimeout,!jog,
                    wheelTiming,mouseRapidStep);
    if(listen) {
        wheelTarget=navigation.position;
        lastWheelTick=now;
        pendingSeekDelay=wheelTiming.seek;
    }
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return true;
}

bool PlaceCursorCue(bool start, int64_t ms) {
    if(ms<0 || !g_wave || g_dragging) return false;
    const bool ok=start?wavecue::set_start(g_cues,ms,PlotDuration()):
                        wavecue::set_end(g_cues,ms,PlotDuration());
    if(ok) {
        ClearMarker();
        CommitCues();
        g_status=L"Repere sauvegarde : "+TimeLabel(ms);
    } else g_status=L"Repere invalide ou trop proche d'un autre cue.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool PlaceLoop(bool start, int64_t ms) {
    if(!g_wave || g_dragging || g_selectedPath.empty()) return false;
    const bool ok=wavecue::set_loop(g_cues,start,ms,PlotDuration());
    if(ok) {
        ClearMarker();
        CommitCues();
        g_status=std::wstring(start?L"LOOP IN  ":L"LOOP OUT  ")+TimeLabel(ms);
    } else g_status=L"LOOP : placez IN avant OUT.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool ToggleAutoLoop() {
    const bool ok=g_cues.has_loop() && !g_selectedPath.empty() && !g_dragging;
    if(ok) {
        g_cues.auto_loop=!g_cues.auto_loop;
        CommitCues();
        g_status=g_cues.auto_loop?L"AUTO LOOP : une repetition.":L"AUTO LOOP : desactive.";
    } else g_status=L"Placez LOOP IN et LOOP OUT.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool ToggleLoopHold() {
    // Always allow release, even while browsing a different selection.
    if(loopRun.hold) {
        loopRun.hold=false;
        g_status=L"HOLD : desactive.";
    } else if(!g_masterAuto || g_playheadMs<0 || !EqualPaths(g_selectedPath,g_playingPath) ||
              !g_playbackCues.has_loop() || (g_playbackCues.auto_apply &&
              g_playbackCues.end_ms>=0 && g_playbackCues.end_ms<g_playbackCues.loop_out)) {
        g_status=L"HOLD : verifiez AUTO global, titre en lecture et limites OUT.";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return false;
    } else {
        loopRun.hold=true;
        g_status=L"HOLD : repetition continue au prochain passage.";
    }
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return true;
}

LRESULT ControlRequest(WPARAM op, LPARAM value) {
    namespace api=wavecue::control;
    if(!controlEnabled || !g_hwnd || !IsWindow(g_winamp)) return 0;
    if(op==api::Version) return 1;
    if(op==api::PlayingRow) return 1+SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTPOS);
    if(op==api::PlaylistSize) return SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH);
    if(op>=api::Previous && op<=api::Next)
        return PostMessageW(g_winamp,WM_COMMAND,40044+(op-api::Previous),0)!=FALSE;
    if(op==api::PreviewStop || op==api::CancelCursor) {
        if(op==api::PreviewStop || probePreview.active()) StopPreview(); else ResetWheel();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return 1;
    }
    if(op==api::PreviewVolume) {
        if(value<0 || value>100) return 0;
        previewPlayer.volume=int(value);
        return 1;
    }
    if(!loopModule && op>=api::LoopIn && op<=api::ToggleAutoLoop) return 0;
    if(op==api::ToggleLoopHold && loopRun.hold) return ToggleLoopHold();
    if(g_dragging) return 0;
    SelectPlaylistItem(); // discard stale cursor even between polling ticks
    if(op==api::SelectedRow) return g_selectedIndex+1;
    if(g_selectedIndex<0 || !g_wave || g_selectedPath.empty()) return 0;
    if(probePreview.active() && (op==api::Navigate || op==api::PreviewStart)) return 0;
    switch(op) {
    case api::LoopIn: case api::LoopOut: return PlaceLoop(op==api::LoopIn,CurrentCursor().cue);
    case api::ToggleAutoLoop: return ToggleAutoLoop();
    case api::ToggleLoopHold: return ToggleLoopHold();
    case api::CursorMs: return LRESULT(CurrentCursor().cue+1);
    case api::Navigate: return value>=-127 && value<=127 && NavigateSelected(int(value),true);
    case api::SetIn: case api::SetOut: return PlaceCursorCue(op==api::SetIn,CurrentCursor().cue);
    case api::PreviewStart: {
        if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint) ||
           (g_mode!=ModeNone && g_mode!=ModePreview)) return 0;
        const auto cursor=CurrentCursor();
        const auto target=cursor.pending>=0?cursor.pending:(cursor.cue>=0?cursor.cue:0);
        ResetWheel();
        ClearMarker();
        g_mode=ModePreview;
        previewPlayer.start(g_selectedPath,previewEndpoint,target);
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return 1;
    }
    default: return 0;
    }
}
