LRESULT OnWaveTogglePreview(HWND hwnd, UINT message, LPARAM lparam) {
    if(!NavigationForeground()) return 0;
    if(message!=WM_WAVE_TOGGLE_PREVIEW) {
        POINT screen{GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
        ClientToScreen(hwnd,&screen);
        if(!NavigationMouseAt(screen)) return 0;
    } else if(!navigateOutsideWaveCue && GetForegroundWindow()!=g_hwnd) {
        return 0;
    }
    SelectPlaylistItem();
    const auto action=MiddlePreviewAction();
    if(action==wavecue::PreviewToggleAction::Ignore) return 0;
    if(action==wavecue::PreviewToggleAction::Stop) {
        const auto cursor=CurrentCursor();
        const auto origin=previewOriginMs;
        StopPreview(); // cancels pending seeks and only the headphone stream
        navigation=wavecue::previewStoppedCursor(cursor,PlotDuration(),GetTickCount(),origin);
        g_status=L"PREVIEW : arrete.";
    } else {
        if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint)) {
            g_status=L"PREVIEW : choisissez un titre local et une sortie casque.";
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        const auto target=navigation.position;
        ResetWheel();
        ClearMarker();
        StopCataloguePreview();
        g_mode=ModePreview;
        previewFromNav=true;
        previewOriginMs=target;
        previewPlayer.start(g_selectedPath,previewEndpoint,target);
        g_status=L"PREVIEW";
    }
    InvalidateRect(hwnd,nullptr,FALSE);
    return 0;
}

LRESULT OnWaveMouseWheel(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if(!NavigationForeground() || g_dragging || g_delayDragging) return 0;
    if(message==WM_MOUSEWHEEL &&
       !NavigationMouseAt(POINT{GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)})) return 0;
    const DWORD wheelTime=message==WM_WAVE_HOVER_WHEEL?
        static_cast<DWORD>(lparam):GetTickCount();
    SelectPlaylistItem();
    if(g_mode!=ModePreview && g_mode!=ModeNone) return 0;
    const bool shifted=(wparam & MK_SHIFT)!=0;
    if(!g_wave && !shifted) return 0;
    wheelRemainder+=GET_WHEEL_DELTA_WPARAM(wparam);
    const int steps=(invertPreviewWheel?-1:1)*(wheelRemainder/WHEEL_DELTA);
    wheelRemainder%=WHEEL_DELTA;
    if(!steps) return 0;
    const bool startPreview=shifted && g_mode==ModeNone;
    if(startPreview) {
        if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint)) {
            g_status=L"PREVIEW : choisissez un titre local et une sortie casque.";
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        ClearMarker();
        StopCataloguePreview();
        g_mode=ModePreview;
        if(!g_wave) {
            // Audition immediately while the selected waveform is being built.
            previewPlayer.start(g_selectedPath,previewEndpoint,0);
            if(!SelectedLoading()) RequestLoad();
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
    }
    if(!NavigateSelected(steps,false,wheelTime) && startPreview) StopPreview();
    return 0;
}

LRESULT OnWaveTimer(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if(wparam==previewDisplayTimer) {
        if(previewDisplayActive) PollPreview(hwnd);
        return 0;
    }
    if(wparam==loopTimer) {
        KillTimer(hwnd,loopTimer);
        PollWinamp();
        return 0;
    }
    if(wparam==wheelTimer) {
        if(wheelTarget<0 || GetTickCount()-lastWheelTick<pendingSeekDelay) return 0;
        SelectPlaylistItem();
        if(wheelTarget<0) return 0;
        const auto target=wheelTarget;
        KillTimer(hwnd,wheelTimer);
        wheelTarget=-1;
        previewFromNav=false;
        if(g_mode==ModePreview && g_wave && !g_selectedPath.empty()) {
            previewPlayer.start(g_selectedPath,previewEndpoint,target);
            g_status=L"PREVIEW";
        }
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }
    if (wparam == TIMER_PLAYLIST_TOTAL) {
        TickPlaylistClock(hwnd);
        return 0;
    }
    if (wparam == TIMER_POLL) {
        if(threadMiddleDown && !NavigationForeground()) threadMiddleDown=false;
        const std::wstring selectedBefore = g_selectedPath;
        const auto oldPlayhead = g_playheadMs;
        if(!IsWindow(playlistWindow))
            playlistWindow=reinterpret_cast<HWND>(SendMessageW(g_winamp,WM_WA_IPC,1,260));
        SelectPlaylistItem();
        PollWinamp();
        UpdateCueGateStatus();
        if(!previewDisplayActive) PollPreview(hwnd);
        if(navigation.position>=0 && !CursorVisible()) {
            navigation={};
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        RefreshToolButtons();
        if (selectedBefore == g_selectedPath &&
            (oldPlayhead != g_playheadMs || SelectedLoading()))
            InvalidateRect(hwnd, &g_plot, FALSE);
        if (oldPlayhead != g_playheadMs)
            InvalidateRect(hwnd, &g_playingPlot, FALSE);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT OnWaveLeftDown(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (pt.x >= 22 && pt.x < 142 && pt.y >= 5 && pt.y < 39) {
        if(IsWindow(g_propertiesHwnd)) SendMessageW(g_propertiesHwnd,WM_CLOSE,0,0);
        else ShowPropertiesWindow();
        return 0;
    }
    SetFocus(hwnd);
    int button = ButtonUnder(pt);
    if (button) ActivateButton(button,(wparam & MK_SHIFT)!=0);
    else if (ClickBpmBadge(pt)) return 0;
    else if (g_mode == ModeSeek && PtInRect(&g_playingPlot, pt) &&
             g_playingWave && g_playingWave->duration_ms > 0) {
        const int width = std::max(1L, g_playingPlot.right - g_playingPlot.left - 20L);
        const int relX = std::clamp<int>(pt.x - g_playingPlot.left - 10, 0, width);
        const int64_t ms = static_cast<int64_t>(relX) *
            static_cast<int64_t>(g_playingWave->duration_ms) / width;
        g_mode = ModeNone;
        SeekPlayingTrack(ms);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    else if (InDelaySlider(pt)) {
        g_delayDragging = true;
        SetCapture(hwnd);
        SetDelayFromX(pt.x);
    } else ClickPlot(pt);
    return 0;
}

LRESULT OnWaveLeftUp(HWND hwnd, LPARAM lparam) {
    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (g_delayDragging) {
        SetDelayFromX(pt.x);
        g_delayDragging = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        SaveStreamDelay();
        return 0;
    }
    if (g_dragging) {
        if (GetCapture() == hwnd) ReleaseCapture();
        g_dragging = false;
        if (g_moved) {
            if (MoveMarker(MsAt(pt.x))) {
                CommitCues();
                g_status = L"Repere deplace et sauvegarde.";
            } else {
                g_cues = LoadCues(g_selectedPath);
                g_status = L"Limites IN/OUT incompatibles.";
            }
        } else if (g_marker != MarkerNone) {
            // Selecting an existing marker must never seek implicitly.
            g_status = L"Repere selectionne. Activez SEEK pour deplacer la lecture.";
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    return 0;
}

LRESULT OnWaveMouseMove(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (g_delayDragging && (wparam & MK_LBUTTON)) {
        SetDelayFromX(pt.x);
        return 0;
    }
    int hover = ButtonUnder(pt);
    if (hover != g_hover) {
        g_hover = hover;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (g_dragging && (wparam & MK_LBUTTON)) {
        if (abs(pt.x - g_down.x) > 3) g_moved = true;
    }
    return 0;
}

LRESULT OnWaveKeyDown(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    if (wparam == VK_ESCAPE) {
        holds.leave(g_playingPath);
        loopRun.hold=false;
        ResetWheel();
        if(g_mode==ModePreview) {StopPreview(true);g_status=L"PREVIEW : arrete.";}
        g_mode = ModeNone;
        ClearMarker();
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (wparam == VK_DELETE) {
        if(g_mode==ModePreview) {
            if(!(lparam & (1L<<30))) ActivateButton(BUTTON_DELETE);
            return 0;
        }
        ResetWheel();
        if (g_marker != MarkerNone) RemoveMarker();
        else {
            g_mode = ModeDelete;
            g_status = L"Mode suppression : cliquez sur un repere, sans seek.";
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return 0;
}
