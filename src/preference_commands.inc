// Return true only for handled commands. Other messages continue to DefWindowProc.
bool HandleNavigationPreference(HWND hwnd, int id, WPARAM wparam) {
    if (id == ID_PROPERTIES_CLOSE) { SendMessageW(hwnd, WM_CLOSE, 0, 0); return true; }
    if(id==ID_ABOUT_SOURCE && HIWORD(wparam)==BN_CLICKED) {
        constexpr const wchar_t* url=L"https://github.com/Porte-Noir/Winamp-WaveCue";
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",url,nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(hwnd,url,L"WaveCue — GitHub",MB_OK|MB_ICONINFORMATION);
        return true;
    }
    if(id==ID_EARLY_PAGE) {ShowPropertiesPage(7);return true;}
    if(id==ID_TECH_PAGE) {ShowPropertiesPage(6);return true;}
    if(id==ID_PREF_TURBO_INDEX && HIWORD(wparam)==BN_CLICKED){TurboOpen();return true;}
    return false;
}

bool HandleTechnicalPreference(HWND hwnd, int id, WPARAM wparam, LPARAM lparam) {
    if(id==ID_TEST_GLOBAL_MOUSE && HIWORD(wparam)==BN_CLICKED && lparam) {
        testGlobalMouse=SendMessageW(reinterpret_cast<HWND>(lparam),BM_GETCHECK,0,0)==BST_CHECKED;
        UpdateMouseRouting(NavigationForeground());
        return true;
    }
    if(id==ID_ENERGY_PROFILE && HIWORD(wparam)==CBN_SELCHANGE){
        HWND box=reinterpret_cast<HWND>(lparam);
        const auto index=SendMessageW(box,CB_GETCURSEL,0,0);
        if(index<0 || index>2 || index==static_cast<int>(g_energyMode.load()))return true;
        const bool busy=g_indexRunning.load() || g_turboActive.load() || wlJob || spSortJob || spDuplicateReview;
        if(busy || !WritePrivateProfileStringW(L"Energy",L"Profile",std::to_wstring(index).c_str(),
                                                (g_dataDir+L"\\preview.ini").c_str())){
            SendMessageW(box,CB_SETCURSEL,static_cast<int>(g_energyMode.load()),0);
            MessageBoxW(hwnd,busy?L"Wait for indexing, searching or sorting to finish.":L"Could not save the profile.",
                        L"WaveCue - Energy",MB_OK|MB_ICONINFORMATION);
            return true;
        }
        g_energyMode=static_cast<EnergyMode>(index);
        ++g_energyRevision;
        for(auto* list:{&spRows,&spUndo})for(auto& row:*list){
            if(row.type || row.path.empty())continue;
            FileStamp stamp{};
            if(ReadFileStamp(row.path,stamp))
                ReadEnergy(Task{row.path,stamp},row.rawEnergy,&row.promotion);
            else {row.rawEnergy.reset();row.promotion=0;}
        }
        SpRender();
        wlCatalogReady=false;
        if(wlWindow && IsWindow(wlWindow))WlRebuild();
        if(g_hwnd)InvalidateRect(g_hwnd,nullptr,FALSE);
        return true;
    }
    if(id==ID_PREF_OPEN_CACHE && HIWORD(wparam)==BN_CLICKED) {
        if(g_cacheDir.empty() || reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",
            g_cacheDir.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32) {
            MessageBoxW(hwnd,L"Could not open the WaveCue cache folder.",
                L"WaveCue - Technical",MB_OK|MB_ICONWARNING);
        }
        return true;
    }
    return false;
}

bool HandleTimingPreference(HWND hwnd, int id, WPARAM wparam) {
    if((id==ID_TIMING_APPLY || id==ID_TIMING_RESET) && HIWORD(wparam)==BN_CLICKED) {
        wavecue::WheelTiming next;
        if(id==ID_TIMING_APPLY) {
            int i=0;
            for(const auto& field:timingFields)
                next.*field.member=int(GetDlgItemInt(hwnd,ID_TIMING_FIRST+i++,nullptr,FALSE));
            if(!next.valid(mouseRampMs)) {
                const auto note=L"Fast < Medium from <= Medium to < Fine < "+
                    std::to_wstring(mouseRampMs)+L" ms.\nLaunch pause: 1 to "+
                    std::to_wstring(mouseRampMs)+L" ms. Seek delay: 10 to 2000 ms.";
                MessageBoxW(hwnd,note.c_str(),L"Check wheel timing",MB_OK|MB_ICONWARNING);
                return true;
            }
        }
        const auto file=g_dataDir+L"\\preview.ini";
        int i=0;
        for(const auto& field:timingFields) {
            const int value=next.*field.member;
            if(!WritePrivateProfileStringW(L"Navigation",field.key,std::to_wstring(value).c_str(),file.c_str())) {
                MessageBoxW(hwnd,L"Could not save all timing values.",L"Audio Preview",MB_OK|MB_ICONWARNING);
                return true;
            }
            SetDlgItemInt(hwnd,ID_TIMING_FIRST+i++,value,FALSE);
        }
        wheelTiming=next;
        navigation.direction=0;
        return true;
    }
    return false;
}

bool HandleInputPreference(HWND hwnd, int id, WPARAM wparam, LPARAM lparam) {
    if((id==ID_ACCEL || id==ID_CONTROL || id==ID_PROTECT_VOLUME || id==ID_BLOCK_DOUBLE_CLICK ||
        id==ID_BLOCK_ARROW_SEEK || id==ID_NAV_OUTSIDE_WAVE) && HIWORD(wparam)==BN_CLICKED) {
        const bool checked=SendMessageW(reinterpret_cast<HWND>(lparam),BM_GETCHECK,0,0)==BST_CHECKED;
        if(id==ID_BLOCK_DOUBLE_CLICK) blockPlaylistDoubleClick=checked;
        else if(id==ID_BLOCK_ARROW_SEEK) blockArrowSeek=checked;
        else if(id==ID_PROTECT_VOLUME) protectWheelVolume=checked;
        else if(id==ID_NAV_OUTSIDE_WAVE) {
            navigateOutsideWaveCue=checked;
            navigation.direction=0;
            wheelRemainder=0;
        }
        else if(id==ID_CONTROL) controlEnabled=checked;
        else { accelerateWheel=checked; navigation.direction=0; EnableWindow(GetDlgItem(hwnd,ID_WHEEL_STEP),!checked); }
        SavePreview();
        return true;
    }
    if(id==ID_WHEEL_INVERT && HIWORD(wparam)==BN_CLICKED) {
        invertPreviewWheel=SendMessageW(reinterpret_cast<HWND>(lparam),BM_GETCHECK,0,0)==BST_CHECKED;
        wheelRemainder=0;
        SavePreview();
        return true;
    }
    if(id==ID_PREVIEW_PAGE) {ShowPropertiesPage(5);return true;}
    if((id==ID_PREVIEW_DEVICE || id==ID_PREVIEW_VOLUME || id==ID_WHEEL_STEP) && HIWORD(wparam)==CBN_SELCHANGE) {
        HWND combo=reinterpret_cast<HWND>(lparam);
        const LRESULT idx=SendMessageW(combo,CB_GETCURSEL,0,0);
        if(idx<0) return true;
        if(id==ID_WHEEL_STEP) wheelIndex=std::clamp<int>(int(idx),0,wheelLast);
        else if(id==ID_PREVIEW_VOLUME) previewPlayer.volume=std::clamp<int>(int(idx)*5,0,100);
        else {
            StopPreview();
            const auto key=SendMessageW(combo,CB_GETITEMDATA,idx,0);
            previewEndpoint=idx>0 && key>=0 && size_t(key)<previewDevices.size()?
                previewDevices[size_t(key)].id:std::wstring{};
            g_status=previewEndpoint.empty()?L"PREVIEW : desactive.":L"PREVIEW : sortie enregistree.";
        }
        SavePreview();InvalidateRect(g_hwnd,nullptr,FALSE);return true;
    }
    return false;
}

bool HandleToolsPreference(int id) {
    if (id == ID_PREF_GENERAL) { ShowPropertiesPage(0); return true; }
    if (id == ID_PREF_ANALYSIS) { ShowPropertiesPage(1); return true; }
    if (id == ID_PREF_ABOUT) { ShowPropertiesPage(3); return true; }
    if (id == ID_PREF_PLANNER) { ShowPropertiesPage(2); return true; }
    if (id == ID_PREF_LIBRARY) { ShowPropertiesPage(4); return true; }
    if (id == ID_PREF_LIBRARY_OPEN) { ShowWaveLibrary(); return true; }
    if (id == ID_PREF_INDEX_BROWSE) { WlIndexBrowsePref(); return true; }
    if (id == ID_PREF_INDEX_MENU) { WlIndexMenuPref(); return true; }
    if (id == ID_PREF_INDEX_CLEAR) { WlIndexClearPref(); return true; }
    if (id == ID_PREF_INDEX_START) { WlIndexStart(); return true; }
    if (id == ID_PREF_INDEX_CANCEL) { WlIndexCancel(); return true; }
    if (id == ID_PREF_PLANNER_OPEN) { ShowSetPlanner(); return true; }
    if (id == ID_PREF_BATCH) { StartBatch(); return true; }
    if (id == ID_PREF_BATCH_CANCEL) { CancelBatch(); return true; }
    return false;
}

bool HandleAnalysisPreference(int id, WPARAM wparam, LPARAM lparam) {
    if ((id == ID_PREF_ENERGY || id == ID_PREF_SHOW_BPM || id == ID_PREF_SHOW_KEY ||
         id == ID_PREF_RMS_GAIN) && HIWORD(wparam) == BN_CLICKED) {
        const bool checked = SendMessageW(reinterpret_cast<HWND>(lparam),
            BM_GETCHECK, 0, 0) == BST_CHECKED;
        if (id == ID_PREF_SHOW_BPM) {
            g_showBpm = checked;
            g_analyzeBpm = checked;
        }
        if (id == ID_PREF_SHOW_KEY) {
            g_showKey = checked;
            g_analyzeKey = checked;
        }
        if(id==ID_PREF_ENERGY)g_energyEnabled=checked;
        if (id == ID_PREF_RMS_GAIN) g_normalizeRms = checked;
        SaveAnalysisPreferences();
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return true;
    }
    if (id == ID_PREF_EARLY_IN && HIWORD(wparam) == BN_CLICKED) {
        g_earlyInEnabled = SendMessageW(reinterpret_cast<HWND>(lparam),
            BM_GETCHECK, 0, 0) == BST_CHECKED;
        g_cueHookAuto.store(g_masterAuto && g_earlyInEnabled);
        if (!g_earlyInEnabled) {
            g_earlyRequest.store(0);
            g_earlyExpectedFlush.store(-1);
            SetCueGate();
        }
        SaveEarlyInPreference();
        UpdateCueGateStatus();
        UpdateEarlyInDiagnostic(true);
        return true;
    }
    if (id == ID_PREF_AUTO && HIWORD(wparam) == BN_CLICKED) {
        g_autoAnalyzeSelection =
            SendMessageW(reinterpret_cast<HWND>(lparam), BM_GETCHECK, 0, 0) == BST_CHECKED;
        SaveAutoAnalyzePreference();
        if (g_autoAnalyzeSelection) {
            if (!g_selectedPath.empty() && !g_wave) RequestLoad();
            if (!g_playingPath.empty() && !g_playingWave) RequestPlayingLoad();
        }
        return true;
    }
    return false;
}
