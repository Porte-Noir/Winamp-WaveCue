void BuildGeneralPage() {
    AddPrefControl(SS_LEFT, L"STATIC", L"General Preferences", 218, 20, 420, 24);
    AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP, L"BUTTON",
        L"Auto Load waveform (Selected + Actually Playing)",
        219, 67, 420, 25, ID_PREF_AUTO);
    HWND check = g_propertyPageControls.back();
    SendMessageW(check, BM_SETCHECK,
        g_autoAnalyzeSelection ? BST_CHECKED : BST_UNCHECKED, 0);
    AddPrefControl(SS_LEFT, L"STATIC",
        L"Analyse automatiquement les nouveaux titres locaux.\r\n"
        L"Les fichiers deja en cache s'affichent immediatement.",
        237, 96, 415, 48);
    AddPrefControl(SS_LEFT,L"STATIC",L"Playback protection",218,168,420,24);
    HWND guard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Block Winamp volume changes by mouse wheel",219,200,425,25,ID_PROTECT_VOLUME);
    SendMessageW(guard,BM_SETCHECK,protectWheelVolume?BST_CHECKED:BST_UNCHECKED,0);
    HWND clickGuard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Block double-click playback in Playlist Editor",219,233,425,25,ID_BLOCK_DOUBLE_CLICK);
    SendMessageW(clickGuard,BM_SETCHECK,blockPlaylistDoubleClick?BST_CHECKED:BST_UNCHECKED,0);
    HWND arrowGuard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Block seeking with Left / Right arrow keys",219,266,425,25,ID_BLOCK_ARROW_SEEK);
    SendMessageW(arrowGuard,BM_SETCHECK,blockArrowSeek?BST_CHECKED:BST_UNCHECKED,0);
    AddPrefControl(SS_LEFT,L"STATIC",L"Mouse navigation",218,312,420,24);
    HWND outsideNav=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Navigate waveform outside WaveCue",219,344,425,25,ID_NAV_OUTSIDE_WAVE);
    SendMessageW(outsideNav,BM_SETCHECK,navigateOutsideWaveCue?BST_CHECKED:BST_UNCHECKED,0);
    AddPrefControl(SS_LEFT,L"STATIC",
        L"Off: focus WaveCue to navigate; other windows scroll normally.",
        237,373,410,40);
}

void BuildAnalysisPage() {
    AddPrefControl(SS_LEFT, L"STATIC", L"Analysis Preferences",
        218, 20, 420, 24);
    auto option=[](int y, int id, bool enabled, const wchar_t* title, const wchar_t* detail) {
        HWND box=AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP,L"BUTTON",
            title,219,y,423,25,id);
        SendMessageW(box,BM_SETCHECK,enabled?BST_CHECKED:BST_UNCHECKED,0);
        AddPrefControl(SS_LEFT,L"STATIC",detail,238,y+28,410,43);
    };
    option(62,ID_PREF_RMS_GAIN,g_normalizeRms,L"Amplify quiet waveforms (RMS)",
        L"Boosts the waveform display only. Playback volume stays unchanged.");
    option(148,ID_PREF_SHOW_KEY,g_showKey,L"Analyze musical key (Camelot)",
        L"Detects the key for harmonic mixing. Previously cached keys remain available.");
    option(234,ID_PREF_SHOW_BPM,g_showBpm,L"Analyze tempo (BPM)",
        L"Uses BTrack to estimate the tempo for Set Planner and Wave Catalogue.");
    option(320,ID_PREF_ENERGY,g_energyEnabled.load(),L"Analyze energy (Chill to Full-On)",
        L"Caches energy for Wave Catalogue. Set Planner ranks tracks relative to the current set.");
    RECT client{};
    GetClientRect(g_propertiesHwnd,&client);
    g_analysisMetricsLabel=AddPrefControl(SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
        L"STATIC",g_analysisFooter.c_str(),218,client.bottom-54,client.right-354,29);
    if(g_analysisMetricsLabel && g_loopFont)
        SendMessageW(g_analysisMetricsLabel,WM_SETFONT,(WPARAM)g_loopFont,TRUE);
}

void BuildPlannerPage() {
    AddPrefControl(SS_LEFT, L"STATIC", L"Set Planner", 218, 20, 420, 24);
    AddPrefControl(SS_LEFT, L"STATIC",
        L"Read-only harmonic sandbox for the Winamp playlist.\r\n"
        L"Import cached Camelot/BPM, lock tracks and transitions,\r\n"
        L"sort free tracks, or keep uncertain songs in reserve.\r\n\r\n"
        L"Changes never alter the real Winamp playlist.",
        219, 73, 427, 120);
    AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Open Set Planner",
        219, 216, 205, 30, ID_PREF_PLANNER_OPEN);
    AddPrefControl(SS_LEFT, L"STATIC", L"Playlist preloading", 218, 268, 420, 24);
    AddPrefControl(SS_LEFT, L"STATIC",
        L"Maximum : 30 titres locaux non analyses par lot.",
        219, 300, 425, 24);
    AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Batch Load",
        219, 338, 199, 29, ID_PREF_BATCH);
    AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Cancel",
        429, 338, 100, 29, ID_PREF_BATCH_CANCEL);
    g_batchProgressLabel = AddPrefControl(SS_LEFT, L"STATIC",
        L"", 219, 380, 400, 24);
    UpdatePropertiesProgress();
}

void BuildAboutPage() {
    const std::wstring title=L"WaveCue " WAVECUE_VERSION_WTEXT;
    HWND titleControl=AddPrefControl(SS_LEFT,L"STATIC",title.c_str(),219,20,290,30);
    if(titleControl && g_bigFont)
        SendMessageW(titleControl,WM_SETFONT,reinterpret_cast<WPARAM>(g_bigFont),TRUE);
    const std::wstring build=WAVECUE_BUILD_NUMBER>0
        ? L"Build #"+std::to_wstring(WAVECUE_BUILD_NUMBER) : L"Local build";
    AddPrefControl(SS_RIGHT,L"STATIC",build.c_str(),512,26,140,21,ID_ABOUT_BUILD);
    AddPrefControl(SS_LEFT,L"STATIC",L"DJ tools for classic Winamp",
        219,59,425,22,ID_ABOUT_SUBTITLE);
    AddPrefControl(SS_LEFT,L"STATIC",
        L"Extending Winamp while preserving its original\r\n"
        L"simplicity and character.",219,87,425,43,ID_ABOUT_MOTTO);
    AddPrefControl(SS_LEFT|SS_NOPREFIX,L"STATIC",L"Concept, design & testing",219,143,425,21);
    AddPrefControl(SS_LEFT,L"STATIC",L"Porte-Noir",219,165,425,22,ID_ABOUT_CONCEPT);
    AddPrefControl(SS_LEFT,L"STATIC",L"AI-assisted development",219,195,425,21);
    AddPrefControl(SS_LEFT,L"STATIC",L"Poe — ChatGPT (OpenAI)",
        219,217,425,22,ID_ABOUT_DEVELOPMENT);
    AddPrefControl(SS_LEFT,L"STATIC",L"Energy analysis research",219,247,425,21);
    AddPrefControl(SS_LEFT,L"STATIC",L"WaveCue V3 · K1 · V4 — Porte-Noir, with Poe",
        219,269,425,22,ID_ABOUT_ENERGY);
    AddPrefControl(SS_LEFT,L"STATIC",L"Free and open-source software — GNU GPLv3",
        219,316,425,22,ID_ABOUT_LICENSE);
    AddPrefControl(SS_LEFT,L"STATIC",L"© 2026 Porte-Noir",
        219,340,425,22,ID_ABOUT_COPYRIGHT);
    AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"GitHub — Source & Documentation",
        219,375,425,31,ID_ABOUT_SOURCE);
}

void BuildCataloguePage() {
    WlLoadRoot();
    WlLoadIndexFolders();
    AddPrefControl(SS_LEFT, L"STATIC", L"Wave Catalogue", 218, 20, 420, 24);
    AddPrefControl(SS_LEFT, L"STATIC",
        g_energyEnabled.load()?
        L"Search by Camelot, BPM or Energy.\r\nIndex Folder adds Key, BPM and all energy profiles.\r\nExisting analyses are reused.":
        L"Search by Camelot, BPM or cached Energy.\r\nEnable Analyze energy to index all three energy\r\nprofiles alongside Key and BPM.",
        219, 55, 427, 70);
    AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Open Wave Catalogue",
        219, 132, 205, 30, ID_PREF_LIBRARY_OPEN);
    AddPrefControl(SS_LEFT, L"STATIC", L"Folders to index",219,184,420,24);
    AddPrefControl(WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY, L"EDIT",
        WlFolderSummary(wlIndexFolders).c_str(), 219, 214, 258, 27, ID_PREF_INDEX_PATH);
    AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"+",
        482,214,35,27,ID_PREF_INDEX_BROWSE);
    AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"▼",
        522,214,35,27,ID_PREF_INDEX_MENU);
    AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Clear",
        562,214,65,27,ID_PREF_INDEX_CLEAR);
    AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Index Folder",
        219,255,199,29,ID_PREF_INDEX_START);
    AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Cancel",
        429,255,100,29,ID_PREF_INDEX_CANCEL);
    AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Turbo",
        534,255,94,29,ID_PREF_TURBO_INDEX);
    g_indexProgressLabel=AddPrefControl(SS_LEFT,L"STATIC",L"",
        219,304,425,30);
    WlIndexStatus();
}

void BuildPreviewPage() {
    AddPrefControl(SS_LEFT,L"STATIC",L"Audio Preview",218,20,420,24);
    AddPrefControl(SS_LEFT,L"STATIC",L"Headphone output (WASAPI)",219,49,420,24);
    HWND outputs=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
        219,72,421,235,ID_PREVIEW_DEVICE);
    previewDevices=audition::devices();
    SendMessageW(outputs,CB_ADDSTRING,0,(LPARAM)L"Disabled - select an output");
    int selected=0;
    for(size_t i=0;i<previewDevices.size();++i) {
        const auto& dev=previewDevices[i];
        const LRESULT idx=SendMessageW(outputs,CB_ADDSTRING,0,(LPARAM)dev.name.c_str());
        if(idx<0) continue;
        SendMessageW(outputs,CB_SETITEMDATA,idx,i);
        if(dev.id==previewEndpoint) selected=int(idx);
    }
    SendMessageW(outputs,CB_SETCURSEL,selected,0);
    AddPrefControl(SS_LEFT,L"STATIC",L"Preview volume",219,121,155,24);
    AddPrefControl(SS_LEFT,L"STATIC",L"Fixed step per notch",389,121,245,24);
    HWND wheel=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
        389,145,180,230,ID_WHEEL_STEP);
    for(int step:wheelSteps) {
        auto label=step<1000?std::to_wstring(step)+L" ms":std::to_wstring(step/1000)+(step%1000?L".5 s":L" s");
        SendMessageW(wheel,CB_ADDSTRING,0,(LPARAM)label.c_str());
    }
    SendMessageW(wheel,CB_SETCURSEL,wheelIndex,0);
    HWND reverse=AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP,L"BUTTON",
        L"Invert mouse wheel direction",219,177,425,24,ID_WHEEL_INVERT);
    SendMessageW(reverse,BM_SETCHECK,invertPreviewWheel?BST_CHECKED:BST_UNCHECKED,0);
    HWND volume=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
        219,145,130,230,ID_PREVIEW_VOLUME);
    for(int i=0;i<=100;i+=5) {
        const auto label=std::to_wstring(i)+L" %";
        SendMessageW(volume,CB_ADDSTRING,0,(LPARAM)label.c_str());
    }
    SendMessageW(volume,CB_SETCURSEL,previewPlayer.volume.load()/5,0);
    HWND accel=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Accelerate wheel by rotation speed",219,201,425,24,ID_ACCEL);
    SendMessageW(accel,BM_SETCHECK,accelerateWheel?BST_CHECKED:BST_UNCHECKED,0);
    EnableWindow(wheel,!accelerateWheel);
    AddPrefControl(SS_LEFT,L"STATIC",L"Wheel timing (ms between notches)",219,232,425,22);
    int i=0;
    for(const auto& field:timingFields) {
        const int x=219+218*(i%2), y=257+29*(i/2);
        AddPrefControl(SS_LEFT,L"STATIC",field.label,x,y+2,135,22);
        HWND box=AddPrefControl(WS_BORDER|WS_TABSTOP|ES_NUMBER|ES_CENTER,L"EDIT",
            std::to_wstring(wheelTiming.*field.member).c_str(),x+137,y,61,23,ID_TIMING_FIRST+i);
        SendMessageW(box,EM_SETLIMITTEXT,4,0);
        ++i;
    }
    AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Apply timing",219,347,194,28,ID_TIMING_APPLY);
    AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Reset timing",437,347,198,28,ID_TIMING_RESET);
    AddPrefControl(SS_LEFT,L"STATIC",!selected && !previewEndpoint.empty()?
        L"Saved output disconnected or unavailable.":
        L"Middle click: toggle preview. Shift + wheel: preview.",219,384,430,24);
}

void BuildTechnicalPage() {
    AddPrefControl(SS_LEFT,L"STATIC",L"Technical Preferences",218,20,420,24);
    HWND apiBox=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Enable local control API (experimental)",219,67,425,25,ID_CONTROL);
    SendMessageW(apiBox,BM_SETCHECK,controlEnabled?BST_CHECKED:BST_UNCHECKED,0);
    AddPrefControl(SS_LEFT,L"STATIC",L"Enable only on a trusted desktop.",237,98,408,24);
    HWND mouseBox=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Test global mouse hook (this session)",219,122,425,25,ID_TEST_GLOBAL_MOUSE);
    SendMessageW(mouseBox,BM_SETCHECK,testGlobalMouse?BST_CHECKED:BST_UNCHECKED,0);
    AddPrefControl(SS_LEFT,L"STATIC",wheelHook && g_winampSubclassInstalled && playlistWindow?
        L"Winamp input routing available.":
        L"Warning: wheel routing or protection unavailable.",219,151,430,24);
    AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Open Cache Folder",
        219,197,200,28,ID_PREF_OPEN_CACHE);
    AddPrefControl(SS_LEFT,L"STATIC",L"Energy profile",219,252,410,22);
    HWND profileBox=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,
        L"COMBOBOX",L"",219,279,408,130,ID_ENERGY_PROFILE);
    for(auto text:{L"V3 - Original score",L"K1 - V3 with promotions (default)",
                   L"V4 - 75% correction + K1 (experimental)"})
        SendMessageW(profileBox,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    SendMessageW(profileBox,CB_SETCURSEL,static_cast<int>(g_energyMode.load()),0);
    AddPrefControl(SS_LEFT,L"STATIC",
        L"One energy index covers V3, K1 and V4.\r\n"
        L"Enable Analyze energy and run Index Folder or Turbo\r\n"
        L"to complete older caches. V4 uses K1 until ready.",
        219,315,427,60);
}

void BuildEarlyCuePage() {
    AddPrefControl(SS_LEFT,L"STATIC",L"Early Cue-In",218,20,420,24);
    HWND early=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
        L"Enable Early Cue-In (DirectSound)",219,67,425,25,ID_PREF_EARLY_IN);
    SendMessageW(early,BM_SETCHECK,g_earlyInEnabled?BST_CHECKED:BST_UNCHECKED,0);
    AddPrefControl(SS_LEFT,L"STATIC",
        L"Applies SET IN, SWITCH and SEEK from stop before\r\n"
        L"buffering. Uses a normal seek when unavailable.",
        237,98,415,46);
    g_earlyInDiagnosticLabel=AddPrefControl(SS_LEFT,L"STATIC",L"",219,163,430,24);
    AddPrefControl(SS_LEFT,L"STATIC",L"Format",219,207,110,22);
    AddPrefControl(SS_LEFT,L"STATIC",L"Input module",337,207,155,22);
    AddPrefControl(SS_LEFT,L"STATIC",L"Status",496,207,151,22);
    for(size_t i=0;i<kCueDecoderCount;++i) {
        const int y=239+29*static_cast<int>(i);
        AddPrefControl(SS_LEFT,L"STATIC",g_cueDecoders[i].label,219,y,110,21);
        AddPrefControl(SS_LEFT,L"STATIC",g_cueDecoders[i].dll,337,y,155,21);
        AddPrefControl(SS_LEFT,L"STATIC",L"",496,y,151,21,
            ID_CUE_DECODER_FIRST+static_cast<int>(i));
    }
    UpdateEarlyInDiagnostic(true);
}

void ShowPropertiesPage(int page) {
    g_propertiesPage = page;
    if (!g_propertiesHwnd || !IsWindow(g_propertiesHwnd)) return;
    for (HWND control : g_propertyPageControls)
        if (IsWindow(control)) DestroyWindow(control);
    g_propertyPageControls.clear();
    g_batchProgressLabel = nullptr;
    g_indexProgressLabel = nullptr;
    g_analysisMetricsLabel = nullptr;
    g_earlyInDiagnosticLabel = nullptr;

    // Left navigation and recessed content panel follow classic Winamp.
    switch (page) {
    case 0: BuildGeneralPage(); break;
    case 1: BuildAnalysisPage(); break;
    case 2: BuildPlannerPage(); break;
    default:
    case 3: BuildAboutPage(); break;
    case 4: BuildCataloguePage(); break;
    case 5: BuildPreviewPage(); break;
    case 6: BuildTechnicalPage(); break;
    case 7: BuildEarlyCuePage(); break;
    }
    InvalidateRect(g_propertiesHwnd, nullptr, TRUE);
}
