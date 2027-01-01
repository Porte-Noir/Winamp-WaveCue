// Shared UI-thread headphone audition for the Wave Catalogue and Set Planner.
// Both tools use the existing waveform Player and explicit headphone endpoint.
constexpr UINT_PTR listPreviewTimer=3413;
constexpr int listPreviewColumnWidth=44;
bool ListPreviewPlaying(HWND owner,const std::wstring& path) {
    return owner && listPreview.owner==owner &&
        previewPlayer.status.load()==audition::Result::Playing &&
        _wcsicmp(listPreview.path.c_str(),path.c_str())==0;
}
void StopListPreview(HWND owner=nullptr) {
    if(!listPreview.owner || (owner && owner!=listPreview.owner))return;
    const HWND previousOwner=listPreview.owner,previousList=listPreview.list;
    listPreview={};
    previewPlayer.stop();
    if(IsWindow(previousOwner))KillTimer(previousOwner,listPreviewTimer);
    if(IsWindow(previousList))InvalidateRect(previousList,nullptr,TRUE);
}
enum class ListPreviewAction { Started, Stopped, NoOutput, TimerError };
ListPreviewAction ToggleListPreview(HWND owner,HWND list,const std::wstring& path) {
    if(ListPreviewPlaying(owner,path)){
        StopListPreview(owner);return ListPreviewAction::Stopped;
    }
    if(!wavecue::preview::can_open(path,previewEndpoint))return ListPreviewAction::NoOutput;
    if(g_mode==ModePreview){
        StopPreview(true);
        g_status=L"PREVIEW : arrete.";
        InvalidateRect(g_hwnd,nullptr,FALSE);
    }
    StopListPreview();
    if(!owner || !list || !SetTimer(owner,listPreviewTimer,100,nullptr))
        return ListPreviewAction::TimerError;
    listPreview={owner,list,path};
    previewPlayer.start(path,previewEndpoint,0,true);
    InvalidateRect(list,nullptr,TRUE);
    return ListPreviewAction::Started;
}
std::optional<audition::Result> PollListPreview(HWND owner) {
    if(!owner || listPreview.owner!=owner)return {};
    const auto state=previewPlayer.status.load();
    if(state==audition::Result::Playing)return {};
    StopListPreview(owner);
    return state;
}
const wchar_t* ListPreviewStartError(ListPreviewAction action) {
    if(action==ListPreviewAction::NoOutput)return L"Preview: choose a headphone output in Audio Preview.";
    if(action==ListPreviewAction::TimerError)return L"Preview timer unavailable.";
    return nullptr;
}
const wchar_t* ListPreviewResultError(audition::Result state) {
    if(state==audition::Result::OutputError)return L"Preview: headphone output unavailable.";
    if(state==audition::Result::FileError)return L"Preview: unable to open, read duration or seek in the file.";
    return nullptr;
}
// Native small images are transparent and follow the list's item redraw, so
// the icon does not depend on a symbol font being installed on Windows 7.
HIMAGELIST CreateListPreviewIcons(HWND list,COLORREF inkColor=RGB(0,219,0)) {
    // The native report list leaves a small leading inset before its image.
    // Centre the same glyph in both 44px cells, allowing for the native inset.
    constexpr int iconWidth=listPreviewColumnWidth-8,iconHeight=14;
    constexpr int center=iconWidth/2;
    const COLORREF mask=inkColor==RGB(255,0,255)?RGB(0,255,255):RGB(255,0,255);
    HIMAGELIST images=ImageList_Create(iconWidth,iconHeight,ILC_COLOR24|ILC_MASK,2,0);
    HDC screen=GetDC(list);
    HDC dc=screen?CreateCompatibleDC(screen):nullptr;
    HBITMAP bitmap=screen?CreateCompatibleBitmap(screen,iconWidth,iconHeight):nullptr;
    HBRUSH background=CreateSolidBrush(mask),ink=CreateSolidBrush(inkColor);
    bool ok=images && dc && bitmap && background && ink;
    if(ok){
        HGDIOBJ oldBitmap=SelectObject(dc,bitmap);
        HGDIOBJ oldBrush=SelectObject(dc,ink);
        HGDIOBJ oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
        RECT area{0,0,iconWidth,iconHeight};
        FillRect(dc,&area,background);
        POINT triangle[]={{center-5,2},{center+5,7},{center-5,12}};
        Polygon(dc,triangle,3);
        // Deselect before copying the bitmap into the image list.
        SelectObject(dc,oldBitmap);
        ok=ImageList_AddMasked(images,bitmap,mask)==0;
        SelectObject(dc,bitmap);
        FillRect(dc,&area,background);
        RECT square{center-5,2,center+5,12};
        FillRect(dc,&square,ink);
        SelectObject(dc,oldBitmap);
        if(ok)ok=ImageList_AddMasked(images,bitmap,mask)==1;
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    }
    if(background)DeleteObject(background);
    if(ink)DeleteObject(ink);
    if(bitmap)DeleteObject(bitmap);
    if(dc)DeleteDC(dc);
    if(screen)ReleaseDC(list,screen);
    if(!ok && images){ImageList_Destroy(images);images=nullptr;}
    return images;
}

// The entire preview cell is a button, including the transparent padding.
// Native subitem hit testing may report only the small image/label as an item.
int ListPreviewHitRow(HWND list,int subitem,POINT point) {
    HWND header=ListView_GetHeader(list);
    RECT column{},client{};
    if(!header || !Header_GetItemRect(header,subitem,&column) ||
       !GetClientRect(list,&client))return -1;
    MapWindowPoints(header,list,reinterpret_cast<POINT*>(&column),2);
    if(!PtInRect(&client,point) || point.x<column.left || point.x>=column.right ||
       point.y<column.bottom)return -1;
    const int top=ListView_GetTopIndex(list);
    RECT first{};
    if(top<0 || !ListView_GetItemRect(list,top,&first,LVIR_BOUNDS) ||
       point.y<first.top || first.bottom<=first.top)return -1;
    const int row=top+(point.y-first.top)/(first.bottom-first.top);
    RECT item{};
    return row>=0 && row<ListView_GetItemCount(list) && ListView_GetItemRect(list,row,&item,LVIR_BOUNDS) &&
        point.y>=item.top && point.y<item.bottom?row:-1;
}
