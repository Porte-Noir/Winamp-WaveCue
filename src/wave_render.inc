void RectFill(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void RectOutline(HDC dc, RECT rect, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(dc, rect.left, rect.top, rect.right, rect.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

void Line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color, int thickness = 1) {
    HPEN pen = CreatePen(PS_SOLID, thickness, color);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, old);
    DeleteObject(pen);
}

void Text(HDC dc, const std::wstring& value, RECT rect, COLORREF color, UINT flags,
          HFONT font = nullptr) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    HGDIOBJ prev = SelectObject(dc, font ? font : g_font);
    DrawTextW(dc, value.c_str(), -1, &rect, flags | DT_NOPREFIX);
    SelectObject(dc, prev);
}

int ButtonUnder(POINT pt) {
    for (const auto& b : g_buttons)
        if (b.enabled && PtInRect(&b.bounds, pt)) return b.id;
    return 0;
}

void Layout(int width, int height) {
    // One compact row for LOAD, SEEK, IN and OUT, even at minimum window width.
    const int left = 22, right = std::max(left + 280, width - left);
    g_playingPlot = {left, 80, right-5, 203};
    g_buttons.clear();
    const int masterLeft = std::max(left + 445, right - 153);
    const int delayLeft = left + 143;
    g_delaySlider = {delayLeft + 124, 13,
        std::max(delayLeft + 155, masterLeft - 84), 31};
    g_buttons.push_back({BUTTON_STREAM_DELAY,
        {delayLeft, 9, delayLeft + 117, 36},
        g_streamDelayEnabled ? L"DELAY ON" : L"DELAY OFF", true});
    g_buttons.push_back({BUTTON_MASTER_AUTO,
        {masterLeft, 9, masterLeft + 153, 36},
        g_masterAuto ? L"WAVECUE AUTO ON" : L"WAVECUE AUTO OFF", true});
    const int autoLeft = right - 121, seekLeft = autoLeft - 79, loadLeft = seekLeft - 160;
    g_buttons.push_back({BUTTON_PLAYING_LOAD, {loadLeft, 45, loadLeft + 153, 73},
        L"LOAD WAVEFORM", !g_playingPath.empty() && g_playingIndex >= 0});
    g_buttons.push_back({BUTTON_SEEK, {seekLeft, 45, seekLeft + 72, 73},
        L"SEEK", SeekReady()});
    g_buttons.push_back({BUTTON_PLAYING_AUTO, {autoLeft, 45, autoLeft + 121, 73},
        L"AUTO IN/OUT", !g_playingPath.empty() && g_playingIndex >= 0});
    const struct { int id, w; const wchar_t* label; } specs[] = {
        {BUTTON_LOAD, 163, L"LOAD WAVEFORM"}, {BUTTON_SWITCH, 72, L"SWITCH"},
        {BUTTON_START, 82, L"SET IN"}, {BUTTON_END, 82, L"SET OUT"},
        {BUTTON_DELETE, 80, L"DELETE"},
        {BUTTON_AUTO, 125, L"AUTO IN/OUT"},
    };
    const bool compactButtons = width < 858;
    // Reserve the end of the AUTO IN/OUT column for the loop switch.
    const int loopTop=height-40, loopBottom=loopTop+22;
    constexpr int iconWidth=28;
    const int iconGap=compactButtons?7:8;
    const int loopOffset=compactButtons?14:24;
    int x = left;
    for (const auto& b : specs) {
        const int bw=b.w-(compactButtons?(b.id==BUTTON_LOAD?(width<758?58:55):b.id==BUTTON_AUTO?21:7):0);
        g_buttons.push_back({b.id, {x, 281, x + bw, 309},
            (compactButtons && b.id==BUTTON_LOAD)?L"LOAD WAVE":b.label, (b.id == BUTTON_LOAD || b.id == BUTTON_AUTO)
                ? !g_selectedPath.empty() : !g_selectedPath.empty() && !!g_wave});
        if(b.id==BUTTON_START || b.id==BUTTON_END || b.id==BUTTON_DELETE || b.id==BUTTON_AUTO) {
            const int id=b.id==BUTTON_START?BUTTON_LOOP_IN:b.id==BUTTON_END?BUTTON_LOOP_OUT:
                b.id==BUTTON_DELETE?BUTTON_HOLD:BUTTON_AUTO_LOOP;
            const auto label=id==BUTTON_LOOP_IN?L"LINK IN":id==BUTTON_LOOP_OUT?L"LINK OUT":
                id==BUTTON_HOLD?L"HOLD":L"AUTO";
            const int loopLeft=x+loopOffset;
            const int loopRight=id==BUTTON_AUTO_LOOP?x+bw-iconWidth-iconGap:loopLeft+bw;
            if(id==BUTTON_LOOP_IN) footerStatusRight=loopLeft-18;
            g_buttons.push_back({id,{loopLeft,loopTop,loopRight,loopBottom},label,
                !g_selectedPath.empty() && !!g_wave});
        }
        x += bw + (width<758 && b.id!=BUTTON_AUTO ? 4 : 7);
    }

    const int iconRight=x-7; // Exclude the trailing gap after AUTO IN/OUT.
    const int available=right-iconRight-7;
    const bool shortTools=available<260;
    const bool narrow=available<153;
    const int toolsWidth=narrow?131:shortTools?153:260;
    const int libraryWidth=narrow?70:shortTools?85:138;
    // Align PREVIEW with the planner. When the footer abbreviates its
    // buttons, leave room for the stopwatch and put the total above it.
    const int plannerLeft=right-toolsWidth;
    const int clockLeft=right-28;
    constexpr int previewWidth=107;
    const int previewLeft=std::min(plannerLeft,clockLeft-7-previewWidth);
    const int previewRight=previewLeft+previewWidth;
    const int readoutLeft=previewRight+8;
    const int readoutRight=clockLeft-7;
    g_playlistClockCompact=shortTools;
    g_buttons.push_back({BUTTON_PREVIEW, {previewLeft, 281, previewRight, 309},
        L"PREVIEW", !g_selectedPath.empty() && !!g_wave});
    g_buttons.push_back({BUTTON_PLAYLIST_TOTAL, {clockLeft, 281, right, 309}, L"", true});
    if (g_playlistClockCompact) {
        g_playlistClockLabel = {right - 215, 249, right, 278};
        g_playlistClockValue = g_playlistClockLabel;
    } else {
        g_playlistClockLabel = {readoutLeft, 249, readoutRight, 278};
        g_playlistClockValue = {readoutLeft, 281, readoutRight, 309};
    }
    g_buttons.push_back({BUTTON_LOOP_MODULE,{iconRight-iconWidth,loopTop,iconRight,loopBottom},L"",true});
    g_buttons.push_back({ID_PREF_PLANNER_OPEN,{plannerLeft,height-39,right-libraryWidth-7,height-11},
        narrow?L"PLAN":shortTools?L"PLANNER":L"SET PLANNER",true});
    g_buttons.push_back({ID_PREF_LIBRARY_OPEN,{right-libraryWidth,height-39,right,height-11},
        narrow?L"LIBRARY":shortTools?L"CATALOGUE":L"WAVE CATALOGUE",true});
    g_plot = {left,322,right-5,std::max(365,height-50)};
}

bool ToolVisible(int id);
bool ButtonActive(const Button& b) {
    if(b.id==ID_PREF_PLANNER_OPEN || b.id==ID_PREF_LIBRARY_OPEN) return ToolVisible(b.id);
    const Mode edit=g_mode==ModePreview?previewEdit:g_mode;
    return (b.id == BUTTON_PLAYLIST_TOTAL && g_playlistClock) ||
        (b.id == BUTTON_MASTER_AUTO && g_masterAuto) ||
        (b.id == BUTTON_STREAM_DELAY && g_streamDelayEnabled) ||
        (b.id == BUTTON_SEEK && g_mode == ModeSeek) ||
        (b.id == BUTTON_SWITCH && g_mode == ModeSwitch) ||
        (b.id == BUTTON_START && edit==ModeStart) ||
        (b.id == BUTTON_END && edit==ModeEnd) ||
        (b.id == BUTTON_PREVIEW && g_mode == ModePreview) ||
        (b.id == BUTTON_DELETE && DeletingMarker()) ||
        (b.id == BUTTON_LOOP_MODULE && loopModule) ||
        (b.id == BUTTON_LOOP_IN && edit==ModeLoopIn) ||
        (b.id == BUTTON_LOOP_OUT && edit==ModeLoopOut) ||
        (b.id == BUTTON_HOLD && holds.armed(g_selectedPath)) ||
        (b.id == BUTTON_AUTO_LOOP && g_cues.auto_loop) ||
        (b.id == BUTTON_AUTO && g_cues.auto_apply) ||
        (b.id == BUTTON_PLAYING_AUTO && g_playbackCues.auto_apply);
}
constexpr COLORREF PREVIEW_ORANGE = RGB(255,163,48);
COLORREF ButtonColor(const Button& b) {
    if (!b.enabled) return RGB(29, 29, 40);
    if (b.id == BUTTON_PREVIEW && ButtonActive(b)) return PREVIEW_ORANGE;
    if (b.id>=BUTTON_LOOP_IN && b.id<=BUTTON_LOOP_MODULE && ButtonActive(b)) return RGB(110,53,165);
    if (ButtonActive(b)) return RGB(53, 76, 53);
    return b.id == g_hover ? RGB(75, 70, 90) : RGB(53, 51, 68);
}

void DrawDelaySlider(HDC dc) {
    // Compact 0–60 second slider, adjustable without stopping the stream.
    RECT rail{g_delaySlider.left, 26, g_delaySlider.right, 30};
    RectFill(dc, rail, BORDER);
    const int width = std::max<int>(1, rail.right - rail.left);
    const int x = rail.left + g_streamDelaySeconds * width / 60;
    RECT used{rail.left, rail.top, x, rail.bottom};
    RectFill(dc, used, g_streamDelayEnabled ? LCD : MUTED);
    RECT thumb{x - 4, 19, x + 5, 37};
    RectFill(dc, thumb, g_streamDelayEnabled ? LCD : TEXT);
    RECT readout{g_delaySlider.right + 9, 13, g_delaySlider.right + 78, 44};
    Text(dc, std::to_wstring(g_streamDelaySeconds) + L" s", readout,
         g_streamDelayEnabled ? LCD : MUTED,
         DT_SINGLELINE | DT_VCENTER);
}

bool InDelaySlider(POINT pt) {
    RECT rect = g_delaySlider;
    rect.top = 10;
    rect.bottom = 46;
    return PtInRect(&rect, pt) != 0;
}

void SetDelayFromX(int x) {
    const int width = std::max<int>(1, g_delaySlider.right - g_delaySlider.left);
    const int distance = std::clamp<int>(x - g_delaySlider.left, 0, width);
    g_streamDelaySeconds = std::clamp((distance * 60 + width / 2) / width, 0, 60);
    UpdateDelayedPlayhead();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

void DrawButtons(HDC dc) {
    // Restrained raised/sunken beveled buttons from the classic Winamp era.
    for (const auto& b : g_buttons) {
        RectFill(dc, b.bounds, ButtonColor(b));
        const bool pressed = b.enabled && ButtonActive(b);
        COLORREF light = pressed ? RGB(20, 22, 30) : RGB(123, 119, 142);
        COLORREF dark = pressed ? RGB(122, 129, 112) : RGB(16, 17, 25);
        Line(dc, b.bounds.left, b.bounds.bottom - 1, b.bounds.left, b.bounds.top, light);
        Line(dc, b.bounds.left, b.bounds.top, b.bounds.right - 1, b.bounds.top, light);
        Line(dc, b.bounds.right - 1, b.bounds.top, b.bounds.right - 1, b.bounds.bottom - 1, dark);
        Line(dc, b.bounds.right - 1, b.bounds.bottom - 1, b.bounds.left, b.bounds.bottom - 1, dark);
        RECT label = b.bounds;
        if (pressed) OffsetRect(&label, 1, 1);
        if(b.id==BUTTON_LOOP_MODULE) {
            const LONG x=(label.left+label.right)/2, y=(label.top+label.bottom)/2;
            HPEN pen=CreatePen(PS_SOLID,1,pressed?RGB(255,235,255):TEXT);
            HGDIOBJ old=SelectObject(dc,pen);
            for(LONG d : {-1L,1L}) {
                const POINT arc[]={{x-8*d,y+d},{x-7*d,y-3*d},{x-4*d,y-6*d},
                    {x-d,y-7*d},{x+2*d,y-7*d},{x+5*d,y-5*d},{x+8*d,y-d}};
                const POINT head[]={{x+4*d,y-2*d},{x+8*d,y-d},{x+9*d,y-5*d}};
                Polyline(dc,arc,7);
                Polyline(dc,head,3);
            }
            SelectObject(dc,old);
            DeleteObject(pen);
        } else if (b.id == BUTTON_PLAYLIST_TOTAL) {
            // GDI stopwatch icon: no external asset, font or new dependency.
            const int cx = (label.left + label.right) / 2;
            const int cy = (label.top + label.bottom) / 2 + 1;
            const COLORREF ink = pressed ? LCD : TEXT;
            HPEN pen = CreatePen(PS_SOLID, 1, ink);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            Ellipse(dc, cx - 7, cy - 7, cx + 8, cy + 8);
            MoveToEx(dc, cx, cy, nullptr); LineTo(dc, cx, cy - 5);
            MoveToEx(dc, cx, cy, nullptr); LineTo(dc, cx + 4, cy + 2);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
            Line(dc, cx - 2, cy - 10, cx + 3, cy - 10, ink);
            Line(dc, cx, cy - 10, cx, cy - 7, ink);
        } else if (b.id == BUTTON_PREVIEW) {
            // Center the caption and GDI headphones together in the same hit target.
            const COLORREF ink = !b.enabled ? RGB(94,93,113) : pressed ? RGB(20,18,24) : TEXT;
            constexpr int iconWidth = 15, gap = 7;
            SIZE size{};
            HGDIOBJ oldFont = SelectObject(dc, g_font);
            GetTextExtentPoint32W(dc, b.text, lstrlenW(b.text), &size);
            SelectObject(dc, oldFont);
            const int left = (label.left + label.right - size.cx - gap - iconWidth) / 2;
            RECT caption{left, label.top, left + size.cx + 1, label.bottom};
            Text(dc, b.text, caption, ink, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
            const int cx = left + size.cx + gap + 7;
            const int cy = (label.top + label.bottom) / 2;
            HPEN pen = CreatePen(PS_SOLID, 1, ink);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            const POINT band[] = {{cx-7,cy+4},{cx-7,cy-1},{cx-6,cy-4},
                {cx-4,cy-6},{cx-2,cy-7},{cx+2,cy-7},{cx+4,cy-6},
                {cx+6,cy-4},{cx+7,cy-1},{cx+7,cy+4}};
            Polyline(dc, band, 10);
            RoundRect(dc, cx-7, cy, cx-2, cy+7, 3, 3);
            RoundRect(dc, cx+3, cy, cx+8, cy+7, 3, 3);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        } else {
            Text(dc, b.text, label, !b.enabled ? RGB(94, 93, 113) :
                 pressed ? LCD : TEXT, DT_SINGLELINE | DT_CENTER | DT_VCENTER,
                 (b.id>=BUTTON_LOOP_IN && b.id<=BUTTON_AUTO_LOOP) ? g_loopFont : g_font);
        }
    }
}

void DrawMarker(HDC dc, int64_t ms, COLORREF color, const wchar_t* label, bool large = true) {
    if (ms < 0 || !g_wave) return;
    int x = XAt(ms);
    Line(dc, x, g_plot.top + 2, x, g_plot.bottom - 2, color, large ? 2 : 1);
    const int tagTop=g_plot.top+(large?4:27);
    RECT tag{x + 3, tagTop, x + 74, tagTop+20};
    if (tag.right > g_plot.right) { tag.left = x - 73; tag.right = x - 2; }
    Text(dc, label, tag, color, DT_LEFT | DT_SINGLELINE);
}

HBRUSH GetLcdDotBrush(HDC dc) {
    if (g_lcdDotBrush) return g_lcdDotBrush;
    // Draw only ONE tile, then let GDI repeat it in hardware-optimized FillRect.
    HDC tileDc = CreateCompatibleDC(dc);
    if (!tileDc) return nullptr;
    HBITMAP tile = CreateCompatibleBitmap(dc, LCD_DOT_PITCH, LCD_DOT_PITCH);
    if (tile) {
        HGDIOBJ old = SelectObject(tileDc, tile);
        RECT tileRect{0, 0, LCD_DOT_PITCH, LCD_DOT_PITCH};
        HBRUSH background = CreateSolidBrush(LCD_BG);
        FillRect(tileDc, &tileRect, background);
        DeleteObject(background);
        SetPixelV(tileDc, 2, 2, LCD_DOT);
        SelectObject(tileDc, old);
        g_lcdDotBrush = CreatePatternBrush(tile);
        DeleteObject(tile);
    }
    DeleteDC(tileDc);
    return g_lcdDotBrush;
}

// Metadata badges remain visible even when only .meta exists and no
// waveform envelope has been decoded yet.
void DrawMetadataOnlyBadges(HDC dc) {
    const bool playing=(g_plot.top==g_playingPlot.top &&
                        g_plot.bottom==g_playingPlot.bottom);
    const int key=playing?g_playingMetaKey:g_selectedMetaKey;
    const int bpm=playing?g_playingMetaBpm:g_selectedMetaBpm;
    const std::wstring& path=playing?g_playingPath:g_selectedPath;
    if(g_showBpm && bpm>=80) {
        RECT bpmRect{g_plot.left+10,g_plot.top+8,
                     g_plot.left+74,g_plot.top+39};
        RectFill(dc,bpmRect,RGB(22,23,29));
        std::wstring label=std::to_wstring(bpm);
        if(ReadBpmChoice(path)) {
            if(bpm>=110) {
                label=std::to_wstring(bpm/2);
                if(bpm%2) label+=L".5";
            } else label=std::to_wstring(bpm*2);
        }
        Text(dc,label,bpmRect,RGB(239,216,105),
             DT_CENTER|DT_VCENTER|DT_SINGLELINE,g_bigFont);
    }
    if(g_showKey && key>=0) {
        RECT keyRect{g_plot.right-85,g_plot.top+8,
                     g_plot.right-10,g_plot.top+39};
        RectFill(dc,keyRect,RGB(22,23,29));
        Text(dc,harmonic::Camelot(key),keyRect,RGB(239,216,105),
             DT_CENTER|DT_VCENTER|DT_SINGLELINE,g_bigFont);
    }
}
// Small, recessed lenses. Rasterize once and blit from memory on repaint.
void DrawEnergyLamps(HDC dc,const RECT& plot,std::optional<double> score,unsigned char promoted,const EnergyVariant& variant){
    wavecue::lamps::project(g_energyMode.load(),score,promoted,variant);
    const int value=wavecue::lamps::level(score,promoted);
    constexpr int side=15;
    static const auto lenses=[](){
        std::array<std::array<DWORD,225>,5> images{};
        const int base[5][3]={{10,11,15},
            {GetRValue(ENERGY_LOW_BLUE),GetGValue(ENERGY_LOW_BLUE),GetBValue(ENERGY_LOW_BLUE)},
            {0,255,0},{254,1,241},{255,255,255}};
        for(int k=0;k<5;++k)for(int y=0;y<15;++y)for(int x=0;x<15;++x){
            const double dx=x-7.,dy=y-7.,r=std::sqrt(dx*dx+dy*dy);
            const double highlight=std::exp(-((dx+1.6)*(dx+1.6)+(dy+2)*(dy+2))/3.);
            DWORD pixel=0;
            for(int c=0;c<3;++c){
                const double bg=(BG>>(8*c))&255;
                const double rim=dy+dx*.45>0 ? 99+7*c : 4;
                double v=base[k][c]*(1.08-.017*r*r)+(k?188:34)*highlight;
                // Keep the core at the exact requested RGB, with a small upper-left reflection.
                if(k && r<=4.6)v=base[k][c]*std::min(1.,1.12-.035*r*r)+175.*std::max(0.,highlight-.18);
                if(r>4.6)v=r<5.7?4:rim;
                if(r>6.5)v+=(bg-v)*std::min(1.,r-6.5);
                pixel=(pixel<<8)|DWORD(std::clamp(v,0.,255.));
            }
            images[k][y*15+x]=pixel;
        }
        return images;
    }();
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof(h);h.biWidth=side;h.biHeight=-side;
    h.biPlanes=1;h.biBitCount=32;h.biCompression=BI_RGB;
    const int pitch=std::min(23,int(plot.bottom-plot.top-15)/2);
    for(int i=0;i<3;++i){
        int y=(plot.top+plot.bottom)/2+(1-i)*pitch-7;
        SetDIBitsToDevice(dc,plot.right+6,y,side,side,0,0,0,side,
            lenses[wavecue::lamps::lens(value,i)].data(),&info,DIB_RGB_COLORS);
    }
}

// Cache geometry only. The UI publishes completed RMS data by replacing
// the WaveData pointer. Never retain the track or cache changing overlays.
struct WaveColumns {
    std::weak_ptr<WaveData> source;
    RECT bounds{};
    double gainUsed = 0;
    std::vector<POINT> points;
    std::vector<DWORD> counts;

    void update(const RECT& inner) {
        const double gain = g_normalizeRms ? g_wave->rmsDisplayGain : 1.0;
        if (source.lock() == g_wave && EqualRect(&bounds, &inner) && gainUsed == gain)
            return;
        const int cy = (inner.top + inner.bottom) / 2;
        const int innerW = std::max<int>(1, inner.right - inner.left);
        const int half = std::max<int>(1, (inner.bottom - inner.top) / 2 - 7);
        const size_t n = g_wave->rms.size();
        points.resize(2 * innerW);
        counts.assign(innerW, 2);
        for (int x = 0; x < innerW; ++x) {
            size_t a = static_cast<size_t>((static_cast<uint64_t>(x) * n) / innerW);
            size_t b = std::min(n, static_cast<size_t>(
                (static_cast<uint64_t>(x + 1) * n) / innerW));
            b = std::max(b, a + 1);
            uint16_t rmsValue = 0;
            for (size_t i = a; i < b; ++i) rmsValue = std::max(rmsValue, g_wave->rms[i]);
            const int amp = std::max(1, std::min(half, static_cast<int>(
                (static_cast<double>(rmsValue) * half * gain) / 32768.0)));
            points[2*x] = {inner.left + x, cy - amp};
            points[2*x+1] = {inner.left + x, cy + amp + 1};
        }
        source = g_wave;
        bounds = inner;
        gainUsed = gain;
    }

    void draw(HDC dc) const {
        if (PolyPolyline(dc, points.data(), counts.data(), static_cast<DWORD>(counts.size())))
            return;
        // Preserve the original renderer on drivers rejecting the batch.
        for (size_t i = 0; i < points.size(); i += 2) {
            MoveToEx(dc, points[i].x, points[i].y, nullptr);
            LineTo(dc, points[i+1].x, points[i+1].y);
        }
    }
};

void DrawWave(HDC dc) {
    // Cached neutral LCD dots over pure black, with original cyan RMS envelope.
    RectFill(dc, g_plot, LCD_BG);
    RectOutline(dc, g_plot, LCD_FRAME);
    RECT inner = g_plot;
    InflateRect(&inner, -10, -9);
    const int cy = (inner.top + inner.bottom) / 2;
    const COLORREF edge = RGB(94, 97, 109);
    // GDI repeats a tiny bitmap across both waveform windows in one call.
    if (HBRUSH dots = GetLcdDotBrush(dc)) FillRect(dc, &inner, dots);
    // Recessed outer edge with short calibrated ticks, like Winamp's EQ.
    Line(dc, g_plot.left + 2, g_plot.top + 2, g_plot.right - 3, g_plot.top + 2,
         RGB(63, 66, 76));
    Line(dc, g_plot.left + 2, g_plot.bottom - 3,
         g_plot.right - 3, g_plot.bottom - 3, RGB(63, 66, 76));
    // Keep only the calibrated frame ticks; the background grid is dotted.
    for (int x = inner.left + 35; x < inner.right; x += 35) {
        Line(dc, x, g_plot.top + 2, x, g_plot.top + 6, edge);
        Line(dc, x, g_plot.bottom - 7, x, g_plot.bottom - 3, edge);
    }
    for (int y = g_plot.top + 12; y < g_plot.bottom - 8; y += 16) {
        Line(dc, g_plot.left + 2, y, g_plot.left + 6, y, edge);
        Line(dc, g_plot.right - 7, y, g_plot.right - 3, y, edge);
    }
    Line(dc, inner.left, cy, inner.right, cy, RGB(35, 38, 45));
    if (!g_wave || g_wave->rms.empty()) {
        std::wstring msg = SelectedLoading()
            ? (g_selectedLoad == wavecue::WaveQueue::Playing
                ? L"ANALYSE DU MORCEAU EN LECTURE..."
                : L"ANALYSE EN COURS : " + std::to_wstring(g_progress.load()) + L" %")
            : (g_status.find(L"Echec") != std::wstring::npos ||
               g_status.find(L"Erreur") != std::wstring::npos ||
               g_status.find(L"indisponible") != std::wstring::npos ||
               g_status.find(L"Impossible") != std::wstring::npos ||
               g_status.find(L"introuvable") != std::wstring::npos ||
               g_status.find(L"Aucune") != std::wstring::npos)
                  ? g_status : L"WAVEFORM NON CHARGEE";
        Text(dc, msg, inner, MUTED, DT_CENTER | DT_WORDBREAK | DT_VCENTER, g_bigFont);
        if (g_selectedLoad == wavecue::WaveQueue::Selected) {
            RECT bar{inner.left + 20, cy + 45, inner.right - 20, cy + 51};
            RectFill(dc, bar, BORDER);
            bar.right = bar.left + (bar.right - bar.left) * g_progress.load() / 100;
            RectFill(dc, bar, ACCENT);
        }
        DrawMetadataOnlyBadges(dc);
        return;
    }
    static WaveColumns playingColumns, selectedColumns;
    auto& columns = g_plot.top == g_playingPlot.top ? playingColumns : selectedColumns;
    columns.update(inner);
    HPEN pen = CreatePen(PS_SOLID, 1, LCD_WAVE);
    HGDIOBJ previous = SelectObject(dc, pen);
    columns.draw(dc);
    SelectObject(dc, previous);
    DeleteObject(pen);

    if (g_showBpm && g_wave->bpm >= 80) {
        RECT bpmRect{g_plot.left + 10, g_plot.top + 8,
                     g_plot.left + 74, g_plot.top + 39};
        RectFill(dc, bpmRect, RGB(22, 23, 29));
        // BTrack estimates 80-160 BPM. On click, show the other musically
        // plausible interpretation: half-time for 110+, double-time below.
        // Represent odd half-tempos exactly (e.g. 135 -> 67.5).
        std::wstring tempoLabel = std::to_wstring(g_wave->bpm);
        if (g_wave->bpmDouble) {
            if (g_wave->bpm >= 110) {
                tempoLabel = std::to_wstring(g_wave->bpm / 2);
                if (g_wave->bpm % 2) tempoLabel += L".5";
            } else {
                tempoLabel = std::to_wstring(g_wave->bpm * 2);
            }
        }
        Text(dc, tempoLabel, bpmRect,
             RGB(239, 216, 105), DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_bigFont);
    }
    if (g_showKey && g_wave->harmonicKey >= 0) {
        RECT keyRect{g_plot.right - 85, g_plot.top + 8, g_plot.right - 10, g_plot.top + 39};
        RectFill(dc, keyRect, RGB(22, 23, 29));
        Text(dc, harmonic::Camelot(g_wave->harmonicKey), keyRect, RGB(239, 216, 105),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_bigFont);
    }
    const auto linkColor=g_cues.jumps()?RGB(255,220,55):RGB(195,128,255);
    DrawMarker(dc,g_cues.link_in,linkColor,g_cues.jumps()?L"JUMP IN":g_cues.has_loop()?L"LOOP IN":L"LINK IN",false);
    DrawMarker(dc,g_cues.link_out,linkColor,g_cues.jumps()?L"JUMP OUT":g_cues.has_loop()?L"LOOP OUT":L"LINK OUT",false);
    if (g_cues.start_ms >= 0)
        DrawMarker(dc, g_cues.start_ms, START, L"IN");
    if (g_cues.end_ms >= 0)
        DrawMarker(dc, g_cues.end_ms, END, L"OUT");
    for (size_t i = 0; i < g_cues.marks.size(); ++i) {
        int x = XAt(g_cues.marks[i]);
        Line(dc, x, inner.top, x, inner.bottom, CUE);
        RECT tag{x + 2, inner.bottom - 22, x + 48, inner.bottom - 2};
        Text(dc, std::to_wstring(i + 1), tag, CUE, DT_SINGLELINE);
    }
    // Only show playback position for the file currently playing in Winamp.
    if (g_playheadMs >= 0 && EqualPaths(g_selectedPath, g_playingPath)) {
        int x = XAt(g_playheadMs);
        Line(dc, x, g_plot.top + 1, x, g_plot.bottom - 1, RGB(246, 246, 248), 2);
    }
    if(g_plot.top!=g_playingPlot.top) return;
    RECT base{inner.left, g_plot.bottom + 10, inner.right, g_plot.bottom + 34};
    Text(dc, TimeLabel(0), base, MUTED, DT_SINGLELINE | DT_LEFT);
    Text(dc, TimeLabel(PlotDuration()), base, MUTED, DT_SINGLELINE | DT_RIGHT);
}

void DrawPlayingWave(HDC dc) {
    // The renderer is shared with the editing panel; restore all UI state
    // before processing any further input, so only the lower panel is editable.
    auto oldPlot = g_plot;
    auto oldWave = g_wave;
    auto oldCues = g_cues;
    auto oldSelectedPath = g_selectedPath;
    const auto oldLoading = g_selectedLoad;
    g_plot = g_playingPlot;
    g_wave = g_playingWave;
    g_cues = g_playbackCues;
    g_selectedPath = g_playingPath;
    g_selectedLoad = wavecue::WaveQueue::None;
    DrawWave(dc);
    if (g_streamDelayEnabled) {
        if (g_delayedPlayhead >= 0 && g_wave && g_wave->duration_ms > 0) {
            const int width = std::max(1L, g_plot.right - g_plot.left - 20L);
            const int x = g_plot.left + 10 + static_cast<int>(
                wavecue::clamp_ms(g_delayedPlayhead,
                    static_cast<int64_t>(g_wave->duration_ms)) * width /
                    static_cast<int64_t>(g_wave->duration_ms));
            Line(dc, x, g_plot.top + 1, x, g_plot.bottom - 1,
                 RGB(242, 79, 91), 2);
            RECT label{x + 5, g_plot.bottom - 26, x + 90, g_plot.bottom - 3};
            Text(dc, L"STREAM", label, RGB(242, 79, 91), DT_SINGLELINE);
        } else if (g_delayedOnPreviousTrack) {
            RECT msg{g_plot.left + 14, g_plot.top + 9,
                     g_plot.right - 10, g_plot.top + 34};
            Text(dc, L"STREAM : morceau precedent", msg, RGB(242, 79, 91),
                 DT_RIGHT | DT_SINGLELINE);
        }
    }
    if (!g_wave && g_playingLoading) {
        RECT msg = g_playingPlot;
        Text(dc, L"ANALYSE DU MORCEAU EN LECTURE...", msg, ACCENT,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    g_plot = oldPlot;
    g_wave = oldWave;
    g_cues = oldCues;
    g_selectedPath = oldSelectedPath;
    g_selectedLoad = oldLoading;
}

void Paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(hwnd, &ps);
    RECT full{};
    GetClientRect(hwnd, &full);
    int w = std::max(1L, full.right - full.left), h = std::max(1L, full.bottom - full.top);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
    HGDIOBJ previousBmp = SelectObject(dc, bitmap);
    RectFill(dc, full, BG);
    RECT toolbar{0, 0, w, 41};
    RectFill(dc, toolbar, PANEL);
    Line(dc, 0, 40, w, 40, BORDER);
    RECT title{22, 8, 170, 36};
    Text(dc, L"WAVECUE", title, LCD, DT_SINGLELINE | DT_LEFT | DT_VCENTER, g_bigFont);
    RECT playingLabel{22, 45, 174, 74};
    Text(dc, L"ACTUALLY PLAYING", playingLabel, SECTION_YELLOW, DT_SINGLELINE | DT_VCENTER);
    RECT playingFile{176, 45, std::max(177, w - 395), 74};
    Text(dc, g_playingPath.empty() ? L"Aucune lecture" : FileLabel(g_playingPath),
         playingFile, LCD, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    DrawPlayingWave(dc);
    DrawEnergyLamps(dc,g_playingPlot,g_playingWave?g_playingWave->energyScore:g_playingEnergy,g_playingWave?g_playingWave->k1:g_playingK1,g_playingWave?g_playingWave->variant:g_playingV4);
    Line(dc, 22, 242, w - 22, 242, BORDER);
    RECT selectedLabel{22, 249, 174, 278};
    Text(dc, L"SELECTED TRACK", selectedLabel, SECTION_YELLOW, DT_SINGLELINE | DT_VCENTER);
    RECT selectedFile{176, 249, std::max(177L, g_playlistClockLabel.left - 8), 278};
    Text(dc, g_selectedPath.empty() ? L"Aucun morceau selectionne" : FileLabel(g_selectedPath),
         selectedFile, LCD, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    DrawButtons(dc);
    const std::wstring clockValue = PlaylistClockText();
    const COLORREF clockColor = g_playlistPartial ? SECTION_YELLOW : LCD;
    const std::wstring clockTitle = g_playlistPartial ? L"PARTIAL TOTAL" : L"PLAYLIST TOTAL";
    if (g_playlistClockCompact) {
        Text(dc, clockTitle + L"  " + clockValue, g_playlistClockLabel, clockColor,
             DT_SINGLELINE | DT_RIGHT | DT_VCENTER | DT_END_ELLIPSIS);
    } else {
        Text(dc, clockTitle, g_playlistClockLabel, MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        Text(dc, clockValue, g_playlistClockValue, clockColor,
             DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS,
             g_playlistClock ? g_font : g_bigFont);
    }
    DrawDelaySlider(dc);
    DrawWave(dc);
    DrawEnergyLamps(dc,g_plot,g_wave?g_wave->energyScore:g_selectedEnergy,g_wave?g_wave->k1:g_selectedK1,g_wave?g_wave->variant:g_selectedV4);
    const auto cursor=CurrentCursor();
    const bool showNav=g_wave && cursor.cue>=0;
    // Starting at NAV is not a seek. Keep this display fallback out of cue placement.
    const bool openingNav=previewFromNav && wheelTarget<0 && cursor.cue<0 && cursor.pending>=0;
    const auto anchorMs=openingNav ? cursor.pending : -1;
    const bool showJump=g_wave && cursor.pending>=0 && anchorMs<0;
    if(g_wave && anchorMs>=0) {
        const int x=XAt(anchorMs);
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,RGB(76,255,126),3);
    }
    if(showJump) {
        const int x=XAt(cursor.pending);
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,RGB(32,118,255),3);
    }
    if(showNav) {
        const int x=XAt(cursor.cue);
        const bool listen=g_mode==ModePreview;
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,listen?PREVIEW_ORANGE:RGB(76,255,126),listen?2:3);
    }
    // Draw selected-track times over the waveform, including the moving cursor.
    if(g_wave && !g_wave->rms.empty()) {
        auto stamp=[&](const std::wstring& value,bool right) {
            SIZE size{};
            HGDIOBJ old=SelectObject(dc,g_font);
            GetTextExtentPoint32W(dc,value.c_str(),static_cast<int>(value.size()),&size);
            SelectObject(dc,old);
            const LONG x=right?g_plot.right-10-size.cx-6:g_plot.left+10;
            RECT label{x,g_plot.bottom-size.cy-10,x+size.cx+6,g_plot.bottom-8};
            RectFill(dc,label,RGB(22,23,29));
            Text(dc,value,label,MUTED,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        };
        stamp(TimeLabel(0),false);
        stamp(TimeLabel(PlotDuration()),true);
    }
    RECT status{30,h-44,footerStatusRight,h-6};
    std::wstring hint = DeletingMarker() ? L"DELETE : cliquez sur un repere. Cliquez de nouveau sur DELETE pour annuler."
        : g_mode == ModePreview ? L"PREVIEW : roulette pour naviguer, clic central ou Echap pour arreter."
        : g_mode == ModeSeek ? L"SEEK : cliquez sur ACTUALLY PLAYING pour deplacer la lecture."
        : g_mode == ModeSwitch ? L"SWITCH : cliquez sur SELECTED TRACK pour lancer ce morceau a cet instant."
        : g_mode == ModeStart ? L"Cliquez sur la waveform pour placer IN."
        : g_mode == ModeEnd ? L"Cliquez sur la waveform pour placer OUT."
        : g_mode==ModeLoopIn ? L"Cliquez pour placer LINK IN."
        : g_mode==ModeLoopOut ? L"Cliquez pour placer LINK OUT."
        : L"";
    constexpr UINT timeFlags=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS;
    // Keep NAV at the green anchor until the first headphone timestamp arrives.
    const auto navMs=showNav ? cursor.cue : anchorMs;
    if(showJump || navMs>=0) {
        // Reserve the same space for either label and anchor the fractional digit.
        RECT label=status, value=status;
        label.right=label.left+55;
        value.left=label.right+3;
        value.right=std::min(value.right,value.left+94);
        Text(dc,showJump?L"JUMP":L"NAV",label,LCD,timeFlags,g_bigFont);
        Text(dc,TimeLabel(showJump?cursor.pending:navMs),value,LCD,timeFlags|DT_RIGHT,g_bigFont);
    } else {
        Text(dc,hint.empty()?g_status:hint,status,MUTED,DT_WORDBREAK|DT_END_ELLIPSIS|DT_EDITCONTROL);
    }
    BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, previousBmp);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}
