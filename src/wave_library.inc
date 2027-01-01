// Wave Catalogue: manual browser for files already analyzed by WaveCue.
// Reads unified .meta caches; never analyzes audio.
constexpr int WL_LIST=3400, WL_PATH=3401, WL_BROWSE=3402, WL_REFRESH=3403,
              WL_KEY=3404, WL_BPM=3405, WL_OPEN=3406, WL_ADD=3407,
              WL_INFO=3408, WL_FOLDERS=3409, WL_CLEAR=3410, WL_ENERGY=3411,
              WL_PROGRESS=3412;
constexpr UINT WM_WL_READY=WM_APP+84;
constexpr UINT_PTR wlPreviewTimer=3413;
enum WlColumn { WlPlay=0,WlTitle,WlKey,WlBpm,WlEnergy,WlColumnCount };
constexpr DWORD wlWindowStyle=WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
constexpr int wlMinWidth=440, wlMinHeight=280, wlInitialHeight=576;
bool wlFullScreen=false;
WINDOWPLACEMENT wlWindowedPlacement{sizeof(WINDOWPLACEMENT)};
void WlToggleFullScreen();
struct LibraryTrack {
    std::wstring path, name, folder, key;
    int bpm=-1;
    std::optional<double> rawEnergy;
    int energy=0;
    unsigned char promotion=0;
};
HWND wlWindow=nullptr, wlList=nullptr, wlPath=nullptr, wlKey=nullptr, wlBpm=nullptr,
     wlEnergy=nullptr,wlInfo=nullptr;
HFONT wlBoldFont=nullptr;
HIMAGELIST wlPreviewIcons=nullptr;
bool wlPreviewPressed=false;
std::vector<std::wstring> wlFolders, wlIndexFolders;
bool wlFoldersLoaded=false;
bool wlIndexFoldersLoaded=false;
std::wstring wlCatalogFolderSignature;
std::vector<LibraryTrack> wlTracks;
// Search within the in-memory catalog; rescan on folder change or when
// an Index Folder job has finished since the catalog was loaded.
bool wlCatalogReady=false;
uint64_t wlCatalogIndexGeneration=0;
std::vector<int> wlVisible; // -1 for folder headers; otherwise index in wlTracks
std::vector<std::wstring> wlHeaders;
std::vector<std::wstring> wlCollapsed;

// Last submitted filters; typing in either edit field never changes results.
std::wstring wlAppliedKey;
int wlAppliedBpm=0,wlAppliedEnergy=0;
uint64_t wlEnergyRevision=0;
constexpr const wchar_t* wlLevels[]={L"Any",L"Chill",L"Low",L"Medium",L"High",L"Full-On"};
bool wlSearchSubmitted=false;
int wlSortColumn=0; // 0=folder/path, 1=Camelot, 2=BPM, 3=Energy
bool wlSortAscending=true;
int wlWheelRemainder=0;
void WlPreviewChanged() {
    if(cataloguePreviewPath.empty() && wlWindow)KillTimer(wlWindow,wlPreviewTimer);
    if(wlList && IsWindow(wlList))InvalidateRect(wlList,nullptr,TRUE);
}
bool WlPreviewRow(int row) {
    return row>=0 && row<int(wlVisible.size()) &&
        wlVisible[row]>=0 && wlVisible[row]<int(wlTracks.size());
}
bool WlPreviewPlaying(int row) {
    return WlPreviewRow(row) && !cataloguePreviewPath.empty() &&
        previewPlayer.status.load()==audition::Result::Playing &&
        EqualPaths(wlTracks[wlVisible[row]].path,cataloguePreviewPath);
}
void WlTogglePreview(int row);
// Native small images are transparent and follow the list's item redraw, so
// the icon does not depend on a symbol font being installed on Windows 7.
HIMAGELIST WlCreatePreviewIcons() {
    // The native report list leaves a small leading inset before its image.
    // Use a wider transparent canvas to balance the margins in the 30px column.
    constexpr int iconWidth=22,iconHeight=14;
    const COLORREF mask=RGB(255,0,255);
    HIMAGELIST images=ImageList_Create(iconWidth,iconHeight,ILC_COLOR24|ILC_MASK,2,0);
    HDC screen=GetDC(wlList);
    HDC dc=screen?CreateCompatibleDC(screen):nullptr;
    HBITMAP bitmap=screen?CreateCompatibleBitmap(screen,iconWidth,iconHeight):nullptr;
    HBRUSH background=CreateSolidBrush(mask),green=CreateSolidBrush(RGB(0,219,0));
    bool ok=images && dc && bitmap && background && green;
    if(ok){
        HGDIOBJ oldBitmap=SelectObject(dc,bitmap);
        HGDIOBJ oldBrush=SelectObject(dc,green);
        HGDIOBJ oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
        RECT area{0,0,iconWidth,iconHeight};
        FillRect(dc,&area,background);
        POINT triangle[]={{6,2},{16,7},{6,12}};
        Polygon(dc,triangle,3);
        // Deselect before copying the bitmap into the image list.
        SelectObject(dc,oldBitmap);
        ok=ImageList_AddMasked(images,bitmap,mask)==0;
        SelectObject(dc,bitmap);
        FillRect(dc,&area,background);
        RECT square{6,2,16,12};
        FillRect(dc,&square,green);
        SelectObject(dc,oldBitmap);
        if(ok)ok=ImageList_AddMasked(images,bitmap,mask)==1;
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    }
    if(background)DeleteObject(background);
    if(green)DeleteObject(green);
    if(bitmap)DeleteObject(bitmap);
    if(dc)DeleteDC(dc);
    if(screen)ReleaseDC(wlList,screen);
    if(!ok && images){ImageList_Destroy(images);images=nullptr;}
    return images;
}

// Keep scrolling the results even when an edit field or button has focus.
// Windows 7 often routes mouse-wheel messages to the focused child.
bool WlHandleViewKey(WPARAM wp, LPARAM lp) {
    if(wp!=VK_F11 && !(wp==VK_ESCAPE && wlFullScreen)) return false;
    if(!(lp & (1LL<<30))) WlToggleFullScreen();
    return true;
}
void WlScrollResults(WPARAM wp) {
    if(!wlList || !IsWindow(wlList)) return;
    wlWheelRemainder+=GET_WHEEL_DELTA_WPARAM(wp);
    const int ticks=wlWheelRemainder/WHEEL_DELTA;
    wlWheelRemainder%=WHEEL_DELTA;
    if(!ticks) return;
    int rowHeight=18;
    RECT item{};
    if(ListView_GetItemCount(wlList)>0 && ListView_GetItemRect(wlList,0,&item,LVIR_BOUNDS))
        rowHeight=std::max(12,(int)(item.bottom-item.top));
    ListView_Scroll(wlList,0,-ticks*rowHeight*3);
}
LRESULT CALLBACK WlWheelChildProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,
                                  UINT_PTR,DWORD_PTR wheelPassthrough) {
    if(msg==WM_KEYDOWN && WlHandleViewKey(wp,lp)) return 0;
    if(msg==WM_MOUSEWHEEL && !wheelPassthrough) {WlScrollResults(wp);return 0;}
    return DefSubclassProc(hwnd,msg,wp,lp);
}
// The entire preview cell is a button, including the transparent padding.
// Native subitem hit testing may report only the small image/label as an item.
int WlPreviewHitRow(HWND list,POINT point) {
    HWND header=ListView_GetHeader(list);
    RECT column{},client{};
    if(!header || !Header_GetItemRect(header,WlPlay,&column) ||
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
    return WlPreviewRow(row) && ListView_GetItemRect(list,row,&item,LVIR_BOUNDS) &&
        point.y>=item.top && point.y<item.bottom?row:-1;
}
// Owner-data lists can retain a cached partial blit during native scrolling
// on classic Windows. Invalidate the entire viewport (including the header)
// after all scroll paths, even if the first row index did not change.
LRESULT CALLBACK WlListProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_KEYDOWN && WlHandleViewKey(wp,lp)) return 0;
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
        wlPreviewPressed=false;
        const int row=WlPreviewHitRow(hwnd,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        if(row>=0){
            // Treat the icon as a button, without disturbing Ctrl/Shift
            // multiselection or invoking the title's double-click action.
            wlPreviewPressed=true;
            WlTogglePreview(row);return 0;
        }
    }
    if(msg==WM_LBUTTONUP && wlPreviewPressed){wlPreviewPressed=false;return 0;}
    if(msg!=WM_MOUSEWHEEL && msg!=WM_MOUSEHWHEEL && msg!=WM_VSCROLL &&
       msg!=WM_HSCROLL && msg!=WM_KEYDOWN && msg!=WM_SIZE &&
       msg!=LVM_SCROLL && msg!=LVM_ENSUREVISIBLE && msg!=LVM_SETCOLUMNWIDTH)
        return DefSubclassProc(hwnd,msg,wp,lp);
    const LRESULT result=DefSubclassProc(hwnd,msg,wp,lp);
    if(IsWindowVisible(hwnd))
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    return result;
}
void WlAttachWheel(HWND child) {
    if(child) SetWindowSubclass(child,WlWheelChildProc,1,0);
}


std::wstring WlTrim(const std::wstring& s) {
    size_t a=s.find_first_not_of(L" \t\r\n");
    if(a==std::wstring::npos) return L"";
    size_t b=s.find_last_not_of(L" \t\r\n");
    return s.substr(a,b-a+1);
}
std::wstring WlFolderLabel(const std::wstring& path) {
    const auto slash=path.find_last_of(L"\\/");
    if(slash==std::wstring::npos) return L"(root)";
    const std::wstring parent=path.substr(0,slash);
    const auto previous=parent.find_last_of(L"\\/");
    if(previous==std::wstring::npos) return parent;
    const auto before=parent.substr(0,previous);
    if(before.empty() || before.back()==L':') return parent.substr(previous+1);
    const auto beforeSlash=before.find_last_of(L"\\/");
    const std::wstring second=beforeSlash==std::wstring::npos?before:before.substr(beforeSlash+1);
    return second+L"\\"+parent.substr(previous+1);
}
bool WlAudioFile(const std::wstring& name) {
    const auto dot=name.find_last_of(L'.');
    if(dot==std::wstring::npos) return false;
    std::wstring ext=name.substr(dot);
    std::transform(ext.begin(),ext.end(),ext.begin(),towlower);
    return ext==L".mp3" || ext==L".flac" || ext==L".m4a" ||
           ext==L".ogg" || ext==L".oga" || ext==L".aif" || ext==L".aiff" || ext==L".aifc" ||
           ext==L".wav" || ext==L".wma" || ext==L".aac";
}
// Only matching analysis metadata qualifies a file for this library.
// Read the sidecar without loading waveform peaks.
bool WlCachedTrack(const std::wstring& path,LibraryTrack& out) {
    FileStamp stamp{};
    if(!ReadFileStamp(path,stamp)) return false;
    Task task{path,stamp};
    int key=-2,bpm=-2;
    ReadTrackMetadata(task,key,bpm);
    // Only analyzed titles qualify, whether from the full waveform cache
    // or from lightweight Index Folder metadata.
    ReadEnergy(task,out.rawEnergy,&out.promotion);
    out.energy=wavecue::lamps::level(out.rawEnergy,out.promotion);
    if(key==-2 && bpm==-2 && !out.energy) return false;
    out.path=path;
    const size_t slash=path.find_last_of(L"\\/");
    out.name=slash==std::wstring::npos?path:path.substr(slash+1);
    out.folder=WlFolderLabel(path);
    if(key>=0) out.key=harmonic::Camelot(key);
    if(bpm>=80) {
        out.bpm=bpm;
        if(ReadBpmChoice(path)) out.bpm=bpm>=110?bpm/2:bpm*2;
    }
    return true;
}
// A single low-priority worker owns the scan. Only the window thread
// publishes results. The worker never sends messages or touches controls.
struct WlJob {
    std::atomic<bool> cancel{false},done{false};
    enum Stage { Discover, Order, Read, Filter, Sort, Group };
    std::atomic<int> stage{Discover};
    std::atomic<size_t> count{0},total{0},hits{0};
    bool scan=false,failed=false,ascending=true;
    int column=0,bpm=0,energy=0,selected=-1,selectedRow=-1;
    uint64_t generation=0,revision=0;
    std::wstring signature,key;
    std::vector<std::wstring> roots,collapsed,headers;
    std::vector<LibraryTrack> tracks;
    std::vector<int> visible;
    size_t matches=0;
};
std::unique_ptr<WlJob> wlJob;
std::thread wlWorker;
HWND wlProgress=nullptr;
constexpr UINT_PTR wlTimer=3408;
void WlTogglePreview(int row) {
    if(wlJob || !WlPreviewRow(row))return;
    if(WlPreviewPlaying(row)){StopCataloguePreview();return;}
    const auto& path=wlTracks[wlVisible[row]].path;
    if(!wavecue::preview::can_open(path,previewEndpoint)){
        SetWindowTextW(wlInfo,L"Preview: choose a headphone output in Audio Preview.");
        return;
    }
    if(g_mode==ModePreview){
        StopPreview(true);
        g_status=L"PREVIEW : arrete.";
        InvalidateRect(g_hwnd,nullptr,FALSE);
    }
    StopCataloguePreview();
    if(!SetTimer(wlWindow,wlPreviewTimer,100,nullptr)){
        SetWindowTextW(wlInfo,L"Preview timer unavailable.");return;
    }
    cataloguePreviewPath=path;
    previewPlayer.start(path,previewEndpoint,0,true);
    WlPreviewChanged();
}
void WlPollPreview() {
    if(cataloguePreviewPath.empty()){WlPreviewChanged();return;}
    const auto state=previewPlayer.status.load();
    if(state==audition::Result::Playing)return;
    StopCataloguePreview();
    if(state==audition::Result::OutputError)
        SetWindowTextW(wlInfo,L"Preview: headphone output unavailable.");
    else if(state==audition::Result::FileError)
        SetWindowTextW(wlInfo,L"Preview: unable to open, read duration or seek in the file.");
}
void WlScanFolder(WlJob& job,std::vector<std::wstring>& paths,const std::wstring& folder,int depth) {
    if(depth>35 || job.cancel.load()) return;
    WIN32_FIND_DATAW data{};
    HANDLE found=FindFirstFileW((folder+L"\\*").c_str(),&data);
    if(found==INVALID_HANDLE_VALUE) return;
    struct Guard { HANDLE h; ~Guard(){FindClose(h);} } guard{found};
    do {
        if(job.cancel.load()) return;
        if(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) continue;
        const std::wstring name=data.cFileName;
        if(name==L"." || name==L"..") continue;
        if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
            WlScanFolder(job,paths,folder+L"\\"+name,depth+1);
        else if(WlAudioFile(name)) {
            paths.push_back(folder+L"\\"+name);
            job.count=paths.size();
        }
    } while(FindNextFileW(found,&data));
}
bool WlPathLess(const std::wstring& a,const std::wstring& b) {
    const size_t x=a.find_last_of(L"\\/")+1,y=b.find_last_of(L"\\/")+1;
    const int dir=_wcsnicmp(a.c_str(),b.c_str(),std::min(x,y));
    if(dir) return dir<0;
    if(x!=y) return x<y;
    return _wcsicmp(a.c_str()+x,b.c_str()+y)<0;
}
void WlReadCatalog(WlJob& job) {
    std::vector<std::wstring> paths;
    for(const auto& root:job.roots) WlScanFolder(job,paths,root,0);
    if(job.cancel.load()) return;
    job.stage=WlJob::Order;
    std::sort(paths.begin(),paths.end(),WlPathLess);
    paths.erase(std::unique(paths.begin(),paths.end(),[](const auto& a,const auto& b){
        return _wcsicmp(a.c_str(),b.c_str())==0;
    }),paths.end());
    job.total=paths.size();
    job.count=0;
    job.stage=WlJob::Read;
    for(auto& path:paths) {
        if(job.cancel.load()) return;
        LibraryTrack track;
        if(WlCachedTrack(path,track)) {
            job.tracks.push_back(std::move(track));
            job.hits=job.tracks.size();
        }
        std::wstring().swap(path);
        ++job.count;
    }
}
// Windows-native UTF-16 folder lists, with the former single-folder file
// retained as a migration source. Only catalogue selections are saved here.
std::wstring WlNormalizedFolder(std::wstring folder) {
    folder=WlTrim(folder);
    while(folder.size()>3 && (folder.back()==L'\\'||folder.back()==L'/'))
        folder.pop_back();
    return folder;
}
bool WlAddFolder(std::vector<std::wstring>& folders,const std::wstring& raw) {
    const std::wstring path=WlNormalizedFolder(raw);
    const DWORD attrs=GetFileAttributesW(path.c_str());
    if(path.empty() || attrs==INVALID_FILE_ATTRIBUTES ||
       !(attrs&FILE_ATTRIBUTE_DIRECTORY)) return false;
    for(const auto& old:folders)
        if(_wcsicmp(old.c_str(),path.c_str())==0) return false;
    folders.push_back(path);
    return true;
}
void WlSaveFoldersTo(const wchar_t* file,const std::vector<std::wstring>& paths) {
    if(g_dataDir.empty()) return;
    FILE* f=nullptr;
    if(_wfopen_s(&f,(g_dataDir+L"\\"+file).c_str(),L"wb")!=0 || !f) return;
    const wchar_t bom=0xFEFF;
    fwrite(&bom,sizeof(bom),1,f);
    for(const auto& path:paths) {
        fwrite(path.data(),sizeof(wchar_t),path.size(),f);
        const wchar_t newline=L'\n';
        fwrite(&newline,sizeof(wchar_t),1,f);
    }
    fclose(f);
}
bool WlLoadFoldersFrom(const wchar_t* file,std::vector<std::wstring>& folders) {
    if(g_dataDir.empty()) return false;
    FILE* f=nullptr;
    if(_wfopen_s(&f,(g_dataDir+L"\\"+file).c_str(),L"rb")!=0 || !f) return false;
    wchar_t bom=0;
    if(fread(&bom,sizeof(bom),1,f)!=1 || bom!=0xFEFF) {
        fclose(f);
        return true;
    }
    std::wstring line;
    wchar_t ch=0;
    while(fread(&ch,sizeof(ch),1,f)==1) {
        if(ch==L'\n') {
            WlAddFolder(folders,line);
            line.clear();
        } else if(ch!=L'\r' && line.size()<32767) line.push_back(ch);
    }
    if(!line.empty()) WlAddFolder(folders,line);
    fclose(f);
    return true;
}
void WlSaveRoot() {
    WlSaveFoldersTo(L"wave_catalogue_folders.txt",wlFolders);
}
void WlLoadRoot() {
    if(wlFoldersLoaded) return;
    wlFoldersLoaded=true;
    if(!WlLoadFoldersFrom(L"wave_catalogue_folders.txt",wlFolders))
        WlLoadFoldersFrom(L"wave_library_root.txt",wlFolders);
}
void WlLoadIndexFolders() {
    if(wlIndexFoldersLoaded) return;
    wlIndexFoldersLoaded=true;
    WlLoadRoot();
    if(!WlLoadFoldersFrom(L"wave_catalogue_index_folders.txt",wlIndexFolders))
        wlIndexFolders=wlFolders;
}
std::wstring WlFolderSummary(const std::vector<std::wstring>& folders) {
    if(folders.empty()) return L"No folders selected";
    if(folders.size()==1) return folders.front();
    return std::to_wstring(folders.size())+L" folders selected";
}
std::wstring WlFolderSignature(const std::vector<std::wstring>& folders) {
    std::wstring joined;
    for(const auto& folder:folders) {
        joined+=folder;
        joined+=L'\n';
    }
    return joined;
}
// Shared last navigation location, separate from selected search/index roots.
// This is persisted so the folder picker also remembers after restarting Winamp.
std::wstring wlPickerLastFolder;
bool wlPickerLocationLoaded=false;
void WlLoadPickerLocation() {
    if(wlPickerLocationLoaded) return;
    wlPickerLocationLoaded=true;
    std::vector<std::wstring> saved;
    if(WlLoadFoldersFrom(L"wave_catalogue_picker_location.txt",saved) && !saved.empty())
        wlPickerLastFolder=saved.front();
}
void WlRememberPickerLocation(const std::wstring& path) {
    if(path.empty()) return;
    wlPickerLastFolder=path;
    WlSaveFoldersTo(L"wave_catalogue_picker_location.txt",{path});
}
bool WlChooseFolder(HWND owner,std::vector<std::wstring>& folders) {
    WlLoadPickerLocation();
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const bool uninit=SUCCEEDED(com);
    bool added=false;
    bool dialogAvailable=false;
    IFileOpenDialog* dialog=nullptr;
    if(SUCCEEDED(com)) {
        if(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,
            CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))) && dialog) {
            dialogAvailable=true;
            DWORD options=0;
            if(SUCCEEDED(dialog->GetOptions(&options)))
                dialog->SetOptions((options|FOS_PICKFOLDERS|FOS_ALLOWMULTISELECT)
                                   & ~FOS_FORCEFILESYSTEM);
            dialog->SetTitle(L"Add music folders (Ctrl/Shift for multiple)");
            const std::wstring initial=!wlPickerLastFolder.empty()
                ? wlPickerLastFolder
                : (!folders.empty()?folders.back():L"");
            if(!initial.empty()) {
                IShellItem* start=nullptr;
                if(SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(),
                    nullptr,IID_PPV_ARGS(&start))) && start) {
                    dialog->SetFolder(start);
                    start->Release();
                }
            }
            if(SUCCEEDED(dialog->Show(owner))) {
                IShellItemArray* results=nullptr;
                if(SUCCEEDED(dialog->GetResults(&results)) && results) {
                    DWORD count=0;
                    results->GetCount(&count);
                    std::wstring firstPath;
                    for(DWORD i=0;i<count;++i) {
                        IShellItem* item=nullptr;
                        if(FAILED(results->GetItemAt(i,&item)) || !item) continue;
                        PWSTR path=nullptr;
                        if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)) &&
                           path) {
                            if(firstPath.empty()) firstPath=path;
                            if(WlAddFolder(folders,path)) added=true;
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                    results->Release();
                    // Open the containing directory next time, so sibling folders
                    // are easy to select in one Ctrl/Shift operation.
                    if(!firstPath.empty()) {
                        const auto slash=firstPath.find_last_of(L"\\/");
                        if(slash!=std::wstring::npos)
                            WlRememberPickerLocation(firstPath.substr(0,slash+1));
                        else WlRememberPickerLocation(firstPath);
                    }
                }
            }
            dialog->Release();
        }
    }
    if(uninit) CoUninitialize();
    if(dialogAvailable) return added;
    // Legacy Shell fallback for unusual COM configurations.
    BROWSEINFOW bi{};
    bi.hwndOwner=owner;
    bi.lpszTitle=L"Add a music folder (including subfolders)";
    bi.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST selected=SHBrowseForFolderW(&bi);
    if(!selected) return false;
    wchar_t path[MAX_PATH]{};
    const bool valid=SHGetPathFromIDListW(selected,path)!=FALSE;
    CoTaskMemFree(selected);
    if(valid) {
        const std::wstring picked=path;
        const auto slash=picked.find_last_of(L"\\/");
        WlRememberPickerLocation(slash==std::wstring::npos?picked:picked.substr(0,slash+1));
    }
    return valid && WlAddFolder(folders,path);
}
// Popup shows the active paths and permits removing one without clearing all.
bool WlFolderMenu(HWND owner,HWND anchor,std::vector<std::wstring>& folders) {
    if(folders.empty() || !anchor) return false;
    HMENU menu=CreatePopupMenu();
    if(!menu) return false;
    for(size_t i=0;i<folders.size() && i<200;++i) {
        std::wstring name=L"Remove: "+folders[i];
        AppendMenuW(menu,MF_STRING,static_cast<UINT_PTR>(i+1),name.c_str());
    }
    RECT rect{};
    GetWindowRect(anchor,&rect);
    const int selected=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_LEFTALIGN|
        TPM_TOPALIGN|TPM_RIGHTBUTTON,rect.left,rect.bottom,0,owner,nullptr);
    DestroyMenu(menu);
    if(selected<1 || static_cast<size_t>(selected)>folders.size()) return false;
    folders.erase(folders.begin()+selected-1);
    return true;
}
void WlUpdateFolderField() {
    if(wlPath && IsWindow(wlPath))
        SetWindowTextW(wlPath,WlFolderSummary(wlFolders).c_str());
}
void WlRebuild();
void WlFoldersChanged() {
    StopCataloguePreview();
    WlSaveRoot();
    WlUpdateFolderField();
    ListView_SetItemCountEx(wlList,0,0);
    wlVisible.clear();wlHeaders.clear();
    wlTracks.clear();
    wlCatalogReady=false;
    wlCatalogFolderSignature.clear();
    wlAppliedKey.clear();
    wlAppliedBpm=0;
    wlSearchSubmitted=false;
    WlRebuild();
    if(wlInfo) SetWindowTextW(wlInfo,
        L"Folders changed. Set filters and click Search.");
}
// 0 = outside range, 1 = direct match, 2 = half/double-tempo match.
// Always prefer the direct value when both representations are eligible.
int WlTempoMatch(int bpm,int target) {
    if(target<=0) return 1;
    if(bpm<=0) return 0;
    if(std::abs(bpm-target)<=10) return 1;
    if(std::abs(bpm*2-target)<=10 || std::abs(bpm-target*2)<=20) return 2;
    return 0;
}
bool WlCollapsed(const std::wstring& folder) {
    return std::find(wlCollapsed.begin(),wlCollapsed.end(),folder)!=wlCollapsed.end();
}
// Natural Camelot order: 1A, 1B, 2A, 2B, ..., 12B.
// Missing musical data is always placed after analyzed values.
int WlCamelotOrder(const std::wstring& key) {
    if(key.empty()) return 1000;
    const wchar_t* p=key.c_str();
    wchar_t* end=nullptr;
    const long n=wcstol(p,&end,10);
    if(n<1 || n>12 || !end || (*end!=L'A' && *end!=L'B') || end[1]!=0)
        return 1000;
    return static_cast<int>((n-1)*2+(*end==L'B'?1:0));
}
bool WlTrackLess(const LibraryTrack& x,const LibraryTrack& y,int column,bool ascending) {
    if(column==1) {
        const int kx=WlCamelotOrder(x.key),ky=WlCamelotOrder(y.key);
        if(kx!=ky) {
            if(kx==1000) return false;
            if(ky==1000) return true;
            return ascending?kx<ky:kx>ky;
        }
    } else if(column==2) {
        const bool mx=x.bpm<=0,my=y.bpm<=0;
        if(mx!=my) return !mx;
        if(!mx && x.bpm!=y.bpm)
            return ascending?x.bpm<y.bpm:x.bpm>y.bpm;
    } else if(column==3 && x.energy!=y.energy) {
        if(!x.energy || !y.energy)return x.energy!=0;
        return ascending?x.energy<y.energy:x.energy>y.energy;
    }
    // Stable, deterministic folder-path order followed by filename.
    return _wcsicmp(x.path.c_str(),y.path.c_str())<0;
}
void WlBuildView(WlJob& j) {
    const auto& tracks=j.scan?j.tracks:wlTracks;
    j.stage=WlJob::Filter;
    std::vector<size_t> matches;
    for(size_t t=0;t<tracks.size();++t) {
        if(j.cancel.load()) return;
        const auto& track=tracks[t];
        if(!j.key.empty() && track.key!=j.key) continue;
        if(!WlTempoMatch(track.bpm,j.bpm)) continue;
        if(j.energy && track.energy!=j.energy) continue;
        matches.push_back(t);
    }
    j.matches=matches.size();
    if(j.column) {
        j.stage=WlJob::Sort;
        std::sort(matches.begin(),matches.end(),[&](size_t a,size_t b){
            return WlTrackLess(tracks[a],tracks[b],j.column,j.ascending);
        });
    }
    j.stage=WlJob::Group;
    std::sort(j.collapsed.begin(),j.collapsed.end());
    bool hidden=false;
    for(size_t t:matches) {
        if(j.cancel.load()) return;
        const auto& folder=tracks[t].folder;
        if(j.headers.empty() || j.headers.back()!=folder) {
            hidden=std::binary_search(j.collapsed.begin(),j.collapsed.end(),folder);
            j.headers.push_back(folder);
            j.visible.push_back(-static_cast<int>(j.headers.size()));
        }
        if(hidden) continue;
        if(static_cast<int>(t)==j.selected) j.selectedRow=static_cast<int>(j.visible.size());
        j.visible.push_back(static_cast<int>(t));
    }
}
void WlRun(WlJob* job) {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    try {
        if(job->scan) WlReadCatalog(*job);
        if(!job->cancel.load()) WlBuildView(*job);
    } catch(...) {job->failed=true;}
    job->done=true;
}
void WlPaintProgress(const DRAWITEMSTRUCT& d) {
    HDC dc=d.hDC;
    FillRect(dc,&d.rcItem,(HBRUSH)GetStockObject(BLACK_BRUSH));
    if(!wlJob) return;
    auto& j=*wlJob;
    int stage=j.stage.load();
    auto count=j.count.load(),total=j.total.load();
    const wchar_t* labels[]={L"Finding audio files",L"Sorting paths and removing duplicates",
        L"Reading cached key, BPM and energy",L"Matching search filters",
        L"Sorting matches",L"Grouping results by folder"};
    std::wstring detail;
    bool measured=stage==WlJob::Read && total;
    if(stage==WlJob::Discover) detail=std::to_wstring(count)+L" audio files found";
    if(measured) detail=std::to_wstring(count)+L" / "+std::to_wstring(total)+L" files   -   "+
        std::to_wstring(j.hits.load())+L" cached   -   "+std::to_wstring(100ULL*count/total)+L"%";
    int saved=SaveDC(dc);
    if(!saved)return;
    SetBkMode(dc,TRANSPARENT);
    if(wlBoldFont) SelectObject(dc,wlBoldFont);
    const LONG cx=(d.rcItem.left+d.rcItem.right)/2;
    const LONG cy=(d.rcItem.top+d.rcItem.bottom)/2;
    RECT title{6,cy-37,2*cx-6,cy-10},subtitle{6,cy+10,2*cx-6,cy+35};
    SetTextColor(dc,RGB(255,222,75));
    DrawTextW(dc,j.cancel.load()?L"Cancelling...":labels[stage],-1,&title,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    // Recessed, segmented green meter, with a moving block during discovery.
    RECT meter{cx-154,cy-7,cx+154,cy+7};
    DrawEdge(dc,&meter,EDGE_SUNKEN,BF_RECT);
    const int lit=measured?int(38ULL*count/total):0;
    const int pos=std::abs(int((GetTickCount()/100)%66)-33);
    for(int i=0;i<38;++i) {
        const LONG x=cx-151+i*8;
        RECT segment{x,cy-4,x+6,cy+4};
        const bool on=measured?i<lit:(i>=pos && i<pos+5);
        RectFill(dc,segment,on?RGB(0,235,0):RGB(0,50,0));
    }
    if(g_font) SelectObject(dc,g_font);
    SetTextColor(dc,RGB(0,235,0));
    DrawTextW(dc,detail.c_str(),-1,&subtitle,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    RestoreDC(dc,saved);
}
void WlBusy(bool busy) {
    for(int id:{WL_BROWSE,WL_FOLDERS,WL_CLEAR,WL_KEY,WL_BPM,WL_ENERGY,WL_OPEN,WL_ADD})
        EnableWindow(GetDlgItem(wlWindow,id),!busy);
    SetDlgItemTextW(wlWindow,WL_REFRESH,busy?L"Cancel":L"Search");
    if(busy && !wlJob->scan) return;
    ShowWindow(wlList,busy?SW_HIDE:SW_SHOWNA);
    ShowWindow(wlProgress,busy?SW_SHOWNA:SW_HIDE);
}
void WlTick() {
    if(!wlJob) return;
    if(!wlJob->done.load()) {
        if(!wlJob->scan && (GetWindowLongW(wlList,GWL_STYLE)&WS_VISIBLE)) {
            ShowWindow(wlList,SW_HIDE);
            ShowWindow(wlProgress,SW_SHOWNA);
            SetTimer(wlWindow,wlTimer,100,nullptr);
        }
        InvalidateRect(wlProgress,nullptr,FALSE);return;
    }
    KillTimer(wlWindow,wlTimer);
    wlWorker.join();
    auto j=std::move(wlJob);
    if(j->failed || j->cancel.load()) {
        wlSearchSubmitted=false;
        ListView_SetItemCountEx(wlList,0,0);
        wlVisible.clear();wlHeaders.clear();
        SetWindowTextW(wlInfo,j->failed?L"Search failed. Try fewer folders.":L"Search cancelled.");
    } else {
        const int top=j->scan?0:ListView_GetTopIndex(wlList);
        ListView_SetItemCountEx(wlList,0,0);
        if(j->scan) {
            wlTracks.swap(j->tracks);
            wlCatalogFolderSignature.swap(j->signature);
            wlCatalogIndexGeneration=j->generation;
            wlEnergyRevision=j->revision;
            wlCatalogReady=true;
        }
        wlHeaders.swap(j->headers);
        wlVisible.swap(j->visible);
        ListView_SetItemCountEx(wlList,static_cast<int>(wlVisible.size()),0);
        if(j->selectedRow>=0)
            ListView_SetItemState(wlList,j->selectedRow,LVIS_SELECTED,LVIS_SELECTED);
        RECT first{};
        if(top>0 && !wlVisible.empty() && ListView_GetItemRect(wlList,0,&first,LVIR_BOUNDS))
            ListView_Scroll(wlList,0,std::min(top,int(wlVisible.size())-1)*(first.bottom-first.top));
        SetWindowTextW(wlInfo,(std::to_wstring(j->matches)+L" cached tracks matching filters").c_str());
    }
    WlBusy(false);
}
void WlRebuild() {
    if(!wlList || wlJob) return;
    StopCataloguePreview(); // Do not leave an invisible audition after changing results.
    if(!wlSearchSubmitted) {
        ListView_SetItemCountEx(wlList,0,0);
        wlVisible.clear();wlHeaders.clear();
        SetWindowTextW(wlInfo,L"Choose Camelot, BPM or Energy to display results");
        return;
    }
    try {
        auto j=std::make_unique<WlJob>();
        j->key=wlAppliedKey;j->bpm=wlAppliedBpm;j->energy=wlAppliedEnergy;
        j->column=wlSortColumn;j->ascending=wlSortAscending;j->collapsed=wlCollapsed;
        j->signature=WlFolderSignature(wlFolders);
        j->revision=g_energyRevision.load();
        const bool idle=!g_indexRunning.load();
        j->generation=idle?g_indexGeneration.load():0;
        j->scan=!wlCatalogReady || wlCatalogFolderSignature!=j->signature ||
            (idle && (wlEnergyRevision!=j->revision || wlCatalogIndexGeneration!=j->generation));
        if(j->scan) j->roots=wlFolders;
        const int selected=ListView_GetNextItem(wlList,-1,LVNI_SELECTED);
        if(!j->scan && selected>=0 && selected<int(wlVisible.size())) j->selected=wlVisible[selected];
        if(!SetTimer(wlWindow,wlTimer,j->scan?100:25,nullptr)) {
            SetWindowTextW(wlInfo,L"Search timer unavailable.");return;
        }
        wlWorker=std::thread(WlRun,j.get());
        wlJob=std::move(j);
    } catch(...) {
        KillTimer(wlWindow,wlTimer);
        SetWindowTextW(wlInfo,L"Could not start search.");return;
    }
    SetWindowTextW(wlInfo,L"Searching cached tracks...");
    WlBusy(true);
}
void WlRefresh() {
    if(wlFolders.empty()) {
        if(wlInfo) SetWindowTextW(wlInfo,L"Add one or more music folders with +");
        return;
    }
    wchar_t keyText[24]{},bpmText[24]{};
    if(wlKey) GetWindowTextW(wlKey,keyText,24);
    if(wlBpm) GetWindowTextW(wlBpm,bpmText,24);
    const int rawTarget=_wtoi(bpmText);
    const int target=(rawTarget>=1 && rawTarget<=500)?rawTarget:0;
    std::wstring key=WlTrim(keyText);
    std::transform(key.begin(),key.end(),key.begin(),towupper);
    const int chosen=wlEnergy?int(SendMessageW(wlEnergy,CB_GETCURSEL,0,0)):0;
    wlAppliedEnergy=(chosen>=1 && chosen<=5)?chosen:0;
    if(key.empty() && target==0 && !wlAppliedEnergy) {
        wlSearchSubmitted=false;
        wlAppliedKey.clear();
        wlAppliedBpm=0;
        WlRebuild();
        return;
    }
    wlAppliedKey=key;
    wlAppliedBpm=target;
    wlSearchSubmitted=true;
    WlRebuild();
}
int WlSelectedTrack() {
    if(!wlList) return -1;
    const int selected=ListView_GetNextItem(wlList,-1,LVNI_SELECTED);
    if(selected<0 || selected>=(int)wlVisible.size()) return -1;
    return wlVisible[selected];
}
void WlOpenFolder() {
    const int index=WlSelectedTrack();
    if(index<0 || index>=(int)wlTracks.size()) return;
    const auto& path=wlTracks[index].path;
    // The Shell API reuses an Explorer window displaying this directory
    // when possible, then highlights the selected file (Windows 7+).
    // /select always starts a new window, so retain it only as fallback.
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    PIDLIST_ABSOLUTE filePidl=nullptr;
    HRESULT opened=E_FAIL;
    if(SUCCEEDED(com) || com==RPC_E_CHANGED_MODE) {
        if(SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&filePidl,0,nullptr))
           && filePidl) {
            PIDLIST_ABSOLUTE folderPidl=ILClone(filePidl);
            if(folderPidl && ILRemoveLastID(folderPidl)) {
                PCUITEMID_CHILD child=ILFindLastID(filePidl);
                opened=SHOpenFolderAndSelectItems(folderPidl,1,&child,0);
            }
            if(folderPidl) CoTaskMemFree(folderPidl);
        }
        if(filePidl) CoTaskMemFree(filePidl);
    }
    if(SUCCEEDED(com)) CoUninitialize();
    if(FAILED(opened)) {
        const std::wstring args=L"/select,\""+path+L"\"";
        ShellExecuteW(wlWindow,L"open",L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);
    }
}
void WlAddToPlanner() {
    if(!wlList || spDuplicateReview) return;
    // Ctrl/Shift selection is native. Walk it in display order, skipping folder headers.
    std::vector<int> selected;
    for(int row=ListView_GetNextItem(wlList,-1,LVNI_SELECTED);
        row>=0 && row<(int)wlVisible.size();
        row=ListView_GetNextItem(wlList,row,LVNI_SELECTED)) {
        const int index=wlVisible[row];
        if(index>=0 && index<(int)wlTracks.size()) selected.push_back(index);
    }
    if(selected.empty()) return;
    if(spSortJob){
        MessageBoxW(wlWindow,L"Wait for Set Planner sorting to finish before adding tracks.",
            L"WaveCue - Set Planner",MB_OK|MB_ICONINFORMATION);
        return;
    }
    // Snapshot the selected catalogue rows before opening the Planner or a
    // modal import dialog: the catalogue can refresh its visible results.
    std::vector<PlannerRow> incoming;
    incoming.reserve(selected.size());
    for(int index:selected){
        const auto& found=wlTracks[index];
        PlannerRow row;
        row.path=found.path;row.title=found.name;row.key=found.key;
        row.bpm=found.bpm;row.rawEnergy=found.rawEnergy;row.promotion=found.promotion;
        incoming.push_back(std::move(row));
    }
    ShowSetPlanner();
    if(!spWindow || !IsWindow(spWindow)) return;
    if(!SpReviewDuplicates(spRows,incoming) || incoming.empty())return;
    SpSnapshot();
    int insert=(int)spRows.size();
    for(int i=0;i<(int)spRows.size();++i)
        if(spRows[i].type==2) {insert=i;break;}
    // Insert the accepted tracks as one undoable transaction before reserve.
    spRows.insert(spRows.begin()+insert,std::make_move_iterator(incoming.begin()),
        std::make_move_iterator(incoming.end()));
    SpRender(insert,true);
}
// Window sizing stays on the UI thread. Moving the list and the loading
// overlay never starts a search or changes the in-memory catalogue.
void WlLayout(HWND hwnd) {
    if(!wlList || !wlProgress || !wlInfo || !wlPath) return;
    RECT r{};
    GetClientRect(hwnd,&r);
    const int w=r.right, h=r.bottom;
    if(w<wlMinWidth || h<wlMinHeight) return;
    RECT before{};
    GetWindowRect(wlList,&before);
    const int listWidth=w-16, listHeight=h-142;
    const bool widthChanged=before.right-before.left!=listWidth;
    const struct { HWND control; int x,y,w,h; } moves[]={
        {wlPath,8,9,w-196,26},
        {GetDlgItem(hwnd,WL_BROWSE),w-184,8,27,27},
        {GetDlgItem(hwnd,WL_FOLDERS),w-153,8,27,27},
        {GetDlgItem(hwnd,WL_CLEAR),w-122,8,46,27},
        {GetDlgItem(hwnd,WL_REFRESH),w-72,8,64,27},
        {wlList,8,74,listWidth,listHeight},
        {wlProgress,8,74,listWidth,listHeight},
        {GetDlgItem(hwnd,WL_OPEN),8,h-61,126,27},
        {GetDlgItem(hwnd,WL_ADD),w-151,h-61,143,27},
        {wlInfo,8,h-27,w-16,22}
    };
    HDWP batch=BeginDeferWindowPos(static_cast<int>(sizeof(moves)/sizeof(moves[0])));
    for(const auto& m:moves) {
        if(batch) batch=DeferWindowPos(batch,m.control,nullptr,m.x,m.y,m.w,m.h,
            SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(batch) EndDeferWindowPos(batch);
    else for(const auto& m:moves)
        MoveWindow(m.control,m.x,m.y,m.w,m.h,TRUE);
    if(widthChanged) {
        const int other=ListView_GetColumnWidth(wlList,WlPlay)+
            ListView_GetColumnWidth(wlList,WlKey)+ListView_GetColumnWidth(wlList,WlBpm)+
            ListView_GetColumnWidth(wlList,WlEnergy);
        // Keep room for a vertical scroll bar even when loading an empty list.
        const int first=std::max(140,listWidth-other-2*GetSystemMetrics(SM_CXEDGE)
            -GetSystemMetrics(SM_CXVSCROLL)-2);
        ListView_SetColumnWidth(wlList,WlTitle,first);
    }
    InvalidateRect(wlProgress,nullptr,FALSE);
}
void WlToggleFullScreen() {
    if(!wlWindow || !IsWindow(wlWindow) || IsIconic(wlWindow)) return;
    HWND hwnd=wlWindow;
    if(!wlFullScreen) {
        MONITORINFO mon{sizeof(MONITORINFO)};
        if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mon)) return;
        wlWindowedPlacement.length=sizeof(wlWindowedPlacement);
        if(!GetWindowPlacement(hwnd,&wlWindowedPlacement)) return;
        if(IsZoomed(hwnd)) ShowWindow(hwnd,SW_RESTORE);
        wlFullScreen=true;
        const LONG_PTR style=GetWindowLongPtrW(hwnd,GWL_STYLE);
        SetWindowLongPtrW(hwnd,GWL_STYLE,(style&~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW))|WS_POPUP);
        const RECT& m=mon.rcMonitor;
        SetWindowPos(hwnd,HWND_TOP,m.left,m.top,m.right-m.left,m.bottom-m.top,
            SWP_FRAMECHANGED|SWP_NOACTIVATE);
    } else {
        wlFullScreen=false;
        const LONG_PTR style=GetWindowLongPtrW(hwnd,GWL_STYLE);
        SetWindowLongPtrW(hwnd,GWL_STYLE,(style&~static_cast<LONG_PTR>(WS_POPUP))|wlWindowStyle);
        SetWindowPos(hwnd,nullptr,0,0,0,0,
            SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        SetWindowPlacement(hwnd,&wlWindowedPlacement);
    }
    WlLayout(hwnd);
}
LRESULT CALLBACK WlWndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_GETMINMAXINFO: {
        auto* limits=reinterpret_cast<MINMAXINFO*>(lp);
        RECT minRect{0,0,wlMinWidth,wlMinHeight};
        AdjustWindowRectEx(&minRect,wlWindowStyle,FALSE,WS_EX_APPWINDOW);
        if(!wlFullScreen) {
            limits->ptMinTrackSize.x=std::max(limits->ptMinTrackSize.x,minRect.right-minRect.left);
            limits->ptMinTrackSize.y=std::max(limits->ptMinTrackSize.y,minRect.bottom-minRect.top);
        }
        return 0;
    }
    case WM_ACTIVATE:
        // Child controls share this top-level activation. Moving between
        // catalogue controls is fine; activating another window ends audition.
        if(LOWORD(wp)==WA_INACTIVE || HIWORD(wp))StopCataloguePreview();
        break;
    case WM_SHOWWINDOW:
        if(!wp)StopCataloguePreview();
        break;
    case WM_SIZE:
        if(wp!=SIZE_MINIMIZED) WlLayout(hwnd);
        else StopCataloguePreview();
        return 0;
    case WM_KEYDOWN:
        if(WlHandleViewKey(wp,lp)) return 0;
        break;
    case WM_TIMER:
        if(wp==wlTimer){ WlTick();return 0; }
        if(wp==wlPreviewTimer){ WlPollPreview();return 0; }
        break;
    case WM_DRAWITEM:
        if(wp==WL_PROGRESS){ WlPaintProgress(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE; }
        break;
    case WM_MOUSEWHEEL:
        WlScrollResults(wp);
        return 0;
    case WM_ERASEBKGND: {
        RECT area{};
        GetClientRect(hwnd,&area);
        HBRUSH brush=CreateSolidBrush(RGB(37,37,53));
        FillRect((HDC)wp,&area,brush);
        DeleteObject(brush);
        return 1;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc=(HDC)wp;
        SetBkColor(dc,RGB(37,37,53));
        SetTextColor(dc,RGB(174,222,158));
        static HBRUSH purple=CreateSolidBrush(RGB(37,37,53));
        return (LRESULT)purple;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc=(HDC)wp;
        SetBkColor(dc,RGB(25,25,37));
        SetTextColor(dc,RGB(174,222,158));
        static HBRUSH field=CreateSolidBrush(RGB(25,25,37));
        return (LRESULT)field;
    }
    case WM_CREATE: {
        wlPath=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",WlFolderSummary(wlFolders).c_str(),
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|ES_READONLY,8,9,244,26,hwnd,
            (HMENU)(INT_PTR)WL_PATH,g_plugin.hDllInstance,nullptr);
        auto makeButton=[&](int id,const wchar_t* label,int x,int y,int w){
            HWND h=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                x,y,w,27,hwnd,(HMENU)(INT_PTR)id,g_plugin.hDllInstance,nullptr);
            if(g_font) SendMessageW(h,WM_SETFONT,(WPARAM)g_font,TRUE);
        };
        makeButton(WL_BROWSE,L"+",256,8,27);
        makeButton(WL_FOLDERS,L"▼",287,8,27);
        makeButton(WL_CLEAR,L"Clear",318,8,46);
        makeButton(WL_REFRESH,L"Search",368,8,64);
        CreateWindowExW(0,L"STATIC",L"Camelot",WS_CHILD|WS_VISIBLE,
            8,46,70,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlKey=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,80,42,52,25,hwnd,
            (HMENU)(INT_PTR)WL_KEY,g_plugin.hDllInstance,nullptr);
        CreateWindowExW(0,L"STATIC",L"BPM",WS_CHILD|WS_VISIBLE,
            147,46,42,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlBpm=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|ES_NUMBER,191,42,56,25,hwnd,
            (HMENU)(INT_PTR)WL_BPM,g_plugin.hDllInstance,nullptr);
        CreateWindowExW(0,L"STATIC",L"Energy",WS_CHILD|WS_VISIBLE,
            262,46,60,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlEnergy=CreateWindowExW(0,L"COMBOBOX",L"",
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,
            324,42,108,190,hwnd,(HMENU)(INT_PTR)WL_ENERGY,g_plugin.hDllInstance,nullptr);
        if(wlEnergy){
            if(g_font)SendMessageW(wlEnergy,WM_SETFONT,(WPARAM)g_font,TRUE);
            for(auto label:wlLevels)SendMessageW(wlEnergy,CB_ADDSTRING,0,(LPARAM)label);
            SendMessageW(wlEnergy,CB_SETCURSEL,0,0);
        }
        wlList=CreateWindowExW(WS_EX_CLIENTEDGE,L"SysListView32",L"",
            WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_OWNERDATA|LVS_SHAREIMAGELISTS|LVS_SHOWSELALWAYS|WS_TABSTOP,
            8,74,424,434,hwnd,(HMENU)(INT_PTR)WL_LIST,g_plugin.hDllInstance,nullptr);
        wlProgress=CreateWindowExW(WS_EX_CLIENTEDGE,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,
            8,74,424,434,hwnd,(HMENU)(INT_PTR)WL_PROGRESS,g_plugin.hDllInstance,nullptr);
        SetWindowSubclass(wlList,WlListProc,2,0);
        // Win7 owner-data subitems can disappear when the common control
        // reuses its internal double buffer while scrolling.
        ListView_SetExtendedListViewStyle(wlList,LVS_EX_FULLROWSELECT);
        ListView_SetUnicodeFormat(wlList,TRUE);
        ListView_SetBkColor(wlList,RGB(0,0,0));
        ListView_SetTextBkColor(wlList,RGB(0,0,0));
        ListView_SetTextColor(wlList,RGB(0,219,0));
        wlPreviewIcons=WlCreatePreviewIcons();
        if(wlPreviewIcons)ListView_SetImageList(wlList,wlPreviewIcons,LVSIL_SMALL);
        const wchar_t* columns[]={L"",L"Track / Folder",L"Key",L"BPM",L"Energy"};
        const int sizes[]={30,195,48,52,72};
        for(int i=0;i<WlColumnCount;++i){
            LVCOLUMNW column{};column.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
            column.pszText=const_cast<wchar_t*>(columns[i]);
            column.cx=sizes[i];column.iSubItem=i;
            ListView_InsertColumn(wlList,i,&column);
        }
        HFONT base=g_font?g_font:(HFONT)GetStockObject(DEFAULT_GUI_FONT);
        LOGFONTW bold{};
        if(GetObjectW(base,sizeof(bold),&bold)==sizeof(bold)) {
            bold.lfWeight=FW_BOLD;
            wlBoldFont=CreateFontIndirectW(&bold);
        }
        SendMessageW(wlList,WM_SETFONT,(WPARAM)(wlBoldFont?wlBoldFont:base),TRUE);
        for(HWND h:{wlPath,wlKey,wlBpm})
            if(h) SendMessageW(h,WM_SETFONT,(WPARAM)base,TRUE);
        makeButton(WL_OPEN,L"Open Folder",8,515,126);
        makeButton(WL_ADD,L"Add to Planner",289,515,143);
        wlInfo=CreateWindowExW(0,L"STATIC",L"Choose a folder and Search",
            WS_CHILD|WS_VISIBLE,8,549,424,22,hwnd,(HMENU)(INT_PTR)WL_INFO,
            g_plugin.hDllInstance,nullptr);
        if(g_font) SendMessageW(wlInfo,WM_SETFONT,(WPARAM)g_font,TRUE);
        // Route wheel events from focused controls to the result list.
        for(HWND child=GetWindow(hwnd,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            if(child!=wlList) {
                if(child==wlEnergy) SetWindowSubclass(child,WlWheelChildProc,1,1);
                else WlAttachWheel(child);
            }
        WlLayout(hwnd);
        return 0;
    }
    case WM_COMMAND: {
        const int id=LOWORD(wp);
        if(wlJob) {
            if(id==WL_REFRESH) wlJob->cancel=true;
            return 0;
        }
        if(id==WL_BROWSE) {
            if(WlChooseFolder(hwnd,wlFolders)) WlFoldersChanged();
        } else if(id==WL_FOLDERS) {
            if(WlFolderMenu(hwnd,GetDlgItem(hwnd,WL_FOLDERS),wlFolders))
                WlFoldersChanged();
        } else if(id==WL_CLEAR) {
            if(!wlFolders.empty()) {wlFolders.clear();WlFoldersChanged();}
        } else if(id==WL_REFRESH) WlRefresh();
        // EN_CHANGE deliberately does nothing: only Search submits filters.
        else if(id==WL_OPEN) WlOpenFolder();
        else if(id==WL_ADD) WlAddToPlanner();
        return 0;
    }
    case WM_NOTIFY: {
        const auto* hdr=reinterpret_cast<NMHDR*>(lp);
        if(hdr && hdr->hwndFrom==wlList) {
            if(hdr->code==LVN_ENDSCROLL){
                RedrawWindow(wlList,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
                return 0;
            }
            if(hdr->code==LVN_GETDISPINFOW) {
                auto& item=reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if(item.mask&LVIF_IMAGE)
                    item.iImage=item.iSubItem==WlPlay && wlPreviewIcons && WlPreviewRow(item.iItem)?
                        (WlPreviewPlaying(item.iItem)?1:0):I_IMAGENONE;
                if(!(item.mask&LVIF_TEXT) || !item.pszText || item.cchTextMax<=0) return 0;
                std::wstring value;
                if(item.iItem>=0 && item.iItem<int(wlVisible.size())) {
                    const int index=wlVisible[item.iItem];
                    if(index<0 && item.iSubItem==WlTitle && -index<=int(wlHeaders.size())) {
                        const auto& group=wlHeaders[-index-1];
                        value=(WlCollapsed(group)?L"[+] ":L"[-] ")+group;
                    } else if(index>=0 && index<int(wlTracks.size())) {
                        const auto& t=wlTracks[index];
                        switch(item.iSubItem) {
                        case WlPlay:
                            if(!wlPreviewIcons)value=WlPreviewPlaying(item.iItem)?L"■":L"▶";
                            break;
                        case WlTitle:value=L"  "+t.name;break;
                        case WlKey:value=t.key;break;
                        case WlBpm:value=t.bpm>0?std::to_wstring(t.bpm):L"--";break;
                        case WlEnergy:value=t.energy?wlLevels[t.energy]:L"--";break;
                        }
                    }
                }
                lstrcpynW(item.pszText,value.c_str(),item.cchTextMax);
                return 0;
            }
            if(wlJob && (hdr->code==NM_DBLCLK || hdr->code==LVN_COLUMNCLICK)) return 0;
            if(hdr->code==LVN_COLUMNCLICK) {
                const auto* click=reinterpret_cast<const NMLISTVIEW*>(lp);
                const int column=click->iSubItem-WlTitle;
                if(column>=0 && column<=3) {
                    if(column==0) {wlSortColumn=0;wlSortAscending=true;}
                    else if(wlSortColumn==column) wlSortAscending=!wlSortAscending;
                    else {wlSortColumn=column;wlSortAscending=true;}
                    WlRebuild();
                }
                return 0;
            }
            if(hdr->code==NM_DBLCLK) {
                const auto* hit=reinterpret_cast<NMITEMACTIVATE*>(lp);
                if(hit && hit->iItem>=0 && hit->iItem<(int)wlVisible.size()) {
                    const int val=wlVisible[hit->iItem];
                    if(val<0 && -val<=(int)wlHeaders.size()) {
                        const auto& group=wlHeaders[-val-1];
                        auto found=std::find(wlCollapsed.begin(),wlCollapsed.end(),group);
                        if(found==wlCollapsed.end()) wlCollapsed.push_back(group);
                        else wlCollapsed.erase(found);
                        WlRebuild();
                    } else if(val>=0 && hit->iSubItem!=WlPlay) WlOpenFolder();
                }
                return 0;
            }
            if(hdr->code==NM_CUSTOMDRAW) {
                auto* draw=reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
                if(draw->nmcd.dwDrawStage==CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if(draw->nmcd.dwDrawStage==CDDS_ITEMPREPAINT)
                    return CDRF_NOTIFYSUBITEMDRAW;
                if(draw->nmcd.dwDrawStage==(CDDS_ITEMPREPAINT|CDDS_SUBITEM)) {
                    const int i=(int)draw->nmcd.dwItemSpec;
                    const bool valid=i>=0 && i<(int)wlVisible.size();
                    const int trackIndex=valid?wlVisible[i]:-1;
                    const bool header=trackIndex<0;
                    const bool alternate=trackIndex>=0 &&
                        draw->iSubItem==WlBpm && wlAppliedBpm>0 &&
                        WlTempoMatch(wlTracks[trackIndex].bpm,wlAppliedBpm)==2;
                    draw->clrTextBk=RGB(0,0,0);
                    draw->clrText=header?RGB(165,210,151):
                        (alternate?RGB(255,230,85):RGB(0,219,0));
                    return CDRF_DODEFAULT;
                }
            }
        }
        break;
    }
    case WM_CLOSE:
        StopCataloguePreview();
        if(wlFullScreen) WlToggleFullScreen();
        ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:
        StopCataloguePreview();
        KillTimer(hwnd,wlPreviewTimer);
        KillTimer(hwnd,wlTimer);
        wlPreviewPressed=false;
        if(wlPreviewIcons){
            if(wlList && IsWindow(wlList))ListView_SetImageList(wlList,nullptr,LVSIL_SMALL);
            ImageList_Destroy(wlPreviewIcons);wlPreviewIcons=nullptr;
        }
        if(wlJob) wlJob->cancel=true;
        if(wlWorker.joinable()) wlWorker.join();
        wlJob.reset();wlProgress=nullptr;
        wlVisible.clear();wlHeaders.clear();
        if(wlBoldFont) {DeleteObject(wlBoldFont);wlBoldFont=nullptr;}
        wlFullScreen=false;
        wlWindow=nullptr;wlList=nullptr;wlPath=nullptr;wlKey=nullptr;
        wlBpm=nullptr;wlEnergy=nullptr;wlInfo=nullptr;
        wlTracks.clear();
        wlCatalogReady=false;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void ShowWaveLibrary() {
    if(wlWindow && IsWindow(wlWindow)) {
        ShowWindow(wlWindow,IsIconic(wlWindow)?SW_RESTORE:SW_SHOW);
        SetForegroundWindow(wlWindow);return;
    }
    WlLoadRoot();
    WNDCLASSEXW cls{};cls.cbSize=sizeof(cls);
    cls.lpfnWndProc=WlWndProc;
    cls.hInstance=g_plugin.hDllInstance;
    cls.lpszClassName=L"WaveCueLibrary1";
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    if(!RegisterClassExW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
    const DWORD style=wlWindowStyle;
    RECT frame{0,0,wlMinWidth,wlInitialHeight};
    AdjustWindowRectEx(&frame,style,FALSE,WS_EX_APPWINDOW);
    wlWindow=CreateWindowExW(WS_EX_APPWINDOW,cls.lpszClassName,L"WaveCue - Wave Catalogue",
       style,
       CW_USEDEFAULT,CW_USEDEFAULT,frame.right-frame.left,frame.bottom-frame.top,g_hwnd,nullptr,
       g_plugin.hDllInstance,nullptr);
    if(wlWindow) {
        ShowWindow(wlWindow,SW_SHOW);
        UpdateWindow(wlWindow);
        // Deliberately wait for a search term and explicit Search.
        // Browsing alone must never fill the ListView with every cached track.
    }
}
