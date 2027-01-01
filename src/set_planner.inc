// WaveCue Set Planner - private, in-memory planning surface.
// Included inside gen_wavecue.cpp's anonymous namespace, after cache helpers.
// Planning is private until Export to Winamp is explicitly confirmed.
#include "planner_levels.hpp"
constexpr int SP_IMPORT=3101, SP_SORT=3102, SP_SORT_SEL=3103, SP_UP=3104,
 SP_DOWN=3105, SP_REMOVE=3106, SP_PLUS2=3107, SP_MINUS2=3108,
 SP_PLUS7=3109, SP_MINUS7=3110, SP_END=3111, SP_UNDO=3112,
 SP_FIND=3113, SP_EXPORT=3114, SP_GOOFY=3115, SP_SMOOTH=3116, SP_LIVE=3117;
constexpr int SP_LIST=3190, SP_PREVIEW_COL=8;
using wavecue::sort::PlannerRow;
using wavecue::sort::SpNumber;
using wavecue::sort::SpKey;
HWND spWindow=nullptr, spList=nullptr, spTrackNumber=nullptr,spHint=nullptr;
bool spPreviewPressed=false;
// Tiny masked Play/Stop pairs, one for each transition/lock color.
std::vector<std::pair<COLORREF,HIMAGELIST>> spPreviewPalettes;
constexpr const wchar_t* spHintText=
    L"Click Target to cycle Low / Medium / High / clear. Targets take priority; locks and manual jumps are preserved.";
constexpr UINT_PTR SP_NUMBER_TIMER=3192;
std::vector<PlannerRow> spRows, spUndo;
std::vector<int> spTargets,spPriorTargets;
void SpLevels(){
    std::vector<double> known;
    size_t count=0;
    bool active=true;
    for(auto& row:spRows){
        if(row.type==2)active=false;
        if(row.type)continue;
        ++count;row.level=0;row.energyWarning=false;
        if(active)if(auto score=row.plannerEnergy())known.push_back(*score);
    }
    spTargets.resize(count,0);
    if(known.empty())return;
    const planner_levels::Reference reference(known);
    for(auto& row:spRows){
        if(row.type==2)break;
        if(row.type)continue;
        const auto score=row.plannerEnergy();
        if(!score)continue;
        const auto rating=reference.rate(*score);
        row.level=rating.level;
        row.energyWarning=rating.warning;
    }
}
bool spHasUndo=false;
bool spGoofy=false,spSmooth=false,spLive=false;
liveplan::Snapshot spLiveBase;
bool SpLiveAnchor(int row) { return spLive && row==0; }
bool SpLiveMessage(const wchar_t* message) {
    MessageBoxW(spWindow,message,L"WaveCue - Live",MB_OK|MB_ICONINFORMATION);
    return false;
}
// Read the actual filename as well as the selected playback position: the
// Playlist Editor selection does not determine what the decoder is playing.
bool SpLiveMatches(int count,int index,const std::wstring& anchor) {
    if(!g_winamp || !IsWindow(g_winamp) || index<0 || index>=count)return false;
    auto state=SendMessageW(g_winamp,WM_WA_IPC,0,IPC_ISPLAYING);
    if(state!=1 && state!=3)return false;
    if(SendMessageW(g_winamp,WM_WA_IPC,0,250 /* IPC_GET_SHUFFLE */))return false;
    if(SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH)!=count ||
       SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTPOS)!=index)return false;
    const auto raw=SendMessageW(g_winamp,WM_WA_IPC,0,3031 /* IPC_GET_PLAYING_FILENAME */);
    if(raw==0 || raw==-1 || (UINT_PTR)raw<65536)return false;
    auto* playing=reinterpret_cast<const wchar_t*>(raw);
    return playing && *playing && !_wcsicmp(playing,anchor.c_str()) &&
        !_wcsicmp(PlaylistPath(index).c_str(),anchor.c_str());
}
liveplan::Snapshot SpReadLiveSnapshot() {
    liveplan::Snapshot snap;
    if(!g_winamp || !IsWindow(g_winamp))return snap;
    int count=(int)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH);
    int index=(int)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTPOS);
    if(index<0 || index>=count || count>10000)return snap;
    auto anchor=PlaylistPath(index);
    if(anchor.empty() || !SpLiveMatches(count,index,anchor))return snap;
    snap.paths.reserve(count);
    for(int i=0;i<count;++i)snap.paths.push_back(PlaylistPath(i));
    if(!SpLiveMatches(count,index,anchor) || snap.paths[index]!=anchor)return {};
    snap.current=index;return snap;
}

HFONT spBoldFont=nullptr;
bool spRendering=false;
int spDragFrom=-1;

int SpSelectedFirst() {
    return spList ? ListView_GetNextItem(spList,-1,LVNI_SELECTED) : -1;
}
void SpSnapshot() { spUndo=spRows; spPriorTargets=spTargets; spHasUndo=true; }
bool SpInReserve(int pos) {
    for(int i=0;i<pos && i<(int)spRows.size();++i)
        if(spRows[i].type==2) return true;
    return false;
}
// Manual transition feedback deliberately follows the reference harmony rules.
// The automatic ordering below uses separate, DJ-specific preferences.
int SpHarmonicQuality(int index) {
    if(index<0 || index>=(int)spRows.size() || spRows[index].type!=0) return -1;
    if(SpInReserve(index)) return -1;
    const int cur=SpNumber(spRows[index].key);
    if(cur<0) return -1;
    // Compare against the last analysed song. Silent separators and
    // unanalysed tracks remain visible but do not interrupt the harmonic chain.
    // Preserve an explicit break marker even when unknown tracks intervene.
    int p=index-1, jump=0;
    bool hasBreak=false;
    while(p>=0) {
        const PlannerRow& prior=spRows[p];
        if(prior.type==2) return -1; // never bridge End of Playlist
        if(prior.type==1 && !hasBreak) {
            jump=prior.jump;
            hasBreak=true;
        }
        if(prior.type==0 && SpNumber(prior.key)>0) break;
        --p;
    }
    if(p<0) return -1;
    return wavecue::planner::harmonic_quality(SpKey(&spRows[p]),SpKey(&spRows[index]),jump);
}
// A good harmonic transition with excessive tempo separation is yellow,
// not green. Red harmonic transitions remain red regardless of BPM.
// Compare measured tempos first, then half/double interpretations.
// Prefer the original whenever its gap is inside the soft compatibility
// window. Otherwise accept a musically equivalent half/double pulse.
int SpQuality(int index) {
    const int harmonic=SpHarmonicQuality(index);
    if(harmonic!=2 || spRows[index].bpm<=0) return harmonic;
    // Follow the latest known BPM across intervening tracks without tempo
    // metadata; break and reserve markers remain section boundaries.
    const PlannerRow* previousKey=nullptr;
    const PlannerRow* previousTempo=nullptr;
    for(int p=index-1;p>=0;--p) {
        const PlannerRow& prior=spRows[p];
        if(prior.type==2 || prior.type==1) break;
        if(prior.type!=0) continue;
        if(!previousKey && SpNumber(prior.key)>0) previousKey=&prior;
        if(!previousTempo && prior.bpm>0) previousTempo=&prior;
        if(previousKey && previousTempo) break;
    }
    return wavecue::planner::tempo_quality(harmonic,SpKey(previousKey),
        previousTempo?previousTempo->bpm:-1,SpKey(&spRows[index]),spRows[index].bpm);
}
std::wstring SpBreakStatus(int index) {
    if(index<0 || index>=(int)spRows.size() || spRows[index].type!=1)
        return L"";
    int prior=index-1;
    while(prior>=0 && spRows[prior].type==0 &&
          SpNumber(spRows[prior].key)<0) --prior;
    int next=index+1;
    while(next<(int)spRows.size() && spRows[next].type==0 &&
          SpNumber(spRows[next].key)<0) ++next;
    if(prior<0 || next>=(int)spRows.size() ||
       spRows[prior].type!=0 || spRows[next].type!=0 ||
       SpNumber(spRows[prior].key)<0 || SpNumber(spRows[next].key)<0)
        return L"BREAK --";
    return wavecue::planner::break_matches(SpKey(&spRows[prior]),SpKey(&spRows[next]),spRows[index].jump)
        ? L"BREAK OK" : L"BREAK !";
}
void SpUpdateTrackNumber();
bool SpPreviewRow(int row) {
    return row>=0 && row<int(spRows.size()) && !spRows[row].type &&
        !spRows[row].path.empty() && spRows[row].path.find(L"://")==std::wstring::npos;
}
HIMAGELIST SpPreviewPalette(COLORREF color) {
    for(const auto& entry:spPreviewPalettes)
        if(entry.first==color)return entry.second;
    HIMAGELIST icons=CreateListPreviewIcons(spList,color);
    spPreviewPalettes.emplace_back(color,icons);
    return icons;
}
void SpPreviewIcon(HDC dc,int row,COLORREF color) {
    if(!SpPreviewRow(row))return;
    RECT cell{};
    if(!ListView_GetSubItemRect(spList,row,SP_PREVIEW_COL,LVIR_BOUNDS,&cell))return;
    const int saved=SaveDC(dc);
    if(!saved)return;
    IntersectClipRect(dc,cell.left,cell.top,cell.right,cell.bottom);
    const bool playing=ListPreviewPlaying(spWindow,spRows[row].path);
    // Use the same masked bitmap path already validated in both tools.
    // The GDI DC_BRUSH tint could render black on classic buffered ListViews.
    int width=0,height=0;
    HIMAGELIST icons=SpPreviewPalette(color);
    if(icons && ImageList_GetIconSize(icons,&width,&height)){
        const int x=cell.left+(cell.right-cell.left-width)/2;
        const int y=cell.top+(cell.bottom-cell.top-height)/2;
        ImageList_Draw(icons,playing?1:0,dc,x,y,ILD_TRANSPARENT);
    } else {
        SetTextColor(dc,color);SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,playing?L"■":L"▶",1,&cell,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    }
    RestoreDC(dc,saved);
}
// Target and Energy share the track color. Keep the level for warning placement.
struct SpCellColors {
    COLORREF row;
    int energy;
    bool warning;
};
std::vector<SpCellColors> spCellColors;
// Pixel-aligned 16 x 15 warning lens. The mask keeps the current selection
// background transparent outside the dark outline, including high contrast.
void SpWarningIcon(HDC dc,int item) {
    RECT cell{};
    if(!ListView_GetSubItemRect(spList,item,7,LVIR_BOUNDS,&cell))return;
    const int height=int(cell.bottom-cell.top);
    if(height<13)return;
    const int saved=SaveDC(dc);
    if(!saved)return;
    if(spBoldFont)SelectObject(dc,spBoldFont);
    const bool high=spCellColors[item].energy==3;
    SIZE extent{};
    if(!GetTextExtentPoint32W(dc,high?L"High":L"Low",high?4:3,&extent)){
        RestoreDC(dc,saved);return;
    }
    // Report view has a six-pixel text inset. Keep a four-pixel gap
    // after the measured word, regardless of the Energy column width.
    const int x=int(cell.left)+6+int(extent.cx)+4;
    const int y=int(cell.top)+(height-15)/2;
    if(x+16>cell.right){RestoreDC(dc,saved);return;}
    struct Icon { DWORD mask[240]{}, color[240]{}; };
    static const Icon icon=[](){
        constexpr const char* rows[]={
            "      .##.      ",
            "      #++#      ",
            "     .+@@+.     ",
            "     #@@@@#     ",
            "    .+@!!@+.    ",
            "    #@@!!@@#    ",
            "   .+@@!!@@+.   ",
            "   #@@@!!@@@#   ",
            "  .+@@@!!@@@+.  ",
            "  #@@@@@@@@@@#  ",
            " .+@@@@!!@@@@+. ",
            " #@@@@@!!@@@@@# ",
            ".+@@@@@@@@@@@@+.",
            ".#++++++++++++#.",
            " .############. "
        };
        Icon out{};
        for(int j=0;j<15;++j)for(int i=0;i<16;++i){
            const char p=rows[j][i];
            const int n=j*16+i;
            out.mask[n]=(p==' ')?0x00ffffffu:0u;
            out.color[n]=p=='@'?0x00fff348u-DWORD(j)*0x00000304u:
                p=='+'?0x00df9d16u:p=='!'?0x00171004u:
                p=='#'?0x00302008u:0u;
        }
        return out;
    }();
    BITMAPINFO bmi{};
    auto& h=bmi.bmiHeader;
    h.biSize=sizeof(h);h.biWidth=16;h.biHeight=-15;
    h.biPlanes=1;h.biBitCount=32;h.biCompression=BI_RGB;
    IntersectClipRect(dc,cell.left,cell.top,cell.right,cell.bottom);
    StretchDIBits(dc,x,y,16,15,0,0,16,15,icon.mask,&bmi,DIB_RGB_COLORS,SRCAND);
    StretchDIBits(dc,x,y,16,15,0,0,16,15,icon.color,&bmi,DIB_RGB_COLORS,SRCPAINT);
    RestoreDC(dc,saved);
}
void SpRender(int focus=-1,bool followMove=false) {
    if(!spList || !IsWindow(spList)) return;
    // ListView_DeleteAllItems resets its scroll position. Remember the
    // visible region before rebuilding so edits do not jump the viewport.
    if(spRendering) return;
    // Moving, locking or retargeting the same track must not change playback.
    // If the auditioned path was removed, stop rather than leave hidden audio.
    if(spWindow && listPreview.owner==spWindow &&
       std::none_of(spRows.begin(),spRows.end(),[](const PlannerRow& row){
           return !row.type && _wcsicmp(row.path.c_str(),listPreview.path.c_str())==0;
       }))StopListPreview(spWindow);
    spRendering=true;
    SpLevels();
    const int previousTop=ListView_GetTopIndex(spList);
    RECT itemRect{};
    int rowHeight=0;
    if(ListView_GetItemCount(spList)>0 &&
       ListView_GetItemRect(spList,0,&itemRect,LVIR_BOUNDS))
        rowHeight=itemRect.bottom-itemRect.top;
    if(rowHeight<=0) rowHeight=20;
    SendMessageW(spList,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(spList);
    spCellColors.clear();spCellColors.reserve(spRows.size());
    int i=0, trackNumber=0;
    for(const auto& row:spRows) {
        std::wstring title=row.type==2 ? L"=== END OF PLAYLIST / RESERVE BELOW ===" :
            row.type==1 ? (L"=== HARMONIC BREAK "+std::wstring(row.jump>0?L"+":L"")+
                             std::to_wstring(row.jump)+L" ===") : row.title;
        LVITEMW item{};
        item.mask=LVIF_TEXT; item.iItem=i; item.pszText=const_cast<wchar_t*>(title.c_str());
        ListView_InsertItem(spList,&item);
        // Set the empty icon cell with the Unicode message directly.
        // This avoids the MSVC common-control macro's handling of a string literal.
        wchar_t previewText[1]={};
        LVITEMW previewItem{};
        previewItem.iSubItem=SP_PREVIEW_COL;previewItem.pszText=previewText;
        SendMessageW(spList,LVM_SETITEMTEXTW,static_cast<WPARAM>(i),reinterpret_cast<LPARAM>(&previewItem));
        // Count real playlist entries only; planner-only markers have no track number.
        // Keep the ListView index separate for editing, selection and sorting.
        std::wstring n=row.type==0?std::to_wstring(++trackNumber):L"";
        if(!row.type){
            const wchar_t* labels[]={L"",L"Low",L"Medium",L"High"};
            std::wstring target=labels[spTargets[trackNumber-1]];
            std::wstring level=row.level?labels[row.level]:L"--";
            ListView_SetItemText(spList,i,6,target.data());
            ListView_SetItemText(spList,i,7,level.data());
        }
        ListView_SetItemText(spList,i,1,const_cast<wchar_t*>(n.c_str()));
        std::wstring bpm=row.bpm>0?std::to_wstring(row.bpm):L"--";
        ListView_SetItemText(spList,i,2,const_cast<wchar_t*>(bpm.c_str()));
        ListView_SetItemText(spList,i,3,const_cast<wchar_t*>(row.key.c_str()));
        const bool inReserve=SpInReserve(i);
        const int quality=row.type==0 && !inReserve?SpQuality(i):-1;
        const COLORREF rowColor=SpLiveAnchor(i)?RGB(110,230,210):row.locked?ENERGY_LOW_BLUE:
            quality==2?RGB(0,219,0):quality==1?RGB(255,255,0):
            quality==0?RGB(218,2,2):RGB(199,213,200);
        spCellColors.push_back({rowColor,row.type?0:row.level,row.energyWarning});
        std::wstring status=row.type==2?L"RESERVE":row.type==1?SpBreakStatus(i):
          inReserve?L"UNSORTED":quality==2?L"GREEN":
          quality==1?L"YELLOW":quality==0?L"RED":L"--";
        ListView_SetItemText(spList,i,4,const_cast<wchar_t*>(status.c_str()));
        std::wstring lock=SpLiveAnchor(i)?L"LIVE":row.locked?L"LOCKED":L"";
        ListView_SetItemText(spList,i,5,const_cast<wchar_t*>(lock.c_str()));
        ++i;
    }
    if(focus>=0 && focus<(int)spRows.size())
        ListView_SetItemState(spList,focus,LVIS_SELECTED|LVIS_FOCUSED,
                             LVIS_SELECTED|LVIS_FOCUSED);
    // Restore the viewport after setting selection. Selecting items can
    // itself scroll the control, especially near the bottom of the window.
    // Re-enable painting before scrolling: LVM_SCROLL while redraw is
    // disabled can leave stale row fragments in classic Windows ListViews.
    SendMessageW(spList,WM_SETREDRAW,TRUE,0);
    const int currentTop=ListView_GetTopIndex(spList);
    if(previousTop!=currentTop)
        ListView_Scroll(spList,0,(previousTop-currentTop)*rowHeight);
    // Only Up/Down or a drag should follow the moved row, and even then
    // scrolling is needed solely when the destination leaves the viewport.
    if(followMove && focus>=0 && focus<(int)spRows.size()) {
        const int first=ListView_GetTopIndex(spList);
        const int visible=std::max(1,ListView_GetCountPerPage(spList));
        if(focus<first || focus>=first+visible)
            ListView_EnsureVisible(spList,focus,FALSE);
    }
    // Force a complete repaint after the reorder rather than relying on
    // Win32's partial scroll optimizations, which left visual artifacts.
    RedrawWindow(spList,nullptr,nullptr,
        RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN|RDW_UPDATENOW);
    spRendering=false;
    SpUpdateTrackNumber();
}
// Yes skips only later incoming copies. No keeps them all. Cancel aborts the
// import. The first occurrence is preserved (including the Live anchor).
bool spDuplicateReview=false;
bool SpReviewDuplicates(const std::vector<PlannerRow>& existing,std::vector<PlannerRow>& incoming){
    std::vector<std::wstring> known,paths;
    for(const auto& row:existing)if(!row.type)known.push_back(row.path);
    for(const auto& row:incoming)paths.push_back(row.type?L"":row.path);
    const auto less=[](const std::wstring& a,const std::wstring& b){
        return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
    };
    const auto duplicates=wavecue::duplicates::mark(known,paths,less);
    const auto count=std::count(duplicates.begin(),duplicates.end(),1);
    if(!count)return true;
    spDuplicateReview=true;
    const int answer=MessageBoxW(spWindow,L"Set Planner detected duplicate tracks. Do you want to keep them?",
        L"WaveCue - Set Planner",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);
    spDuplicateReview=false;
    if(answer!=IDYES && answer!=IDNO)return false;
    if(answer==IDNO){
        std::vector<PlannerRow> kept;kept.reserve(incoming.size()-count);
        for(size_t i=0;i<incoming.size();++i)if(!duplicates[i])kept.push_back(std::move(incoming[i]));
        incoming=std::move(kept);
    }
    return true;
}
bool SpImport(bool live) {
    if(!g_winamp || !IsWindow(g_winamp)) return false;
    auto snap=live?SpReadLiveSnapshot():liveplan::Snapshot{};
    if(live && !snap.valid())
        return SpLiveMessage(L"Start a track with Shuffle off before importing Live.");
    const int total=live?(int)snap.paths.size():
        std::max(0,(int)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH));
    const int first=live?snap.current:0;
    if(live && total-first>2000)
        return SpLiveMessage(L"Live import supports up to 2000 remaining tracks. The current plan is unchanged.");
    std::vector<PlannerRow> imported;
    for(int i=first;i<total && i-first<2000;++i) {
        PlannerRow row;
        row.path=live?snap.paths[i]:PlaylistPath(i);
        row.originalIndex=i;
        row.locked=live && i==first;
        auto* p=reinterpret_cast<const wchar_t*>(
          SendMessageW(g_winamp,WM_WA_IPC,(WPARAM)i,213 /* IPC_GETPLAYLISTTITLEW */));
        if(p) row.title=p;
        if(row.title.empty()) row.title=row.path.empty()?L"(Untitled)":row.path;
        FileStamp stamp{};
        if(!row.path.empty() && ReadFileStamp(row.path,stamp)) {
            Task task{row.path,stamp};
            ReadEnergy(task,row.rawEnergy,&row.promotion);
            int key=-2,bpm=-2;
            ReadTrackMetadata(task,key,bpm);
            if(key>=0) row.key=harmonic::Camelot(key);
            if(bpm>=80) {
                row.bpm=bpm;
                if(ReadBpmChoice(row.path))
                    row.bpm=bpm>=110?bpm/2:bpm*2;
            }
        }
        imported.push_back(std::move(row));
    }
    if(!SpReviewDuplicates({},imported))return false;
    if(live && !snap.same(SpReadLiveSnapshot()))
        return SpLiveMessage(L"Playback or playlist changed during import. Please refresh Live.");
    if(live || spLive){spHasUndo=false;spUndo.clear();spPriorTargets.clear();}
    else SpSnapshot();
    spRows=std::move(imported);spTargets.clear();
    spLive=live;spLiveBase=std::move(snap);
    if(spWindow) {
        SendDlgItemMessageW(spWindow,SP_LIVE,BM_SETCHECK,live?BST_CHECKED:BST_UNCHECKED,0);
        SetWindowTextW(spWindow,live?L"WaveCue - Set Planner (Live)":L"WaveCue - Set Planner (Sandbox)");
        SetDlgItemTextW(spWindow,SP_EXPORT,live?L"Export Live":L"Export to Winamp");
    }
    // Import preserves the Playlist Editor order, including silent separators
    // and tracks without analysis. Reserve is populated only by Sort All.
    SpRender(live?0:-1);
    if(live && spList)ListView_EnsureVisible(spList,0,FALSE);
    return true;
}
// Live position is read from the current Winamp playlist, never the Planner order.
// Read-only: no modal dialogs, playlist mutations, or synthesized input.
int SpCurrentWinampPosition(const PlannerRow& row) {
    if(row.type!=0 || row.path.empty() || !g_winamp || !IsWindow(g_winamp)) return -1;
    const int count=std::max(0,(int)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH));
    // Original occurrence wins if still present; otherwise find the path afresh.
    if(row.originalIndex>=0 && row.originalIndex<count &&
       _wcsicmp(PlaylistPath(row.originalIndex).c_str(),row.path.c_str())==0)
        return row.originalIndex;
    for(int i=0;i<count;++i)
        if(_wcsicmp(PlaylistPath(i).c_str(),row.path.c_str())==0) return i;
    return -1;
}
void SpUpdateTrackNumber() {
    if(spRendering || !spTrackNumber || !IsWindow(spTrackNumber)) return;
    int selected=spList?ListView_GetNextItem(spList,-1,LVNI_FOCUSED):-1;
    if(selected<0 || selected>=(int)spRows.size() ||
       !(ListView_GetItemState(spList,selected,LVIS_SELECTED)&LVIS_SELECTED))
        selected=SpSelectedFirst();
    std::wstring value=L"--";
    if(selected>=0 && selected<(int)spRows.size()) {
        const int i=SpCurrentWinampPosition(spRows[selected]);
        if(i>=0) value=std::to_wstring(i+1);
    }
    wchar_t previous[40]{};
    GetWindowTextW(spTrackNumber,previous,40);
    if(value!=previous) SetWindowTextW(spTrackNumber,value.c_str());
}
// Move only through unlocked slots. Locked tracks remain at their exact
// indices while other tracks can travel across them, with either control.
int SpNextUnlocked(int from,int direction) {
    for(int i=from+direction;i>=0 && i<(int)spRows.size();i+=direction)
        if(!spRows[i].locked) return i;
    return -1;
}
bool SpMoveAcrossLocks(int source,int target) {
    if(source<0 || source>=(int)spRows.size() ||
       target<0 || target>=(int)spRows.size() ||
       source==target || spRows[source].locked) return false;
    const int direction=target>source?1:-1;
    // When dropped directly over a locked song, go to the first movable
    // slot on the opposite side of the lock, in the drag direction.
    if(spRows[target].locked) {
        int candidate=target;
        while(candidate>=0 && candidate<(int)spRows.size() &&
              spRows[candidate].locked) candidate+=direction;
        if(candidate<0 || candidate>=(int)spRows.size()) return false;
        target=candidate;
    }
    if(source==target) return false;
    SpSnapshot();
    int current=source;
    while(current!=target) {
        const int next=SpNextUnlocked(current,direction);
        if(next<0 || (direction>0 && next>target) ||
                     (direction<0 && next<target)) break;
        std::swap(spRows[current],spRows[next]);
        current=next;
    }
    SpRender(current,true);
    return true;
}
void SpMove(int direction) {
    if(!spList || spRows.empty()) return;
    const int n=(int)spRows.size();
    std::vector<unsigned char> selected(n,0);
    int count=0;
    for(int i=-1;(i=ListView_GetNextItem(spList,i,LVNI_SELECTED))!=-1;) {
        if(i>=0 && i<n) {selected[i]=1;++count;}
    }
    if(!count) return;
    // A single click keeps the familiar behavior. For multi-selection, move
    // all selected unlocked rows one available slot, preserving their order.
    // Locked rows never move, even if they are selected.
    if(count==1) {
        const int source=SpSelectedFirst();
        if(source<0 || spRows[source].locked) return;
        const int target=SpNextUnlocked(source,direction);
        if(target>=0) SpMoveAcrossLocks(source,target);
        return;
    }
    std::vector<int> available;
    for(int i=0;i<n;++i) if(!spRows[i].locked) available.push_back(i);
    bool canMove=false;
    if(direction<0) {
        for(int k=1;k<(int)available.size();++k)
            if(selected[available[k]] && !selected[available[k-1]]) {canMove=true;break;}
    } else {
        for(int k=0;k+1<(int)available.size();++k)
            if(selected[available[k]] && !selected[available[k+1]]) {canMove=true;break;}
    }
    if(!canMove) return;
    SpSnapshot();
    if(direction<0) {
        for(int k=1;k<(int)available.size();++k) {
            const int from=available[k],to=available[k-1];
            if(selected[from] && !selected[to]) {
                std::swap(spRows[from],spRows[to]);
                std::swap(selected[from],selected[to]);
            }
        }
    } else {
        for(int k=(int)available.size()-2;k>=0;--k) {
            const int from=available[k],to=available[k+1];
            if(selected[from] && !selected[to]) {
                std::swap(spRows[from],spRows[to]);
                std::swap(selected[from],selected[to]);
            }
        }
    }
    SpRender();
    int first=-1;
    for(int i=0;i<n;++i) if(selected[i]) {
        ListView_SetItemState(spList,i,LVIS_SELECTED,LVIS_SELECTED);
        if(first<0) first=i;
    }
    if(first>=0) {
        ListView_SetItemState(spList,first,LVIS_FOCUSED,LVIS_FOCUSED);
        ListView_EnsureVisible(spList,first,FALSE);
    }
    SpUpdateTrackNumber();
}
void SpRemoveSelected() {
    if(!spList || spRows.empty()) return;
    std::vector<int> selected;
    for(int i=-1;(i=ListView_GetNextItem(spList,i,LVNI_SELECTED))!=-1;)
        if(i>=0 && i<(int)spRows.size() && !SpLiveAnchor(i)) selected.push_back(i);
    if(selected.empty()) return;
    const int focus=selected.front();
    SpSnapshot();
    // Remove in reverse so the indices remain valid. A lock protects
    // sorting and dragging; an explicit Remove is allowed.
    for(auto it=selected.rbegin();it!=selected.rend();++it)
        spRows.erase(spRows.begin()+*it);
    SpRender(spRows.empty()?-1:std::min(focus,(int)spRows.size()-1));
}
void SpInsert(int type,int jump=0) {
    int selected=SpSelectedFirst();
    if(selected<0) selected=(int)spRows.size()-1;
    if(type==2) {
        for(const auto& r:spRows) if(r.type==2) return;
    }
    SpSnapshot();
    PlannerRow row;row.type=type;row.jump=jump;
    spRows.insert(spRows.begin()+selected+1,std::move(row));
    SpRender(selected+1);
}
// Worker owns its input and output; all Winamp/UI operations stay here.
struct SpSortJob {
    std::vector<PlannerRow> original, result;
    std::vector<int> targets;
    std::vector<bool> selection;
    bool selectionOnly=false,goofy=false,smooth=false,failed=false;
    wavecue::sort::Progress progress;
    std::atomic<bool> done{false};
    std::thread worker;
};
std::unique_ptr<SpSortJob> spSortJob;
HWND spProgress=nullptr;
constexpr UINT_PTR SP_SORT_TIMER=3193;
constexpr int SP_PROGRESS=3194;
void SpBusy(bool busy) {
    if(busy && spWindow)StopListPreview(spWindow);
    for(int id:{SP_IMPORT,SP_SORT,SP_SORT_SEL,SP_UNDO,SP_GOOFY,SP_SMOOTH,SP_LIVE,
                SP_EXPORT,SP_UP,SP_DOWN,SP_REMOVE,SP_PLUS2,SP_MINUS2,SP_PLUS7,SP_MINUS7,SP_END,SP_LIST})
        EnableWindow(GetDlgItem(spWindow,id),!busy);
    if(spProgress){
        ShowWindow(spProgress,busy?SW_SHOW:SW_HIDE);
        if(busy){SetWindowPos(spProgress,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            InvalidateRect(spProgress,nullptr,FALSE);UpdateWindow(spProgress);}
    }
}
void SpPaintProgress(const DRAWITEMSTRUCT& d){
    HDC dc=d.hDC;
    FillRect(dc,&d.rcItem,(HBRUSH)GetStockObject(BLACK_BRUSH));
    if(!spSortJob)return;
    const auto& p=spSortJob->progress;
    const int percent=std::clamp(p.percent.load(),0,100);
    const wchar_t* stages[]={L"Sorting tracks",L"Refining transitions",L"Checking alternative order"};
    const int saved=SaveDC(dc);
    if(!saved)return;
    SetBkMode(dc,TRANSPARENT);
    if(spBoldFont)SelectObject(dc,spBoldFont);
    const LONG cx=(d.rcItem.left+d.rcItem.right)/2,cy=(d.rcItem.top+d.rcItem.bottom)/2;
    RECT title{6,cy-37,2*cx-6,cy-10},subtitle{6,cy+10,2*cx-6,cy+35};
    SetTextColor(dc,RGB(255,222,75));
    DrawTextW(dc,p.cancel.load()?L"Cancelling...":stages[std::clamp(p.stage.load(),0,2)],-1,
        &title,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    RECT meter{cx-154,cy-7,cx+154,cy+7};
    DrawEdge(dc,&meter,EDGE_SUNKEN,BF_RECT);
    for(int i=0;i<38;++i){
        const LONG x=cx-151+i*8;
        RECT segment{x,cy-4,x+6,cy+4};
        RectFill(dc,segment,i<percent*38/100?RGB(0,235,0):RGB(0,50,0));
    }
    if(g_font)SelectObject(dc,g_font);
    SetTextColor(dc,RGB(0,235,0));
    auto detail=std::to_wstring(percent)+L"%   -   Esc to cancel";
    DrawTextW(dc,detail.c_str(),-1,&subtitle,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    RestoreDC(dc,saved);
}
void SpStopSort(){
    if(!spSortJob)return;
    spSortJob->progress.cancel=true;
    if(spSortJob->worker.joinable())spSortJob->worker.join();
    spSortJob.reset();
}
void SpFinishSort(){
    if(!spSortJob || !spSortJob->done.load())return;
    KillTimer(spWindow,SP_SORT_TIMER);
    auto job=std::move(spSortJob);
    if(job->worker.joinable())job->worker.join();
    SpBusy(false);
    if(job->progress.cancel.load())return;
    if(job->failed || job->result.empty()){
        MessageBoxW(spWindow,L"Sorting could not finish. The original order was kept.",L"WaveCue",MB_OK|MB_ICONWARNING);
        return;
    }
    // Smooth is an optimization preference, not a validity condition.
    // Keep the best complete order even when some energy jumps remain.
    SpSnapshot();
    spRows=std::move(job->result);
    SpRender();
}
void SpSort(bool selectionOnly){
    if(spSortJob || spRows.empty())return;
    SpLevels();
    auto job=std::make_unique<SpSortJob>();
    job->original=spRows;job->targets=spTargets;
    job->selection.assign(spRows.size(),!selectionOnly);
    if(selectionOnly){
        for(int i=-1;(i=ListView_GetNextItem(spList,i,LVNI_SELECTED))!=-1;)
            if(i<(int)job->selection.size())job->selection[i]=true;
    }
    bool movable=false;
    for(size_t i=0;i<spRows.size() && spRows[i].type!=2;++i)
        if(!spRows[i].type && !spRows[i].locked && job->selection[i]){movable=true;break;}
    if(!movable)return;
    job->selectionOnly=selectionOnly;job->goofy=spGoofy;job->smooth=spSmooth;
    spDragFrom=-1;if(GetCapture()==spWindow)ReleaseCapture();
    spSortJob=std::move(job);
    SpBusy(true);
    SetFocus(spWindow);
    if(!SetTimer(spWindow,SP_SORT_TIMER,80,nullptr)){
        SpStopSort();SpBusy(false);return;
    }
    try{
        auto* work=spSortJob.get();
        work->worker=std::thread([work]{
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            try{work->result=wavecue::sort::Compute(work->original,work->targets,work->selection,
                work->selectionOnly,work->goofy,work->smooth,work->progress);}
            catch(...){work->failed=true;}
            work->done=true;
        });
    }catch(...){
        KillTimer(spWindow,SP_SORT_TIMER);SpStopSort();SpBusy(false);
        MessageBoxW(spWindow,L"Unable to start sorting.",L"WaveCue",MB_OK|MB_ICONWARNING);
    }
}

void SpTogglePreview(int row) {
    if(spSortJob || spDuplicateReview || spRendering || !SpPreviewRow(row))return;
    const auto action=ToggleListPreview(spWindow,spList,spRows[row].path);
    const auto* error=ListPreviewStartError(action);
    if(spHint)SetWindowTextW(spHint,error?error:spHintText);
}
void SpPollPreview() {
    if(const auto state=PollListPreview(spWindow))
        if(const auto* error=ListPreviewResultError(*state))
            if(spHint)SetWindowTextW(spHint,error);
}
LRESULT CALLBACK SpListKeyboard(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,
                                  UINT_PTR id,DWORD_PTR) {
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
        spPreviewPressed=false;
        const int row=ListPreviewHitRow(hwnd,SP_PREVIEW_COL,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        if(SpPreviewRow(row)){
            // The preview button must not start a drag or toggle track locks.
            spPreviewPressed=true;SpTogglePreview(row);return 0;
        }
    }
    if(msg==WM_LBUTTONUP && spPreviewPressed){spPreviewPressed=false;return 0;}
    if(msg==WM_KEYDOWN && wp=='A' && (GetKeyState(VK_CONTROL)&0x8000)) {
        for(int i=0;i<(int)spRows.size();++i)
            ListView_SetItemState(hwnd,i,LVIS_SELECTED,LVIS_SELECTED);
        return 0;
    }
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(hwnd,SpListKeyboard,id);
    const LRESULT result=DefSubclassProc(hwnd,msg,wp,lp);
    // Repaint the custom glyphs after native scrolls without changing the
    // planner's established double-buffered drawing or selection behavior.
    if((msg==WM_MOUSEWHEEL || msg==WM_MOUSEHWHEEL || msg==WM_VSCROLL ||
        msg==WM_HSCROLL || msg==LVM_SCROLL || msg==LVM_ENSUREVISIBLE ||
        msg==WM_KEYDOWN) && IsWindowVisible(hwnd))
        InvalidateRect(hwnd,nullptr,FALSE);
    return result;
}
bool SpExportPathAvailable(const std::wstring& path) {
    if(path.empty()) return false;
    // Preserve stream URLs: their availability cannot be checked as a local file.
    if(path.find(L"://")!=std::wstring::npos) return true;
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES &&
           !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Native Playlist Editor IPC: unlike the main-window IPC, the message
// selector is wParam and the item index is lParam. This removes a playlist
// entry only (the same underlying operation used by Crop Selected).
struct SpLiveAdapter {
    HWND pe;
    std::wstring anchor;
    int64_t effectiveEnd;
    bool matches(int count,int current) const {return SpLiveMatches(count,current,anchor);}
    std::wstring path(int index) const {return PlaylistPath(index);}
    void enqueue(const std::wstring& path) const {
        struct EnqueueFileW {const wchar_t* filename;const wchar_t* title;int length;};
        EnqueueFileW e{path.c_str(),nullptr,-1};
        SendMessageW(g_winamp,WM_WA_IPC,(WPARAM)&e,1100 /* IPC_ENQUEUEFILEW */);
    }
    void erase(int index) const {
        SendMessageW(pe,WM_WA_IPC,104 /* IPC_PE_DELETEINDEX */,index);
    }
    bool ready_to_crop() const {
        if(SendMessageW(g_winamp,WM_WA_IPC,0,IPC_ISPLAYING)==3)return true;
        const auto position=(int64_t)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETOUTPUTTIME);
        return position>=0 && effectiveEnd-position>=20000;
    }
};
void SpExportLive(HWND hwnd) {
    if(!spLiveBase.valid() || spRows.empty() || spRows[0].type ||
       !spRows[0].locked || spRows[0].path!=spLiveBase.paths[spLiveBase.current]) {
        SpLiveMessage(L"Live anchor is invalid. Refresh Live before exporting.");return;
    }
    if(!spLiveBase.same(SpReadLiveSnapshot())){
        SpLiveMessage(L"Playback or Winamp playlist changed. Refresh Live before exporting. Nothing changed.");return;
    }
    std::vector<std::wstring> tail;
    for(size_t i=1;i<spRows.size();++i) {
        const auto& row=spRows[i];
        if(row.type)continue;
        if(!SpExportPathAvailable(row.path)){
            SpLiveMessage(L"A planned track is unavailable. Remove or replace it before exporting Live.");return;
        }
        tail.push_back(row.path);
    }
    // Ensure synchronous, non-interleaved native operations on Winamp's UI
    // thread. Do not emulate keyboard input, send STOP/PLAY/SEEK, or clear.
    auto pe=reinterpret_cast<HWND>(SendMessageW(g_winamp,WM_WA_IPC,1,260));
    if(!IsWindow(pe) || GetWindowThreadProcessId(pe,nullptr)!=GetCurrentThreadId() ||
       GetWindowThreadProcessId(g_winamp,nullptr)!=GetCurrentThreadId()){
        SpLiveMessage(L"Live export requires the native Winamp playlist on the same UI thread.");return;
    }
    auto prompt=L"Keep the currently playing track and replace the rest of the Winamp playlist with "+
        std::to_wstring(tail.size())+L" planned tracks (including the reserve)?\n\n"
        L"Previously played entries will be removed from the playlist. Playback will not be restarted.";
    if(MessageBoxW(hwnd,prompt.c_str(),L"Export Live",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
    // Revalidate AFTER the modal dialog: the next song may have started.
    if(!spLiveBase.same(SpReadLiveSnapshot())){
        SpLiveMessage(L"Playback or playlist changed during confirmation. Refresh Live. Nothing changed.");return;
    }
    for(const auto& path:tail)if(!SpExportPathAvailable(path)){
        SpLiveMessage(L"A planned track became unavailable. Nothing changed.");return;
    }
    pe=reinterpret_cast<HWND>(SendMessageW(g_winamp,WM_WA_IPC,1,260));
    if(!IsWindow(pe) || GetWindowThreadProcessId(pe,nullptr)!=GetCurrentThreadId()){
        SpLiveMessage(L"Playlist Editor unavailable. Nothing changed.");return;
    }
    const auto& anchor=spLiveBase.paths[spLiveBase.current];
    int64_t end=(int64_t)SendMessageW(g_winamp,WM_WA_IPC,2,IPC_GETOUTPUTTIME);
    auto cues=LoadCues(anchor);
    if(g_masterAuto && cues.auto_apply && cues.end_ms>=0)
        end=end>0?std::min(end,cues.end_ms):cues.end_ms;
    SpLiveAdapter adapter{pe,anchor,end};
    if(!adapter.ready_to_crop()){
        SpLiveMessage(L"Live export needs at least 20 seconds before the track or Auto OUT ends. Refresh on the next track.");return;
    }
    const auto result=liveplan::replace_tail(spLiveBase,tail,adapter);
    if(result!=liveplan::Outcome::complete) {
        // Never try to recover with Clear/Play. If an unexpected IPC failed,
        // the original playing row was never targeted for deletion.
        spLiveBase={};
        SetWindowTextW(hwnd,L"WaveCue - Set Planner (Live - Refresh required)");
        SpLiveMessage(result==liveplan::Outcome::partial?
            L"Live export interrupted. Inspect the Winamp playlist: some entries may have been added or removed. Refresh Live."
            :L"Live export stopped; the original playlist was preserved. Refresh Live.");
        return;
    }
    // Permit another edit/export while THIS occurrence remains playing.
    spLiveBase.current=0;
    spLiveBase.paths.clear();spLiveBase.paths.push_back(adapter.anchor);
    spLiveBase.paths.insert(spLiveBase.paths.end(),tail.begin(),tail.end());
    int n=0;
    for(auto& row:spRows)if(!row.type)row.originalIndex=n++;
    // Undo remains private, and cannot revive a plan from before Live import.
    SpUpdateTrackNumber();
}
void SpExportToWinamp(HWND hwnd) {
    if(!g_winamp || !IsWindow(g_winamp) || spRows.empty()) return;
    if(spLive){SpExportLive(hwnd);return;}
    std::vector<std::wstring> paths;
    size_t skipped=0;
    for(const auto& row:spRows) {
        if(row.type!=0) continue; // markers never become playlist entries
        if(!SpExportPathAvailable(row.path)) {
            ++skipped;
            continue;
        }
        paths.push_back(row.path);
    }
    // Never clear Winamp if every planned track is missing.
    if(paths.empty()) {
        MessageBoxW(hwnd,L"No available tracks to export. The current Winamp playlist is unchanged.",
                    L"WaveCue - Export",MB_OK|MB_ICONINFORMATION);
        return;
    }
    std::wstring prompt=L"Replace the current Winamp playlist with "+
        std::to_wstring(paths.size())+
        L" available Planner tracks (including the reserve)?\n";
    if(skipped)
        prompt+=L"\nUnavailable tracks skipped: "+std::to_wstring(skipped)+L"\n";
    prompt+=L"\nThe current playlist will be cleared. This cannot be undone.";
    if(MessageBoxW(hwnd,prompt.c_str(),L"Export to Winamp",
                   MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;

    // A file may have been moved while the confirmation dialog was open.
    // Recheck the snapshot before replacing the live playlist.
    const size_t before=paths.size();
    paths.erase(std::remove_if(paths.begin(),paths.end(),
        [](const std::wstring& path){ return !SpExportPathAvailable(path); }),
        paths.end());
    const size_t newlyMissing=before-paths.size();
    if(paths.empty()) {
        MessageBoxW(hwnd,L"No available tracks to export. The current Winamp playlist is unchanged.",
                    L"WaveCue - Export",MB_OK|MB_ICONINFORMATION);
        return;
    }
    // These are Winamp's native playlist operations, not synthesized input.
    // The planner rows, locks, reserve and undo history remain untouched.
    SendMessageW(g_winamp,WM_WA_IPC,0,101 /* IPC_DELETE */);
    struct EnqueueFileW { const wchar_t* filename;const wchar_t* title;int length; };
    for(const auto& path:paths) {
        EnqueueFileW entry{path.c_str(),nullptr,-1};
        SendMessageW(g_winamp,WM_WA_IPC,(WPARAM)&entry,
                     1100 /* IPC_ENQUEUEFILEW */);
    }
    const int count=(int)SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTLENGTH);
    if(count!=(int)paths.size()) {
        MessageBoxW(hwnd,L"Export completed with a different number of "
                        L"tracks than expected. Please inspect the Playlist Editor.",
                    L"WaveCue - Export",MB_OK|MB_ICONWARNING);
    } else if(newlyMissing) {
        const std::wstring note=L"Exported "+std::to_wstring(paths.size())+
            L" tracks. Unavailable tracks skipped: "+std::to_wstring(skipped+newlyMissing)+L".";
        MessageBoxW(hwnd,note.c_str(),L"WaveCue - Export",MB_OK|MB_ICONINFORMATION);
    }
    SpUpdateTrackNumber();
}
void SpAddButton(HWND hwnd,int id,const wchar_t* title,int x,int y,int w) {
    HWND b=CreateWindowExW(0,L"BUTTON",title,WS_CHILD|WS_VISIBLE|WS_TABSTOP,
        x,y,w,27,hwnd,reinterpret_cast<HMENU>((INT_PTR)id),g_plugin.hDllInstance,nullptr);
    if(b&&g_font) SendMessageW(b,WM_SETFONT,(WPARAM)g_font,TRUE);
}
LRESULT CALLBACK SpWndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_CREATE: {
        spList=CreateWindowExW(WS_EX_CLIENTEDGE,L"SysListView32",L"",
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS,
            12,48,920,485,hwnd,(HMENU)(INT_PTR)SP_LIST,g_plugin.hDllInstance,nullptr);
        spProgress=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,
            12,48,920,485,hwnd,(HMENU)(INT_PTR)SP_PROGRESS,g_plugin.hDllInstance,nullptr);
        ListView_SetExtendedListViewStyle(spList,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(spList,RGB(0,0,0));
        ListView_SetTextBkColor(spList,RGB(0,0,0));
        ListView_SetTextColor(spList,RGB(199,213,200));
        SetWindowSubclass(spList,SpListKeyboard,1,0);
        const wchar_t* labels[]={L"Track",L"#",L"BPM",L"Camelot",L"Transition",L"Lock",L"Target",L"Energy",L""};
        // Both lists share one preview width and the same icon geometry.
        const int widths[]={345-listPreviewColumnWidth,43,65,83,120,90,79,71,listPreviewColumnWidth};
        for(int j=0;j<9;++j) {
            LVCOLUMNW c{}; c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
            c.pszText=const_cast<wchar_t*>(labels[j]);c.cx=widths[j];c.iSubItem=j;
            ListView_InsertColumn(spList,j,&c);
        }
        // Visual order only: preserve the logical subitem IDs for Target,
        // Lock, energy warnings and row editing.
        int order[]={1,SP_PREVIEW_COL,0,6,7,2,3,4,5};
        ListView_SetColumnOrderArray(spList,9,order);
        // Match WaveCue's existing UI typeface and size, changing weight only.
        HFONT baseFont=g_font?g_font:(HFONT)GetStockObject(DEFAULT_GUI_FONT);
        LOGFONTW boldStyle{};
        if(GetObjectW(baseFont,sizeof(boldStyle),&boldStyle)==sizeof(boldStyle)) {
            boldStyle.lfWeight=FW_BOLD;
            spBoldFont=CreateFontIndirectW(&boldStyle);
        }
        SendMessageW(spList,WM_SETFONT,(WPARAM)(spBoldFont?spBoldFont:baseFont),TRUE);
        SpAddButton(hwnd,SP_IMPORT,L"Import / Refresh",12,10,124);
        SpAddButton(hwnd,SP_SORT_SEL,L"Sort Selection",145,10,122);
        SpAddButton(hwnd,SP_SORT,L"Sort All",276,10,86);
        SpAddButton(hwnd,SP_UNDO,L"Undo",371,10,70);
        HWND goofy=CreateWindowExW(0,L"BUTTON",L"Goofy",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,
            641,12,95,23,hwnd,(HMENU)(INT_PTR)SP_GOOFY,g_plugin.hDllInstance,nullptr);
        if(goofy) {if(g_font) SendMessageW(goofy,WM_SETFONT,(WPARAM)g_font,TRUE);
            SendMessageW(goofy,BM_SETCHECK,spGoofy?BST_CHECKED:BST_UNCHECKED,0);}
        HWND smooth=CreateWindowExW(0,L"BUTTON",L"Smooth",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,
            746,12,110,23,hwnd,(HMENU)(INT_PTR)SP_SMOOTH,g_plugin.hDllInstance,nullptr);
        if(smooth){
            if(g_font)SendMessageW(smooth,WM_SETFONT,(WPARAM)g_font,TRUE);
            SendMessageW(smooth,BM_SETCHECK,spSmooth?BST_CHECKED:BST_UNCHECKED,0);
        }
        HWND live=CreateWindowExW(0,L"BUTTON",L"Live",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,
            858,12,74,23,hwnd,(HMENU)(INT_PTR)SP_LIVE,g_plugin.hDllInstance,nullptr);
        if(live){if(g_font)SendMessageW(live,WM_SETFONT,(WPARAM)g_font,TRUE);
            SendMessageW(live,BM_SETCHECK,spLive?BST_CHECKED:BST_UNCHECKED,0);}
        SpAddButton(hwnd,SP_EXPORT,spLive?L"Export Live":L"Export to Winamp",764,545,168);
        HWND numberLabel=CreateWindowExW(0,L"STATIC",L"WINAMP #",
            WS_CHILD|WS_VISIBLE|SS_LEFT,465,15,95,21,hwnd,nullptr,
            g_plugin.hDllInstance,nullptr);
        if(numberLabel&&g_font) SendMessageW(numberLabel,WM_SETFONT,(WPARAM)g_font,TRUE);
        spTrackNumber=CreateWindowExW(0,L"STATIC",L"--",
            WS_CHILD|WS_VISIBLE|SS_CENTER|SS_SUNKEN,563,9,64,28,hwnd,
            nullptr,g_plugin.hDllInstance,nullptr);
        if(spTrackNumber&&g_bigFont)
            SendMessageW(spTrackNumber,WM_SETFONT,(WPARAM)g_bigFont,TRUE);
        SetTimer(hwnd,SP_NUMBER_TIMER,500,nullptr);
        SpAddButton(hwnd,SP_UP,L"Up",12,545,60);
        SpAddButton(hwnd,SP_DOWN,L"Down",78,545,60);
        SpAddButton(hwnd,SP_REMOVE,L"Remove",146,545,106);
        SpAddButton(hwnd,SP_PLUS2,L"+2",263,545,58);
        SpAddButton(hwnd,SP_MINUS2,L"-2",326,545,58);
        SpAddButton(hwnd,SP_PLUS7,L"+7",389,545,58);
        SpAddButton(hwnd,SP_MINUS7,L"-7",452,545,58);
        SpAddButton(hwnd,SP_END,L"End of Playlist",520,545,137);
        spHint=CreateWindowExW(0,L"STATIC",spHintText,
          WS_CHILD|WS_VISIBLE,12,584,905,23,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        if(spHint&&g_font)SendMessageW(spHint,WM_SETFONT,(WPARAM)g_font,TRUE);
        return 0;
    }
    case WM_ACTIVATE:
        if(LOWORD(wp)==WA_INACTIVE || HIWORD(wp))StopListPreview(hwnd);
        break;
    case WM_SHOWWINDOW:
        if(!wp)StopListPreview(hwnd);
        break;
    case WM_SIZE:
        if(wp==SIZE_MINIMIZED)StopListPreview(hwnd);
        break;
    case WM_MOUSEWHEEL: {
        // On Windows 7 the wheel follows keyboard focus. A button or the
        // background can own it even after the list scrollbar was dragged.
        static bool forwarding=false;
        if(!forwarding && spList && IsWindow(spList)) {
            // A list without a usable scrollbar can bubble the message back.
            forwarding=true;
            SendMessageW(spList,WM_MOUSEWHEEL,wp,lp);
            forwarding=false;
        }
        return 0;
    }
    case WM_DRAWITEM:
        if(wp==SP_PROGRESS){SpPaintProgress(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
        break;
    case WM_TIMER:
        if(wp==listPreviewTimer){SpPollPreview();return 0;}
        if(wp==SP_SORT_TIMER){
            if(spSortJob){
                if(spSortJob->done.load())SpFinishSort();
                else if(spProgress)InvalidateRect(spProgress,nullptr,FALSE);
            }
            return 0;
        }
        if(wp==SP_NUMBER_TIMER) {
            // Invalidate even if playback later returns to the same path/row.
            // A stale Live plan must be explicitly refreshed.
            if(spLive && spLiveBase.valid() &&
               !SpLiveMatches((int)spLiveBase.paths.size(),spLiveBase.current,
                              spLiveBase.paths[spLiveBase.current])) {
                spLiveBase={};
                SetWindowTextW(hwnd,L"WaveCue - Set Planner (Live - Refresh required)");
            }
            SpUpdateTrackNumber();return 0;
        }
        break;
    case WM_COMMAND:
        if(spSortJob || spDuplicateReview)return 0;
        switch(LOWORD(wp)) {
        case SP_IMPORT: SpImport(spLive);break;
        case SP_LIVE:{
            const bool want=SendDlgItemMessageW(hwnd,SP_LIVE,BM_GETCHECK,0,0)==BST_CHECKED;
            if(want!=spLive && !SpImport(want))
                SendDlgItemMessageW(hwnd,SP_LIVE,BM_SETCHECK,spLive?BST_CHECKED:BST_UNCHECKED,0);
            break;
        }
        case SP_SMOOTH:spSmooth=SendMessageW((HWND)lp,BM_GETCHECK,0,0)==BST_CHECKED;break;
        case SP_GOOFY:spGoofy=SendMessageW((HWND)lp,BM_GETCHECK,0,0)==BST_CHECKED;break;
        case SP_EXPORT: SpExportToWinamp(hwnd);break;
        case SP_SORT: SpSort(false);break;
        case SP_SORT_SEL: SpSort(true);break;
        case SP_UP: SpMove(-1);break;
        case SP_DOWN: SpMove(1);break;
        case SP_REMOVE: SpRemoveSelected();break;
        case SP_PLUS2:SpInsert(1,2);break;
        case SP_MINUS2:SpInsert(1,-2);break;
        case SP_PLUS7:SpInsert(1,7);break;
        case SP_MINUS7:SpInsert(1,-7);break;
        case SP_END:SpInsert(2);break;
        case SP_UNDO:if(spHasUndo){spRows=spUndo;spTargets=spPriorTargets;spHasUndo=false;SpRender();}break;
        } return 0;
    case WM_LBUTTONUP: {
        if(spSortJob)return 0;
        if(spDragFrom>=0) {
            POINT pt{};GetCursorPos(&pt);ScreenToClient(spList,&pt);
            LVHITTESTINFO hit{};hit.pt=pt;
            int target=ListView_HitTest(spList,&hit);
            int source=spDragFrom;spDragFrom=-1;
            if(GetCapture()==hwnd) ReleaseCapture();
            if(target>=0 && source!=target)
                SpMoveAcrossLocks(source,target);
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        auto* hdr=reinterpret_cast<NMHDR*>(lp);
        if(hdr && hdr->hwndFrom==spList) {
            if(spSortJob)return 0;
            if(!spRendering && (hdr->code==LVN_ITEMCHANGED || hdr->code==NM_CLICK)) {
                SpUpdateTrackNumber();
            }
            if(hdr->code==LVN_BEGINDRAG) {
                const auto* drag=reinterpret_cast<NMLISTVIEW*>(lp);
                if(drag->iItem>=0 && drag->iItem<(int)spRows.size()
                    && !spRows[drag->iItem].locked) {
                    spDragFrom=drag->iItem;SetCapture(hwnd);
                }
                return 0;
            }
            if(hdr->code==NM_CLICK) {
                auto* hit=reinterpret_cast<NMITEMACTIVATE*>(lp);
                if(hit->iSubItem==6 && hit->iItem>=0 && hit->iItem<int(spRows.size()) &&
                   !spRows[hit->iItem].type && !SpInReserve(hit->iItem) && !SpLiveAnchor(hit->iItem)){
                    size_t slot=0;
                    for(int i=0;i<hit->iItem;++i)if(!spRows[i].type)++slot;
                    SpSnapshot();
                    spTargets[slot]=(spTargets[slot]+1)%4;
                    SpRender(hit->iItem);return 0;
                }
                if(hit->iItem>=0 && hit->iItem<(int)spRows.size() &&
                   hit->iSubItem==5 && !SpLiveAnchor(hit->iItem)) {
                    SpSnapshot();
                    spRows[hit->iItem].locked=!spRows[hit->iItem].locked;
                    SpRender(hit->iItem);
                    return 0;
                }
            }
            if(hdr->code==NM_DBLCLK) {
                auto* hit=reinterpret_cast<NMITEMACTIVATE*>(lp);
                if(hit->iSubItem!=6 && hit->iSubItem!=SP_PREVIEW_COL && hit->iItem>=0&&hit->iItem<(int)spRows.size() && !SpLiveAnchor(hit->iItem)) {
                    SpSnapshot();spRows[hit->iItem].locked=!spRows[hit->iItem].locked;
                    SpRender(hit->iItem);
                } return 0;
            }
            if(hdr->code==NM_CUSTOMDRAW) {
                auto* draw=reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
                if(draw->nmcd.dwDrawStage==CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if(draw->nmcd.dwDrawStage==CDDS_ITEMPREPAINT)
                    return CDRF_NOTIFYSUBITEMDRAW|CDRF_NOTIFYPOSTPAINT;
                if(draw->nmcd.dwDrawStage==(CDDS_ITEMPREPAINT|CDDS_SUBITEM)) {
                    const auto i=draw->nmcd.dwItemSpec;
                    if(i>=spCellColors.size())return CDRF_DODEFAULT;
                    draw->clrTextBk=RGB(0,0,0);
                    draw->clrText=spCellColors[i].row;
                    return CDRF_NEWFONT;
                }
                if(draw->nmcd.dwDrawStage==CDDS_ITEMPOSTPAINT) {
                    const auto i=draw->nmcd.dwItemSpec;
                    if(i<spCellColors.size()){
                        // Use the exact same palette as the row text. Only
                        // substitute highlight text if the actual selected
                        // row would otherwise hide the glyph on the highlight.
                        COLORREF previewColor=spCellColors[i].row;
                        if((ListView_GetItemState(spList,(int)i,LVIS_SELECTED)&LVIS_SELECTED) &&
                           previewColor==GetSysColor(COLOR_HIGHLIGHT))
                            previewColor=GetSysColor(COLOR_HIGHLIGHTTEXT);
                        SpPreviewIcon(draw->nmcd.hdc,(int)i,previewColor);
                        if(spCellColors[i].warning)SpWarningIcon(draw->nmcd.hdc,(int)i);
                    }
                    return CDRF_DODEFAULT;
                }
            }
        }
        break;
    }
    case WM_KEYDOWN:
        if(spSortJob){
            if(wp==VK_ESCAPE)spSortJob->progress.cancel=true;
            return 0;
        }
        if((GetKeyState(VK_CONTROL)&0x8000) && (wp=='A')) {
            for(int i=0;i<(int)spRows.size();++i)
                ListView_SetItemState(spList,i,LVIS_SELECTED,LVIS_SELECTED);
            return 0;
        } break;
    case WM_CLOSE:StopListPreview(hwnd);if(spSortJob)spSortJob->progress.cancel=true;spDragFrom=-1; if(GetCapture()==hwnd)ReleaseCapture();ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:
        StopListPreview(hwnd);KillTimer(hwnd,listPreviewTimer);
        for(const auto& entry:spPreviewPalettes)if(entry.second)ImageList_Destroy(entry.second);
        spPreviewPalettes.clear();
        spPreviewPressed=false;spHint=nullptr;
        KillTimer(hwnd,SP_SORT_TIMER);SpStopSort();spProgress=nullptr;
        KillTimer(hwnd,SP_NUMBER_TIMER);
        // Detach the owned font before destroying it.
        if(spList && IsWindow(spList) && spBoldFont)
            SendMessageW(spList,WM_SETFONT,
                (WPARAM)(g_font?g_font:GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        if(spBoldFont) {DeleteObject(spBoldFont);spBoldFont=nullptr;}
        spTrackNumber=nullptr;spList=nullptr;spWindow=nullptr;return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void ShowSetPlanner() {
    if(spWindow&&IsWindow(spWindow)) {
        ShowWindow(spWindow,SW_RESTORE);SetForegroundWindow(spWindow);return;
    }
    WNDCLASSEXW c{};c.cbSize=sizeof(c);c.lpfnWndProc=SpWndProc;
    c.hInstance=g_plugin.hDllInstance;c.lpszClassName=L"WaveCueSetPlanner1";
    c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    c.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    RegisterClassExW(&c);
    spWindow=CreateWindowExW(WS_EX_APPWINDOW,c.lpszClassName,
      L"WaveCue - Set Planner (Sandbox)",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
      CW_USEDEFAULT,CW_USEDEFAULT,958,650,g_hwnd,nullptr,g_plugin.hDllInstance,nullptr);
    if(spWindow) {
        ShowWindow(spWindow,SW_SHOW);UpdateWindow(spWindow);
        if(spRows.empty()) SpImport(spLive);else SpRender();
        SpUpdateTrackNumber();
    }
}
