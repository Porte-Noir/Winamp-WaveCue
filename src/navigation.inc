// Called on the WaveCue window thread only.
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
        g_cues.auto_apply=true;
        if(!g_selectedPath.empty() && EqualPaths(g_selectedPath,g_playingPath)) {
            // Editing behind the playhead must not immediately skip the live track.
            auto position=g_playheadMs;
            if(g_winamp && g_cues.end_ms>=0) {
                const auto now=SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETOUTPUTTIME);
                if(now>=0) position=now;
            }
            g_skipSent=g_cues.end_ms>=0 && position>=g_cues.end_ms;
        }
        CommitCues();
        g_status=L"Repere sauvegarde : "+TimeLabel(ms);
    } else g_status=L"Repere invalide ou trop proche d'un autre cue.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool PlaceLoop(bool start, int64_t ms) {
    if(!g_wave || g_dragging || g_selectedPath.empty()) return false;
    const bool ok=wavecue::set_link(g_cues,start,ms,PlotDuration());
    if(ok) {
        ClearMarker();
        CommitCues();
        g_status=std::wstring(start?L"LINK IN  ":L"LINK OUT  ")+TimeLabel(ms);
    } else g_status=L"LINK : position invalide.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool ToggleAutoLoop() {
    const bool ok=g_cues.has_link() && !g_selectedPath.empty() && !g_dragging;
    if(ok) {
        g_cues.auto_loop=!g_cues.auto_loop;
        CommitCues();
        g_status=g_cues.auto_loop?(g_cues.jumps()?L"AUTO JUMP":L"AUTO LOOP"):L"AUTO LINK : desactive.";
    } else g_status=L"Placez LINK IN et LINK OUT.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
}

bool ToggleLoopHold() {
    if(g_dragging) return false;
    const bool ok=holds.toggle(g_selectedPath,g_cues);
    if(!ok) g_status=L"Placez LINK IN et LINK OUT.";
    else g_status=holds.armed(g_selectedPath)?L"HOLD : arme.":L"HOLD : desactive.";
    InvalidateRect(g_hwnd,nullptr,FALSE);
    return ok;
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
        if(op==api::PreviewStop) {StopCataloguePreview();StopPreview(true);} else ResetWheel();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return 1;
    }
    if(op==api::PreviewVolume) {
        if(value<0 || value>100) return 0;
        previewPlayer.volume=int(value);
        return 1;
    }
    if(g_dragging) return 0;
    SelectPlaylistItem(); // discard stale cursor even between polling ticks
    if(op==api::SelectedRow) return g_selectedIndex+1;
    if(op==api::ToggleLoopHold) return ToggleLoopHold();
    if(g_selectedIndex<0 || !g_wave || g_selectedPath.empty()) return 0;
    switch(op) {
    case api::LoopIn: case api::LoopOut: return PlaceLoop(op==api::LoopIn,CurrentCursor().cue);
    case api::ToggleAutoLoop: return ToggleAutoLoop();
    case api::CursorMs: return LRESULT(CurrentCursor().cue+1);
    case api::Navigate: return value>=-127 && value<=127 && NavigateSelected(int(value),true);
    case api::SetIn: case api::SetOut: return PlaceCursorCue(op==api::SetIn,CurrentCursor().cue);
    case api::PreviewStart: {
        if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint) ||
           (g_mode!=ModeNone && g_mode!=ModePreview)) return 0;
        const auto cursor=CurrentCursor();
        const auto target=cursor.pending>=0?cursor.pending:(cursor.cue>=0?cursor.cue:0);
        previewOriginMs=-1; // Explicit API start takes over the session.
        ResetWheel();
        ClearMarker();
        StopCataloguePreview();
        g_mode=ModePreview;
        previewPlayer.start(g_selectedPath,previewEndpoint,target);
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return 1;
    }
    default: return 0;
    }
}
