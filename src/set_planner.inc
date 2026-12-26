// WaveCue Set Planner - private, in-memory planning surface.
// Included inside gen_wavecue.cpp's anonymous namespace, after cache helpers.
// Planning is private until Export to Winamp is explicitly confirmed.
#include "planner_levels.hpp"
constexpr int SP_IMPORT=3101, SP_SORT=3102, SP_SORT_SEL=3103, SP_UP=3104,
 SP_DOWN=3105, SP_REMOVE=3106, SP_PLUS2=3107, SP_MINUS2=3108,
 SP_PLUS7=3109, SP_MINUS7=3110, SP_END=3111, SP_UNDO=3112,
 SP_FIND=3113, SP_EXPORT=3114, SP_GOOFY=3115, SP_SMOOTH=3116, SP_LIVE=3117;
constexpr int SP_LIST=3190;
struct PlannerRow {
    int type=0; // 0 = song, 1 = transition, 2 = end of playlist
    std::wstring title, path, key;
    int bpm=-1, jump=0, originalIndex=-1;
    bool locked=false;
    std::optional<double> rawEnergy;
    int level=0;
    bool energyWarning=false;
};
HWND spWindow=nullptr, spList=nullptr, spTrackNumber=nullptr;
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
        if(active && row.rawEnergy)known.push_back(*row.rawEnergy);
    }
    spTargets.resize(count,0);
    if(known.empty())return;
    const planner_levels::Reference reference(known);
    for(auto& row:spRows){
        if(row.type==2)break;
        if(row.type || !row.rawEnergy)continue;
        const auto rating=reference.rate(*row.rawEnergy);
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

bool SpSmoothCheck(HWND hwnd,bool exporting) {
    int previous=0,track=0;
    for(const auto& row:spRows){
        if(row.type==2)break;
        if(row.type)continue;
        ++track;
        if(wavecue::planner::smooth_step(previous,row.level,spTargets[track-1])){
            auto message=std::wstring(exporting?L"Export stopped. ":L"Original order kept. ")+
                L"Smooth needs a Medium before track "+std::to_wstring(track)+
                L". Check locks, selection and available Medium tracks, or turn off Smooth.";
            MessageBoxW(hwnd,message.c_str(),L"WaveCue - Smooth",MB_OK|MB_ICONINFORMATION);
            return false;
        }
    }
    return true;
}
HFONT spBoldFont=nullptr;
bool spRendering=false;
int spDragFrom=-1;

int SpNumber(const std::wstring& k) {
    if(k.empty()) return -1;
    wchar_t* end=nullptr;
    const long n=wcstol(k.c_str(),&end,10);
    return end!=k.c_str() && n>=1 && n<=12 ? (int)n : -1;
}
wavecue::planner::Key SpKey(const PlannerRow* row) {
    return row && !row->key.empty()
        ? wavecue::planner::Key{SpNumber(row->key),row->key.back()}
        : wavecue::planner::Key{};
}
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
// Cache colors at render time. Marker rows have no target slot, and a
// reordered ListView still reports logical subitem numbers 6 and 7.
struct SpCellColors {
    COLORREF row;
    int target,energy;
    bool warning;
    COLORREF forColumn(int column) const {
        const int level=column==6?target:column==7?energy:0;
        switch(level){
        case 1:return RGB(0,64,255);
        case 2:return RGB(0,255,0);
        case 3:return RGB(254,1,241);
        default:return row;
        }
    }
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
        const COLORREF rowColor=SpLiveAnchor(i)?RGB(110,230,210):row.locked?RGB(0,0,255):
            quality==2?RGB(0,219,0):quality==1?RGB(255,255,0):
            quality==0?RGB(218,2,2):RGB(199,213,200);
        spCellColors.push_back({rowColor,row.type?0:spTargets[trackNumber-1],row.type?0:row.level,row.energyWarning});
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
            ReadEnergy(task,row.rawEnergy);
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
// Beam-search harmonic optimizer. This is entirely in-memory; it never
// modifies Winamp's playlist or audio playback.
// Intentionally biased automatic mixing cost; do not unify with SpHarmonicQuality.
int SpTransitionCost(const PlannerRow* from,const PlannerRow& to) {
    return wavecue::planner::transition_cost(SpKey(from),SpKey(&to));
}
int SpTempoCost(const PlannerRow* from,const PlannerRow& to,
                const PlannerRow* harmonicFrom=nullptr) {
    return wavecue::planner::tempo_cost(from?from->bpm:-1,to.bpm,
        SpKey(harmonicFrom?harmonicFrom:from),SpKey(&to));
}
// Fixed boundaries are never crossed. Unanalysed tracks can be skipped
// when determining the harmonic reference, as in SpQuality.
const PlannerRow* SpNeighbourKey(int from,int step) {
    for(int i=from;i>=0 && i<(int)spRows.size();i+=step) {
        const auto& row=spRows[i];
        if(row.type==2 || row.type==1) return nullptr;
        if(row.type==0 && SpNumber(row.key)>0) return &row;
    }
    return nullptr;
}
const PlannerRow* SpNeighbourBpm(int from,int step) {
    for(int i=from;i>=0 && i<(int)spRows.size();i+=step) {
        const auto& row=spRows[i];
        if(row.type==2 || row.type==1) return nullptr;
        if(row.type==0 && row.bpm>0) return &row;
    }
    return nullptr;
}
// Explicit break markers are directives, not weights in the scoring model.
// For the first analysed song following a marker, the Camelot number and
// A/B letter must match exactly the last analysed song + the marked jump.
struct SpBreakConstraint {
    const PlannerRow* anchor=nullptr;
    int jump=0;
};
SpBreakConstraint SpBreakBeforeRun(int firstSlot) {
    int i=firstSlot-1;
    while(i>=0 && spRows[i].type==0 && SpNumber(spRows[i].key)<0) --i;
    if(i<0 || spRows[i].type!=1) return {};
    const int shift=spRows[i].jump;
    const PlannerRow* anchor=SpNeighbourKey(i-1,-1);
    return {anchor,shift};
}
bool SpBreakMatches(const PlannerRow& before,const PlannerRow& next,int shift) {
    return wavecue::planner::break_matches(SpKey(&before),SpKey(&next),shift);
}
// Goofy is a separate planning preference. It never changes the
// harmonic-color evaluation, BPM matching, or manual break rules.
int SpGoofyTransitionCost(int previous,int current,int repetitions) {
    return wavecue::planner::goofy_cost(previous,current,repetitions);
}
int SpPriorRepeatCount(int firstSlot,int number) {
    if(number<1) return 0;
    int repeated=0;
    for(int i=firstSlot-1;i>=0;--i) {
        const auto& row=spRows[i];
        if(row.type!=0) break;
        const int k=SpNumber(row.key);
        if(k<1) continue;
        if(k!=number) break;
        ++repeated;
    }
    return repeated;
}
struct SpBeamNode {
    std::vector<int> path;
    std::vector<unsigned char> used;
    int score=0;
    int red=0, yellow=0, harmonicYellow=0, energyError=0;
    int orderScore=0, jumps=0, lastLevel=0;
    int last=-1;
    int lastNumber=-1;
    int repeatCount=0;
};
std::vector<PlannerRow> SpBeamOrder(const std::vector<PlannerRow>& pool,
                                    const PlannerRow* before,
                                    const PlannerRow* after,
                                    const PlannerRow* beforeTempo,
                                    SpBreakConstraint forced,
                                    bool goofy,int initialRepetitions,const std::vector<int>& targets,int priorLevel,int nextLevel,int nextTarget) {
    const int n=(int)pool.size();
    if(n<=1) return pool;
    const bool requested=std::any_of(targets.begin(),targets.end(),[](int t){return t!=0;});
    // A hard break is enforced only if the selected run actually contains
    // a matching key. If no such song exists, keep the segment as it was;
    // the marker remains visibly unsatisfied rather than silently weakened.
    bool hasMatch=false;
    if(forced.anchor) {
        for(const auto& song:pool)
            if(SpBreakMatches(*forced.anchor,song,forced.jump)) {
                hasMatch=true;break;
            }
        if(!hasMatch) return pool;
    }
    constexpr size_t width=96;
    std::vector<SpBeamNode> beam(1);
    beam[0].used.assign(n,0);
    beam[0].lastLevel=priorLevel;
    if(before) beam[0].lastNumber=SpNumber(before->key);
    if(goofy) beam[0].repeatCount=initialRepetitions;
    for(int depth=0;depth<n;++depth) {
        std::vector<SpBeamNode> next;
        next.reserve(beam.size()*n);
        for(const auto& node:beam) {
            const PlannerRow* previous=node.last>=0?&pool[node.last]:before;
            // Harmonic and tempo references can come from different tracks.
            // A song with known key but no BPM must not hide the last
            // measured tempo (e.g. 78 -> unknown -> 123).
            const PlannerRow* tempoPrevious=beforeTempo;
            for(int k=(int)node.path.size()-1;k>=0;--k) {
                const PlannerRow& past=pool[node.path[k]];
                if(past.bpm>0) {tempoPrevious=&past;break;}
            }
            bool hasKnown=false;
            for(int j=0;j<n;++j)
                if(!node.used[j] && SpNumber(pool[j].key)>0) {
                    hasKnown=true;break;
                }
            for(int j=0;j<n;++j) {
                if(node.used[j]) continue;
                // Hard constraint on the FIRST analysed track after a marker.
                // Silent tracks are transparent to harmonic comparisons.
                if(forced.anchor && node.path.empty() && hasMatch &&
                   !SpBreakMatches(*forced.anchor,pool[j],forced.jump))
                    continue;
                // A fourth matching Camelot number is forbidden whenever
                // another analysed number remains in this movable section.
                // A/B are treated as the same number for this rule.
                if(goofy && !(forced.anchor && node.path.empty()) &&
                   node.repeatCount>=3 &&
                   SpNumber(pool[j].key)==node.lastNumber) {
                    bool alternative=false;
                    for(int t=0;t<n;++t)
                        if(!node.used[t] && t!=j &&
                           SpNumber(pool[t].key)>0 &&
                           SpNumber(pool[t].key)!=node.lastNumber) {
                            alternative=true;break;
                        }
                    if(alternative) continue;
                }
                // Keep unknown/silent songs at the end of the movable run.
                if(hasKnown && SpNumber(pool[j].key)<0) continue;
                SpBeamNode candidate=node;
                candidate.used[j]=1;
                if(spSmooth){
                    candidate.jumps+=wavecue::planner::smooth_step(candidate.lastLevel,pool[j].level,targets[depth]);
                    if(depth==n-1)candidate.jumps+=wavecue::planner::smooth_step(candidate.lastLevel,nextLevel,nextTarget);
                }
                candidate.energyError+=wavecue::planner::energy_error(pool[j].level,targets[depth]);
                candidate.path.push_back(j);
                candidate.last=j;
                const int number=SpNumber(pool[j].key);
                const int playful=goofy ? SpGoofyTransitionCost(node.lastNumber,number,node.repeatCount) : 0;
                if(number>0) {
                    candidate.repeatCount=(number==node.lastNumber)?node.repeatCount+1:1;
                    candidate.lastNumber=number;
                }
                const int cost=SpTransitionCost(previous,pool[j])+
                               SpTempoCost(tempoPrevious,pool[j],previous);
                candidate.score+=cost+playful;
                const int jump=forced.anchor && node.path.empty()?forced.jump:0;
                const int harmonic=wavecue::planner::harmonic_quality(SpKey(previous),SpKey(&pool[j]),jump);
                if(requested && harmonic==1)++candidate.harmonicYellow;
                const int quality=wavecue::planner::tempo_quality(harmonic,
                    jump?wavecue::planner::Key{}:SpKey(previous),
                    tempoPrevious?tempoPrevious->bpm:-1,SpKey(&pool[j]),pool[j].bpm);
                candidate.red+=quality==0;
                candidate.yellow+=quality==1;
                // Stable order for equally good sequences.
                candidate.orderScore+=abs(j-depth);
                // On the final track, evaluate the fixed exit track as well.
                if(depth==n-1 && after) {
                    // Ignore silent/unanalysed trailers for the endpoint,
                    // just as the Planner's transition indicators do.
                    const PlannerRow* exitFrom=nullptr;
                    for(int k=(int)candidate.path.size()-1;k>=0;--k) {
                        const PlannerRow& tail=pool[candidate.path[k]];
                        if(SpNumber(tail.key)>0) {exitFrom=&tail;break;}
                    }
                    if(exitFrom) {
                        const int harmonic=wavecue::planner::harmonic_quality(SpKey(exitFrom),SpKey(after));
                        if(requested && harmonic==1)++candidate.harmonicYellow;
                        const int quality=wavecue::planner::tempo_quality(harmonic,
                            SpKey(exitFrom),exitFrom->bpm,SpKey(after),after->bpm);
                        candidate.red+=quality==0;
                        candidate.yellow+=quality==1;
                        candidate.score+=SpTransitionCost(exitFrom,*after)*2+
                                         SpTempoCost(exitFrom,*after);
                    }
                }
                next.push_back(std::move(candidate));
            }
        }
        // Prefer visible transition quality, then the musical cost and original position.
        std::stable_sort(next.begin(),next.end(),[](const SpBeamNode& a,
                                                     const SpBeamNode& b) {
            if(a.jumps!=b.jumps)return a.jumps<b.jumps;
            if(a.red!=b.red) return a.red<b.red;
            if(a.harmonicYellow!=b.harmonicYellow) return a.harmonicYellow<b.harmonicYellow;
            if(a.energyError!=b.energyError) return a.energyError<b.energyError;
            if(a.yellow!=b.yellow) return a.yellow<b.yellow;
            if(a.score!=b.score) return a.score<b.score;
            return a.orderScore<b.orderScore;
        });
        if(next.size()>width) next.resize(width);
        beam=std::move(next);
        if(beam.empty()) return pool;
    }
    std::vector<PlannerRow> result;
    result.reserve(n);
    for(int id:beam.front().path) result.push_back(pool[id]);
    return result;
}
std::vector<wavecue::planner::Song> SpCompactRows(const std::vector<PlannerRow>& rows) {
    std::vector<wavecue::planner::Song> compact;compact.reserve(rows.size());
    size_t slot=0;
    for(const auto& row:rows){
        int target=row.type?0:spTargets.at(slot++);
        compact.push_back({SpKey(&row),row.bpm,row.type,row.jump,row.level,target});
    }
    return compact;
}
void SpRefineAcrossLocks(const std::vector<PlannerRow>& original,const std::vector<bool>& selection) {
    if(original.size()!=spRows.size()) return;
    const auto before=SpCompactRows(original), seed=SpCompactRows(spRows);
    const auto protectedBreaks=wavecue::planner::protected_breaks(before);
    std::vector<unsigned char> movable(spRows.size(),0);
    for(size_t i=0;i<original.size() && original[i].type!=2;++i)
        movable[i]=original[i].type==0 && !original[i].locked && selection[i];
    const size_t budget=std::min<size_t>(16000,std::max<size_t>(100,3000000/std::max<size_t>(1,original.size())));
    auto fromBeam=wavecue::planner::refine_order(seed,movable,protectedBreaks,spGoofy,budget,spSmooth);
    auto fromOriginal=wavecue::planner::refine_order(before,movable,protectedBreaks,spGoofy,budget,spSmooth);
    const bool useOriginal=fromOriginal.score<fromBeam.score;
    const auto& source=useOriginal?original:spRows;
    const auto& order=useOriginal?fromOriginal.order:fromBeam.order;
    std::vector<PlannerRow> result;result.reserve(source.size());
    for(int i:order) result.push_back(source[i]);
    spRows=std::move(result);
}
void SpSort(bool selectionOnly) {
    if(spRows.empty()) return;
    std::vector<bool> selection(spRows.size(),!selectionOnly);
    if(selectionOnly) {
        std::fill(selection.begin(),selection.end(),false);
        for(int i=-1;(i=ListView_GetNextItem(spList,i,LVNI_SELECTED))!=-1;)
            if(i<(int)selection.size()) selection[i]=true;
    }
    SpLevels();
    const bool hadUndo=spHasUndo;
    auto oldUndo=std::move(spUndo);
    auto oldTargets=std::move(spPriorTargets);
    SpSnapshot();
    const auto positions=SpCompactRows(spRows);
    // Seed the search with the existing local beam pass. Fixed positions
    // remain intact; later refinement may exchange songs across locks.
    int start=0;
    while(start<(int)spRows.size()) {
        if(spRows[start].type==2) break; // reserve is not sorted
        if(spRows[start].type==1) {
            ++start;continue;
        }
        if(spRows[start].locked) {
            ++start;continue;
        }
        int finish=start;
        while(finish<(int)spRows.size() && spRows[finish].type==0 &&
              !spRows[finish].locked) ++finish;
        std::vector<int> slots;
        for(int i=start;i<finish;++i) if(selection[i]) {
            slots.push_back(i);
        }
        // Each contiguous selection is optimized separately. Unselected
        // tracks within the same unlocked section stay fixed and become
        // possible entry/exit anchors for adjacent selected runs.
        int cursor=0;
        while(cursor<(int)slots.size()) {
            int last=cursor+1;
            while(last<(int)slots.size() && slots[last]==slots[last-1]+1)
                ++last;
            const int firstSlot=slots[cursor], lastSlot=slots[last-1];
            std::vector<PlannerRow> run;
            run.reserve(last-cursor);
            for(int j=cursor;j<last;++j) run.push_back(spRows[slots[j]]);
            const PlannerRow* before=SpNeighbourKey(firstSlot-1,-1);
            // Exit is optional. An immediately following unknown/silent
            // track or the end of the playlist is NOT a target to chase.
            // Unlike the entry lookup, do not skip over unknown tracks to
            // impose a distant harmonic endpoint.
            const PlannerRow* after=nullptr;
            if(lastSlot+1<(int)spRows.size()) {
                const PlannerRow& next=spRows[lastSlot+1];
                if(next.type==0 && SpNumber(next.key)>0)
                    after=&next;
            }
            const PlannerRow* beforeTempo=SpNeighbourBpm(firstSlot-1,-1);
            const SpBreakConstraint forced=SpBreakBeforeRun(firstSlot);
            // The marker's predecessor is the real harmonic starting point,
            // even though the marker separates the two sorted sections.
            if(forced.anchor) before=forced.anchor;
            const int repetitions=spGoofy && before ? SpPriorRepeatCount(firstSlot,SpNumber(before->key)) : 0;
            std::vector<int> targets;
            for(int j=cursor;j<last;++j) targets.push_back(positions[slots[j]].target);
            auto nearby=[&](int i,int step,bool target=false){
                if(spSmooth)for(;i>=0 && i<int(spRows.size());i+=step){
                    if(spRows[i].type==2)break;
                    if(!spRows[i].type && spRows[i].level)return target?positions[i].target:spRows[i].level;
                }
                return 0;
            };
            const auto optimized=SpBeamOrder(run,before,after,beforeTempo,forced,spGoofy,repetitions,targets,
                nearby(firstSlot-1,-1),nearby(lastSlot+1,1),nearby(lastSlot+1,1,true));
            for(int j=cursor;j<last;++j)
                spRows[slots[j]]=optimized[j-cursor];
            cursor=last;
        }
        start=finish;
    }
    SpRefineAcrossLocks(spUndo,selection);
    if(!selectionOnly) {
        // When the final active section has no fixed anchors after it,
        // unscanned tracks at its tail become the reserve. This cannot shift
        // any locked row or manually positioned transition.
        int end=(int)spRows.size();
        for(int i=0;i<(int)spRows.size();++i)
            if(spRows[i].type==2) {end=i;break;}
        int fixed=-1;
        for(int i=0;i<end;++i)
            if(spRows[i].type!=0 || spRows[i].locked) fixed=i;
        int firstUnknown=end;
        while(firstUnknown>fixed+1 && firstUnknown>0 &&
              spRows[firstUnknown-1].type==0 &&
              SpNumber(spRows[firstUnknown-1].key)<0 &&
              !spRows[firstUnknown-1].locked)
            --firstUnknown;
        if(firstUnknown<end) {
            if(end==(int)spRows.size()) {
                PlannerRow divider;divider.type=2;
                spRows.insert(spRows.begin()+firstUnknown,divider);
            } else if(!spRows[end].locked) {
                // Move an existing unlocked divider upward, preserving all
                // song order within both the reserve and active section.
                PlannerRow divider=std::move(spRows[end]);
                spRows.erase(spRows.begin()+end);
                spRows.insert(spRows.begin()+firstUnknown,std::move(divider));
            }
        }
    }
    if(spSmooth){
        SpLevels();
        if(!SpSmoothCheck(spWindow,false)){
            spRows=std::move(spUndo);
            spUndo=std::move(oldUndo);
            spPriorTargets=std::move(oldTargets);
            spHasUndo=hadUndo;
            return;
        }
    }
    SpRender();
}

LRESULT CALLBACK SpListKeyboard(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,
                                  UINT_PTR id,DWORD_PTR) {
    if(msg==WM_KEYDOWN && wp=='A' && (GetKeyState(VK_CONTROL)&0x8000)) {
        for(int i=0;i<(int)spRows.size();++i)
            ListView_SetItemState(hwnd,i,LVIS_SELECTED,LVIS_SELECTED);
        return 0;
    }
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(hwnd,SpListKeyboard,id);
    return DefSubclassProc(hwnd,msg,wp,lp);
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
    if(spSmooth && !SpSmoothCheck(hwnd,true))return;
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
    if(spSmooth && !SpSmoothCheck(hwnd,true))return;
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
    if(spSmooth && (skipped || newlyMissing)){
        MessageBoxW(hwnd,L"Smooth export stopped. Missing tracks could change the energy sequence. Remove them and sort again.",
                    L"WaveCue - Smooth",MB_OK|MB_ICONINFORMATION);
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
        ListView_SetExtendedListViewStyle(spList,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(spList,RGB(0,0,0));
        ListView_SetTextBkColor(spList,RGB(0,0,0));
        ListView_SetTextColor(spList,RGB(199,213,200));
        SetWindowSubclass(spList,SpListKeyboard,1,0);
        const wchar_t* labels[]={L"Track",L"#",L"BPM",L"Camelot",L"Transition",L"Lock",L"Target",L"Energy"};
        const int widths[]={345,43,65,83,120,90,75,75};
        for(int j=0;j<8;++j) {
            LVCOLUMNW c{}; c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
            c.pszText=const_cast<wchar_t*>(labels[j]);c.cx=widths[j];c.iSubItem=j;
            ListView_InsertColumn(spList,j,&c);
        }
        int order[]={6,0,1,7,2,3,4,5};
        ListView_SetColumnOrderArray(spList,8,order);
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
        HWND hint=CreateWindowExW(0,L"STATIC",
          L"Click Target to cycle Low / Medium / High / clear. A matching target overrides Smooth on entry.",
          WS_CHILD|WS_VISIBLE,12,584,905,23,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        if(hint&&g_font)SendMessageW(hint,WM_SETFONT,(WPARAM)g_font,TRUE);
        return 0;
    }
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
    case WM_TIMER:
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
                if(hit->iSubItem!=6 && hit->iItem>=0&&hit->iItem<(int)spRows.size() && !SpLiveAnchor(hit->iItem)) {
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
                    draw->clrText=spCellColors[i].forColumn(draw->iSubItem);
                    return CDRF_NEWFONT;
                }
                if(draw->nmcd.dwDrawStage==CDDS_ITEMPOSTPAINT) {
                    const auto i=draw->nmcd.dwItemSpec;
                    if(i<spCellColors.size() && spCellColors[i].warning)
                        SpWarningIcon(draw->nmcd.hdc,(int)i);
                    return CDRF_DODEFAULT;
                }
            }
        }
        break;
    }
    case WM_KEYDOWN:
        if((GetKeyState(VK_CONTROL)&0x8000) && (wp=='A')) {
            for(int i=0;i<(int)spRows.size();++i)
                ListView_SetItemState(spList,i,LVIS_SELECTED,LVIS_SELECTED);
            return 0;
        } break;
    case WM_CLOSE:spDragFrom=-1; if(GetCapture()==hwnd)ReleaseCapture();ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:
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
