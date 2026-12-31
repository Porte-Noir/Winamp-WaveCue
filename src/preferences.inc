#include "preference_pages.inc"

#include "preference_commands.inc"

LRESULT CALLBACK PropertiesWndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        if (HandleNavigationPreference(hwnd, id, wparam) ||
            HandleTechnicalPreference(hwnd, id, wparam, lparam) ||
            HandleTimingPreference(hwnd, id, wparam) ||
            HandleInputPreference(hwnd, id, wparam, lparam) ||
            HandleToolsPreference(id) ||
            HandleAnalysisPreference(id, wparam, lparam)) return 0;
        break;
    }
    case WM_DRAWITEM: {
        auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
        if (!item || item->CtlType != ODT_BUTTON) break;
        const bool selected = item->CtlID == static_cast<UINT>(
            g_propertiesPage == 0 ? ID_PREF_GENERAL :
            g_propertiesPage == 1 ? ID_PREF_ANALYSIS :
            g_propertiesPage == 2 ? ID_PREF_PLANNER :
            g_propertiesPage == 4 ? ID_PREF_LIBRARY : g_propertiesPage==5 ? ID_PREVIEW_PAGE :
            g_propertiesPage==6 ? ID_TECH_PAGE : g_propertiesPage==7 ? ID_EARLY_PAGE : ID_PREF_ABOUT);
        const bool nav = item->CtlID == ID_PREF_GENERAL ||
            item->CtlID == ID_PREF_ANALYSIS || item->CtlID == ID_PREF_PLANNER ||
             item->CtlID == ID_PREF_LIBRARY || item->CtlID == ID_PREVIEW_PAGE || item->CtlID == ID_TECH_PAGE ||
            item->CtlID == ID_EARLY_PAGE || item->CtlID == ID_PREF_ABOUT;
        const bool pressed = (item->itemState & ODS_SELECTED) != 0;
        HBRUSH background = CreateSolidBrush(
            pressed ? RGB(53, 76, 53) : selected && nav ? RGB(53, 76, 53) :
            RGB(53, 51, 68));
        FillRect(item->hDC, &item->rcItem, background);
        DeleteObject(background);
        RECT edgeRect = item->rcItem;
        HPEN light = CreatePen(PS_SOLID, 1, pressed ? RGB(20, 22, 30) : RGB(123, 119, 142));
        HPEN dark = CreatePen(PS_SOLID, 1, pressed ? RGB(122, 129, 112) : RGB(16, 17, 25));
        HGDIOBJ previousPen = SelectObject(item->hDC, light);
        MoveToEx(item->hDC, edgeRect.left, edgeRect.bottom - 1, nullptr);
        LineTo(item->hDC, edgeRect.left, edgeRect.top);
        LineTo(item->hDC, edgeRect.right - 1, edgeRect.top);
        SelectObject(item->hDC, dark);
        LineTo(item->hDC, edgeRect.right - 1, edgeRect.bottom - 1);
        LineTo(item->hDC, edgeRect.left, edgeRect.bottom - 1);
        SelectObject(item->hDC, previousPen);
        DeleteObject(light);
        DeleteObject(dark);
        wchar_t label[128]{};
        GetWindowTextW(item->hwndItem, label, 128);
        SetTextColor(item->hDC, selected && nav ? RGB(124, 225, 66) : RGB(221, 224, 229));
        SetBkMode(item->hDC, TRANSPARENT);
        HGDIOBJ old = g_font ? SelectObject(item->hDC, g_font) : nullptr;
        RECT r = item->rcItem;
        DrawTextW(item->hDC, label, -1, &r,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (old) SelectObject(item->hDC, old);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        COLORREF color=RGB(0,255,0);
        if(message==WM_CTLCOLORSTATIC && g_propertiesPage==3) {
            const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
            if(id==ID_ABOUT_SUBTITLE) color=SECTION_YELLOW;
            else if(id==ID_ABOUT_BUILD || id==ID_ABOUT_LICENSE || id==ID_ABOUT_COPYRIGHT)
                color=RGB(185,185,202);
            else if(id>=ID_ABOUT_MOTTO && id<=ID_ABOUT_ENERGY) color=TEXT;
        }
        SetTextColor(dc,color);
        SetBkColor(dc, RGB(47, 47, 64));
        return reinterpret_cast<LRESULT>(g_propertiesBrush);
    }
    case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        HDC dc = reinterpret_cast<HDC>(wparam);
        FillRect(dc, &rect, g_propertiesBrush);
        RECT sidebar{11, 11, 191, rect.bottom - 13};
        RECT content{203, 11, rect.right - 12, rect.bottom - 13};
        HBRUSH dark = CreateSolidBrush(RGB(27, 27, 39));
        HBRUSH mid = CreateSolidBrush(RGB(47, 47, 64));
        FillRect(dc, &sidebar, dark);
        FillRect(dc, &content, mid);
        DeleteObject(dark);
        DeleteObject(mid);
        HBRUSH border = CreateSolidBrush(RGB(118, 118, 145));
        FrameRect(dc, &sidebar, border);
        FrameRect(dc, &content, border);
        DeleteObject(border);
        return 1;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_propertyPageControls.clear();
        g_batchProgressLabel = nullptr;
        g_indexProgressLabel = nullptr;
        g_analysisMetricsLabel = nullptr;
        g_earlyInDiagnosticLabel = nullptr;
        if (g_propertiesHwnd == hwnd) g_propertiesHwnd = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void ShowPropertiesWindow() {
    if (g_propertiesHwnd && IsWindow(g_propertiesHwnd)) {
        ShowWindow(g_propertiesHwnd, SW_RESTORE);
        SetForegroundWindow(g_propertiesHwnd);
        return;
    }
    const wchar_t* className = L"WinampWaveCueProperties1";
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = PropertiesWndProc;
    cls.hInstance = g_plugin.hDllInstance;
    cls.lpszClassName = className;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    RECT owner{};
    if (g_hwnd) GetWindowRect(g_hwnd, &owner);
    if (!g_propertiesBrush) g_propertiesBrush = CreateSolidBrush(RGB(47, 47, 64));
    // Keep a common footer below the tallest page (418 px).
    constexpr DWORD style=WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0,0,680,480};
    if(!AdjustWindowRectEx(&bounds,style,FALSE,WS_EX_TOOLWINDOW)) return;
    HWND dialog = CreateWindowExW(WS_EX_TOOLWINDOW, className,
        L"WaveCue Preferences", style,
        owner.left + 90, owner.top + 90, bounds.right-bounds.left, bounds.bottom-bounds.top,
        g_hwnd, nullptr,
        g_plugin.hDllInstance, nullptr);
    if (!dialog) return;
    g_propertiesHwnd = dialog;
    const struct { const wchar_t* title; int id; } tabs[] = {
        {L"Set Planner", ID_PREF_PLANNER},
        {L"Wave Catalogue", ID_PREF_LIBRARY},
        {L"General Preferences", ID_PREF_GENERAL},
        {L"Analysis", ID_PREF_ANALYSIS},
        {L"Audio Preview", ID_PREVIEW_PAGE},
        {L"Early Cue-In", ID_EARLY_PAGE},
        {L"Technical", ID_TECH_PAGE},
        {L"About WaveCue", ID_PREF_ABOUT}
    };
    for (const auto& tab : tabs) {
        const int i=static_cast<int>(&tab-tabs);
        HWND button = CreateWindowExW(0, L"BUTTON", tab.title,
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            17, 39 + i * 35 + (i>=2?14:0), 168, 29, dialog,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(tab.id)),
            g_plugin.hDllInstance, nullptr);
        if (button && g_font)
            SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
    // Like the tabs, this button survives page changes.
    RECT client{};
    GetClientRect(dialog,&client);
    HWND closeButton=CreateWindowExW(0,L"BUTTON",L"Close",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        client.right-128,client.bottom-54,100,29,dialog,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PROPERTIES_CLOSE)),
        g_plugin.hDllInstance,nullptr);
    if(closeButton && g_font)
        SendMessageW(closeButton,WM_SETFONT,reinterpret_cast<WPARAM>(g_font),TRUE);
    ShowPropertiesPage(g_propertiesPage);
    ShowWindow(dialog, SW_SHOW);
    UpdateWindow(dialog);
}

void ShowPropertiesMenu(HWND hwnd, POINT pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, ID_PROPERTIES_MENU, L"Proprietes...");
    SetForegroundWindow(hwnd);
    const UINT chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                       pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (chosen == ID_PROPERTIES_MENU) ShowPropertiesWindow();
}
