// Skins can put the player and playlist in separate top-level hosts.
bool IsNavigationTool(HWND window);

bool NavigationForeground() {
    const HWND fg=GetForegroundWindow();
    if(!g_hwnd || !fg || !IsWindowVisible(g_hwnd) || IsIconic(fg)) return false;
    DWORD pid=0;
    const DWORD thread=GetWindowThreadProcessId(fg,&pid);
    const DWORD winampPid=GetCurrentProcessId();
    if(!thread || pid!=winampPid) return false;
    GUITHREADINFO info{};
    info.cbSize=sizeof(info);
    const bool menu=GetGUIThreadInfo(thread,&info) &&
        (info.flags & (GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE|GUI_INMOVESIZE));
    return wavecue::navigationForeground(pid,winampPid,IsNavigationTool(fg),menu);
}

bool NavigationMouseAt(POINT screen) {
    const bool foregroundAllowed=NavigationForeground();
    if(!foregroundAllowed) return false;
    if(navigateOutsideWaveCue) return true;
    const HWND target=WindowFromPoint(screen);
    return wavecue::navigationMouse(foregroundAllowed,navigateOutsideWaveCue,
        GetForegroundWindow()==g_hwnd,target && (target==g_hwnd || IsChild(g_hwnd,target)));
}

wavecue::PreviewToggleAction MiddlePreviewAction() {
    return wavecue::previewToggleAction(g_mode==ModePreview,g_mode==ModeNone,
        bool(g_wave),navigation.active(GetTickCount(),cursorTimeout),
        g_dragging || g_delayDragging || GetCapture()!=nullptr);
}
bool CanTogglePreview() {
    return MiddlePreviewAction()!=wavecue::PreviewToggleAction::Ignore;
}

// Consume plain seek keys before Winamp translates accelerators. Leave
// child controls (edits, sliders), menus and other tools in charge of arrows.
bool BlockSeekKey(const MSG& msg) {
    if(!blockArrowSeek || msg.message!=WM_KEYDOWN ||
       (msg.wParam!=VK_LEFT && msg.wParam!=VK_RIGHT)) return false;
    if(!msg.hwnd || (msg.hwnd!=g_winamp && msg.hwnd!=playlistWindow && msg.hwnd!=g_hwnd))
        return false;
    if((GetKeyState(VK_CONTROL)|GetKeyState(VK_SHIFT)|GetKeyState(VK_MENU)) & 0x8000)
        return false;
    GUITHREADINFO info{};
    info.cbSize=sizeof(info);
    return GetGUIThreadInfo(GetCurrentThreadId(),&info) &&
        !(info.flags & (GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE|GUI_INMOVESIZE));
}

// Only route Winamp UI messages. A system-wide low-level hook would make
// unrelated pointer motion wait for this thread during playback and paint.
LRESULT CALLBACK WaveWheelProc(int code, WPARAM action, LPARAM data) {
    const auto result=CallNextHookEx(wheelHook,code,action,data);
    if(code!=HC_ACTION || action!=PM_REMOVE || !data || !g_hwnd) return result;
    auto& msg=*reinterpret_cast<MSG*>(data);
    if(BlockSeekKey(msg)) {
        msg.message=WM_NULL;
        return result;
    }
    // Keep the ordinary down/up pair so selection and dragging still work.
    if(msg.message==WM_LBUTTONDBLCLK && blockPlaylistDoubleClick && InPlaylist(msg.hwnd)) {
        msg.message=WM_LBUTTONDOWN;
        return result;
    }
    if(msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && g_mode==ModePreview &&
       NavigationForeground()) msg.hwnd=g_hwnd;
    if(msg.message==WM_MBUTTONUP && threadMiddleDown) {
        threadMiddleDown=false;
        msg.message=WM_NULL;
        return result;
    }
    if((msg.message==WM_MBUTTONDOWN || msg.message==WM_MBUTTONDBLCLK) &&
        NavigationMouseAt(msg.pt) && CanTogglePreview()) {
        threadMiddleDown=true;
        msg.hwnd=g_hwnd;
        msg.message=WM_WAVE_TOGGLE_PREVIEW;
        msg.wParam=0;
        msg.lParam=0;
    }
    if(msg.message==WM_MOUSEWHEEL && msg.hwnd) {
        const POINT screen{GET_X_LPARAM(msg.lParam),GET_Y_LPARAM(msg.lParam)};
        if(NavigationMouseAt(screen)) {
            msg.hwnd=g_hwnd;
            msg.message=WM_WAVE_HOVER_WHEEL;
            msg.lParam=msg.time;
        } else if(protectWheelVolume && GetAncestor(msg.hwnd,GA_ROOT)==g_winamp &&
                  !InPlaylist(msg.hwnd) && !InPlaylist(WindowFromPoint(screen))) {
            msg.message=WM_NULL;
        }
    }
    return result;
}

// Winamp sends playback-status notifications immediately rather than waiting
// for our 170 ms display timer. Keep timer polling as a fallback.
