void ClearMarker() { g_marker = MarkerNone; g_markerIndex = -1; }

bool MarkAtX(int x) {
    ClearMarker();
    if (!g_wave) return false;
    int bestDistance = 9;
    auto inspect = [&](int64_t ms, Marker marker, int index) {
        if (ms < 0) return;
        int distance = abs(x - XAt(ms));
        if (distance < bestDistance) {
            bestDistance = distance;
            g_marker = marker;
            g_markerIndex = index;
        }
    };
    inspect(g_cues.link_in, MarkerLoopIn, -1);
    inspect(g_cues.link_out, MarkerLoopOut, -1);
    inspect(g_cues.start_ms, MarkerStart, -1);
    inspect(g_cues.end_ms, MarkerEnd, -1);
    for (size_t i = 0; i < g_cues.marks.size(); ++i)
        inspect(g_cues.marks[i], MarkerCue, static_cast<int>(i));
    return g_marker != MarkerNone;
}

void RemoveMarker() {
    switch (g_marker) {
    case MarkerLoopIn: g_cues.link_in=-1; g_cues.auto_loop=false; break;
    case MarkerLoopOut: g_cues.link_out=-1; g_cues.auto_loop=false; break;
    case MarkerStart: g_cues.start_ms = -1; break;
    case MarkerEnd: g_cues.end_ms = -1; break;
    case MarkerCue:
        if (g_markerIndex >= 0 && static_cast<size_t>(g_markerIndex) < g_cues.marks.size())
            g_cues.marks.erase(g_cues.marks.begin() + g_markerIndex);
        break;
    default: return;
    }
    ClearMarker();
    CommitCues();
    g_status = L"Repere supprime.";
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

bool MoveMarker(int64_t ms) {
    if (!g_wave) return false;
    bool valid = false;
    switch (g_marker) {
    case MarkerLoopIn: case MarkerLoopOut:
        valid=wavecue::set_link(g_cues,g_marker==MarkerLoopIn,ms,PlotDuration()); break;
    case MarkerStart: valid = wavecue::set_start(g_cues, ms, PlotDuration()); break;
    case MarkerEnd: valid = wavecue::set_end(g_cues, ms, PlotDuration()); break;
    case MarkerCue:
        if (g_markerIndex >= 0 && static_cast<size_t>(g_markerIndex) < g_cues.marks.size()) {
            g_cues.marks[static_cast<size_t>(g_markerIndex)] = ms;
            valid = true;
        }
        break;
    default: break;
    }
    return valid;
}

void ToggleTool(int id);
#include "navigation.inc"

void ActivateButton(int id, bool shifted=false) {
    if(id==BUTTON_LOOP_MODULE) {
        if(g_dragging || g_playlistClockInTick) return;
        loopModule=!loopModule;
        loopRun={};
        KillTimer(g_hwnd,loopTimer);
        KillTimer(g_hwnd,TIMER_PLAYLIST_TOTAL);
        g_playlistClock.reset();
        g_playlistTotal=-1;
        g_playlistPartial=false;
        g_status=loopModule?L"Liens actifs.":L"Liens ignores en lecture.";
        if(!WritePrivateProfileStringW(L"Navigation",L"LoopModule",loopModule?L"1":L"0",
            (g_dataDir+L"\\preview.ini").c_str()))
            g_status=L"LINK : sauvegarde impossible.";
        RefreshButtonLayout();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    const bool loopBoundary=id==BUTTON_LOOP_IN || id==BUTTON_LOOP_OUT;
    if((id==BUTTON_START || id==BUTTON_END || loopBoundary) &&
       (g_mode==ModePreview || CursorVisible())) {
        const auto ms=CurrentCursor().cue;
        const auto path=g_selectedPath;
        const auto row=g_selectedIndex;
        SelectPlaylistItem();
        if(row!=g_selectedIndex || path!=g_selectedPath) return;
        if(g_mode==ModePreview && !shifted) {
            const Mode target=loopBoundary ? (id==BUTTON_LOOP_IN?ModeLoopIn:ModeLoopOut)
                                           : (id==BUTTON_START?ModeStart:ModeEnd);
            previewEdit=previewEdit==target?ModeNone:target;
            ClearMarker();
            InvalidateRect(g_hwnd,nullptr,FALSE);
        } else {
            previewEdit=ModeNone;
            if(loopBoundary) PlaceLoop(id==BUTTON_LOOP_IN,ms);
            else PlaceCursorCue(id==BUTTON_START,ms);
            InvalidateRect(g_hwnd,nullptr,FALSE);
        }
        return;
    }
    if(id>=BUTTON_LOOP_IN && id<=BUTTON_AUTO_LOOP) {
        const auto path=g_selectedPath;
        SelectPlaylistItem();
        if(path!=g_selectedPath) return;
        if(id==BUTTON_HOLD) { ToggleLoopHold(); return; }
        if(id==BUTTON_AUTO_LOOP) { ToggleAutoLoop(); return; }
        const auto mode=id==BUTTON_LOOP_IN?ModeLoopIn:ModeLoopOut;
        g_mode=g_mode==mode?ModeNone:mode;
        ClearMarker();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(g_mode==ModePreview && id==BUTTON_DELETE) {
        previewEdit=previewEdit==ModeDelete?ModeNone:ModeDelete;
        g_status=previewEdit==ModeDelete ? L"DELETE : choisissez un repere." : L"PREVIEW";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(id==BUTTON_LOAD || id==BUTTON_SWITCH || id==BUTTON_SEEK || id==BUTTON_DELETE)
        ResetWheel();
    if(id==ID_PREF_PLANNER_OPEN || id==ID_PREF_LIBRARY_OPEN) {ToggleTool(id);return;}
    if(g_mode==ModePreview && (id==BUTTON_LOAD || id==BUTTON_SWITCH || id==BUTTON_SEEK)) StopPreview();
    switch (id) {
    case BUTTON_PREVIEW:
        if(g_mode==ModePreview) {
            StopPreview(true);g_status=L"PREVIEW : arrete.";
        } else if(previewEndpoint.empty()) {
            g_status=L"PREVIEW : choisissez une sortie casque dans Audio Preview.";
            g_propertiesPage=5;
            if(g_propertiesHwnd && IsWindow(g_propertiesHwnd)) ShowPropertiesPage(5);
            ShowPropertiesWindow();
        } else {
            ClearMarker();
            StopCataloguePreview();
            g_mode=ModePreview;
            if(CursorVisible()) {
                previewFromNav=true;
                previewOriginMs=navigation.position;
                previewPlayer.start(g_selectedPath,previewEndpoint,navigation.position);
                g_status=L"PREVIEW";
            } else g_status=L"PREVIEW : cliquez dans la waveform du titre selectionne.";
        }
        break;
    case BUTTON_PLAYLIST_TOTAL: StartPlaylistClock(g_hwnd); break;
    case BUTTON_STREAM_DELAY:
        g_streamDelayEnabled = !g_streamDelayEnabled;
        UpdateDelayedPlayhead();
        SaveStreamDelay();
        RefreshButtonLayout();
        g_status = g_streamDelayEnabled
            ? L"Indicateur Twitch actif : delai visuel estime, sans traitement audio."
            : L"Indicateur Twitch desactive.";
        break;
    case BUTTON_MASTER_AUTO:
        g_masterAuto = !g_masterAuto;
        loopRun.hold=false;
        loopRun.previous=-1;
        loopRun.seekDeadline=0;
        g_cueHookAuto.store(g_masterAuto && g_earlyInEnabled);
        if (!g_masterAuto) {
            g_earlyRequest.store(0);
            g_earlyExpectedFlush.store(-1);
            SetCueGate();
        }
        SaveMasterAuto();
        // Toggling the master switch in mid-song must never rewind or
        // immediately skip because the playhead passed OUT while disabled.
        g_startPending = false;
        g_skipSent = g_masterAuto && g_playbackCues.end_ms >= 0 &&
                     g_playheadMs >= g_playbackCues.end_ms;
        g_status = g_masterAuto
            ? L"Auto IN/OUT et boucles actifs. Les reglages des chansons sont conserves."
            : L"Auto IN/OUT et boucles suspendus. Lecture Winamp normale.";
        RefreshButtonLayout();
        break;
    case BUTTON_LOAD: RequestLoad(); break;
    case BUTTON_PLAYING_LOAD: RequestPlayingLoad(); break;
    case BUTTON_SEEK:
        g_mode = g_mode == ModeSeek ? ModeNone : ModeSeek;
        g_status = g_mode == ModeSeek
            ? L"SEEK : cliquez dans ACTUALLY PLAYING pour deplacer la lecture."
            : L"SEEK desactive.";
        break;
    case BUTTON_SWITCH:
        g_mode = g_mode == ModeSwitch ? ModeNone : ModeSwitch;
        g_status = g_mode == ModeSwitch
            ? L"SWITCH : cliquez dans SELECTED TRACK pour jouer ce morceau a cet endroit."
            : L"SWITCH annule.";
        break;
    case BUTTON_START: g_mode = g_mode == ModeStart ? ModeNone : ModeStart; break;
    case BUTTON_END: g_mode = g_mode == ModeEnd ? ModeNone : ModeEnd; break;
    case BUTTON_DELETE:
        g_mode = g_mode == ModeDelete ? ModeNone : ModeDelete;
        g_status = g_mode == ModeDelete
            ? L"Mode suppression : cliquez sur une ligne IN, OUT ou CUE."
            : L"Mode suppression termine.";
        break;
    case BUTTON_PLAYING_AUTO:
        if (!g_playingPath.empty() && g_playingIndex >= 0) {
            g_playbackCues.auto_apply = !g_playbackCues.auto_apply;
            SaveCues(g_playingPath, g_playbackCues);
            // Selected-track editor and playing panel must show the same
            // persisted setting when they refer to the same audio file.
            if (_wcsicmp(g_selectedPath.c_str(), g_playingPath.c_str()) == 0)
                g_cues.auto_apply = g_playbackCues.auto_apply;
            // Enabling Auto mid-track must not instantly skip an already
            // passed OUT boundary; do not rewind to IN either.
            if (g_playbackCues.auto_apply)
                g_skipSent = g_playbackCues.end_ms >= 0 &&
                             g_playheadMs >= g_playbackCues.end_ms;
            g_status = g_playbackCues.auto_apply
                ? L"Auto IN/OUT actif pour le morceau en lecture."
                : L"Auto IN/OUT desactive pour le morceau en lecture.";
        }
        break;
    case BUTTON_AUTO:
        if (!g_selectedPath.empty()) {
            g_cues.auto_apply = !g_cues.auto_apply;
            CommitCues();
            // A new activation on the current track must not cause an accidental
            // immediate OUT skip; it applies at the next boundary crossing.
            if (g_cues.auto_apply && _wcsicmp(g_selectedPath.c_str(), g_playingPath.c_str()) == 0)
                g_skipSent = (g_cues.end_ms >= 0 && g_playheadMs >= g_cues.end_ms);
            g_status = g_cues.auto_apply
                ? L"Auto IN/OUT actif pour ce morceau seulement."
                : L"Auto IN/OUT desactive pour ce morceau.";
        }
        break;
    default: break;
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// The tempo badge is interactive in either panel. It never triggers seek
// or cue editing, and the chosen half/double-time view is saved per song.
bool ClickBpmBadge(POINT pt) {
    const bool selected = PtInRect(&g_plot, pt) != 0;
    const bool playing = PtInRect(&g_playingPlot, pt) != 0;
    if (!selected && !playing) return false;
    const RECT& plot = selected ? g_plot : g_playingPlot;
    std::shared_ptr<WaveData> wave = selected ? g_wave : g_playingWave;
    const std::wstring& path = selected ? g_selectedPath : g_playingPath;
    const int cachedBpm=selected?g_selectedMetaBpm:g_playingMetaBpm;
    const int bpm=wave?wave->bpm:cachedBpm;
    if (!g_showBpm || bpm < 80 || path.empty()) return false;
    RECT badge{plot.left + 10, plot.top + 8, plot.left + 74, plot.top + 39};
    if (!PtInRect(&badge, pt)) return false;
    const bool doubled=!ReadBpmChoice(path);
    if(wave) wave->bpmDouble=doubled;
    WriteBpmChoice(path,doubled);
    if (g_wave && _wcsicmp(path.c_str(), g_selectedPath.c_str()) == 0)
        g_wave->bpmDouble = wave->bpmDouble;
    if (g_playingWave && _wcsicmp(path.c_str(), g_playingPath.c_str()) == 0)
        g_playingWave->bpmDouble = wave->bpmDouble;
    g_status = !doubled ? L"Tempo detecte restaure." :
        (bpm >= 110 ? L"Tempo divise par deux et memorise." :
                      L"Tempo multiplie par deux et memorise.");
    InvalidateRect(g_hwnd, &g_plot, FALSE);
    InvalidateRect(g_hwnd, &g_playingPlot, FALSE);
    return true;
}

// Winamp may send synchronous status notifications while changing the row
// or opening the decoder. Keep the manual target intact through both calls.
void StartAtPosition(const std::wstring& path, int64_t ms, int row=-1) {
    g_manualStarting=true;
    g_manualReadyTick=0;
    g_earlyCuePath.clear();
    g_switchPendingPath=path;
    g_switchPendingMs=ms;
    g_switchPendingUntil=GetTickCount64()+5000;
    if(row>=0) SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(row),IPC_SETPLAYLISTPOS);
    SendMessageW(g_winamp,WM_COMMAND,WINAMP_BUTTON2,0);
    g_manualStarting=false;
}

void SeekPlayingTrack(int64_t ms) {
    if(!g_winamp || !IsWindow(g_winamp) || !SeekReady()) return;
    const int row=static_cast<int>(SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTPOS));
    if(row<0 || !EqualPaths(PlaylistPath(row),g_playingPath)) {
        g_status=L"SEEK : morceau change.";
        return;
    }
    const auto state=SendMessageW(g_winamp,WM_WA_IPC,0,IPC_ISPLAYING);
    if(state==0) {
        // The upper panel already points to Winamp's current row.
        StartAtPosition(g_playingPath,ms);
        g_status=L"SEEK : lancement au point "+TimeLabel(ms)+L".";
        PollWinamp();
    } else if(state==1 || state==3) {
        const auto result=SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(ms),IPC_JUMPTOTIME);
        if(result==0) g_status=L"SEEK : lecture deplacee a "+TimeLabel(ms)+L".";
        else g_status=L"SEEK : deplacement refuse.";
    }
}

void ClickPlot(POINT pt) {
    if (!g_wave || !IsInPlot(pt)) return;
    // SEEK is armed for the playing panel only.
    if (g_mode == ModeSeek) return;
    // Consume the placement before ResetWheel or preview seeking.
    const bool loopBoundary=previewEdit==ModeLoopIn || previewEdit==ModeLoopOut;
    if(g_mode==ModePreview && (previewEdit==ModeStart || previewEdit==ModeEnd || loopBoundary)) {
        const bool start=previewEdit==ModeStart || previewEdit==ModeLoopIn;
        SelectPlaylistItem();
        if(g_mode!=ModePreview || !g_wave) return;
        const auto ms=MsAt(pt.x);
        const bool placed=loopBoundary?PlaceLoop(start,ms):PlaceCursorCue(start,ms);
        if(placed) previewEdit=ModeNone;
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    // A delete click (including a miss) must never seek or cancel a queued jump.
    if (DeletingMarker()) {
        if (MarkAtX(pt.x)) {
            previewEdit=ModeNone;
            RemoveMarker();
        } else g_status = L"Pour supprimer, cliquez sur une ligne coloree.";
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    ResetWheel();
    const int64_t ms = MsAt(pt.x);
    if(g_mode==ModePreview) {
        previewPlayer.start(g_selectedPath,previewEndpoint,ms);
        g_status=L"PREVIEW";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(g_mode==ModeLoopIn || g_mode==ModeLoopOut) {
        if(PlaceLoop(g_mode==ModeLoopIn,ms)) g_mode=ModeNone;
        return;
    }
    if (g_mode == ModeSwitch) {
        // Explicit two-step action; never alter stored IN/OUT markers.
        g_mode = ModeNone;
        if (!g_winamp || !IsWindow(g_winamp) || g_selectedIndex < 0 ||
            g_selectedPath.empty()) {
            g_status = L"SWITCH indisponible : selection invalide.";
        } else {
            StartAtPosition(g_selectedPath,ms,g_selectedIndex);
            g_status = L"SWITCH : lancement au point " + TimeLabel(ms) + L".";
            PollWinamp();
        }
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (g_mode == ModeStart || g_mode == ModeEnd) {
        if (PlaceCursorCue(g_mode == ModeStart, ms)) g_mode = ModeNone;
        return;
    }
    if (MarkAtX(pt.x)) {
        g_dragging = true;
        g_moved = false;
        g_down = pt;
        SetCapture(g_hwnd);
    } else {
        ClearMarker();
        g_status.clear();
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// A separate lightweight native Win32 settings window. It deliberately
// keeps preferences separate from the waveform and cue editor layout.
// The properties panel uses Win32 controls only: no web runtime or GPU.
HWND g_batchProgressLabel = nullptr;
HWND g_analysisMetricsLabel = nullptr;
