// Wave Catalogue: manual browser for files already analyzed by WaveCue.
// Reads unified .meta caches; never analyzes audio.
constexpr int WL_LIST=3400, WL_PATH=3401, WL_BROWSE=3402, WL_REFRESH=3403,
              WL_KEY=3404, WL_BPM=3405, WL_OPEN=3406, WL_ADD=3407,
              WL_INFO=3408, WL_FOLDERS=3409, WL_CLEAR=3410, WL_ENERGY=3411;
constexpr UINT WM_WL_READY=WM_APP+84;
struct LibraryTrack {
    std::wstring path, name, folder, key;
    int bpm=-1;
    std::optional<double> rawEnergy;
    int energy=0;
};
HWND wlWindow=nullptr, wlList=nullptr, wlPath=nullptr, wlKey=nullptr, wlBpm=nullptr,
     wlEnergy=nullptr,wlInfo=nullptr;
HFONT wlBoldFont=nullptr;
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
bool wlPopulating=false;
// Last submitted filters; typing in either edit field never changes results.
std::wstring wlAppliedKey;
int wlAppliedBpm=0,wlAppliedEnergy=0;
uint64_t wlEnergyRevision=0;
constexpr const wchar_t* wlLevels[]={L"Any",L"Low",L"Medium",L"High"};
bool wlSearchSubmitted=false;
int wlSortColumn=0; // 0=folder/path, 1=Camelot, 2=BPM
bool wlSortAscending=true;
int wlWheelRemainder=0;

// Keep scrolling the results even when an edit field or button has focus.
// Windows 7 often routes mouse-wheel messages to the focused child.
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
                                  UINT_PTR,DWORD_PTR) {
    if(msg==WM_MOUSEWHEEL) {WlScrollResults(wp);return 0;}
    return DefSubclassProc(hwnd,msg,wp,lp);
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
    ReadEnergy(task,out.rawEnergy);
    out.energy=wavecue::lamps::level(out.rawEnergy);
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
void WlScanFolder(const std::wstring& folder,int depth) {
    if(depth>35 || wlTracks.size()>=30000) return;
    WIN32_FIND_DATAW data{};
    const std::wstring pattern=folder+L"\\*";
    HANDLE found=FindFirstFileW(pattern.c_str(),&data);
    if(found==INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name=data.cFileName;
        if(name==L"." || name==L"..") continue;
        const bool directory=(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
        const bool reparse=(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0;
        if(reparse) continue; // avoid loops via junctions/symlinks
        const std::wstring full=folder+L"\\"+name;
        if(directory) WlScanFolder(full,depth+1);
        else if(WlAudioFile(name)) {
            LibraryTrack track;
            if(WlCachedTrack(full,track)) wlTracks.push_back(std::move(track));
        }
    } while(wlTracks.size()<30000 && FindNextFileW(found,&data));
    FindClose(found);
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
    WlSaveRoot();
    WlUpdateFolderField();
    wlTracks.clear();
    wlCatalogReady=false;
    wlCatalogFolderSignature.clear();
    wlAppliedKey.clear();
    wlAppliedBpm=0;
    wlSearchSubmitted=false;
    WlRebuild();
    if(wlInfo) SetWindowTextW(wlInfo,
        L"Folders changed. Choose Camelot, BPM or Energy, then Search");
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
bool WlTrackLess(size_t a,size_t b) {
    const auto& x=wlTracks[a];
    const auto& y=wlTracks[b];
    if(wlSortColumn==1) {
        const int kx=WlCamelotOrder(x.key),ky=WlCamelotOrder(y.key);
        if(kx!=ky) {
            if(kx==1000) return false;
            if(ky==1000) return true;
            return wlSortAscending?kx<ky:kx>ky;
        }
    } else if(wlSortColumn==2) {
        const bool mx=x.bpm<=0,my=y.bpm<=0;
        if(mx!=my) return !mx;
        if(!mx && x.bpm!=y.bpm)
            return wlSortAscending?x.bpm<y.bpm:x.bpm>y.bpm;
    } else if(wlSortColumn==3 && x.energy!=y.energy) {
        if(!x.energy || !y.energy)return x.energy!=0;
        return wlSortAscending?x.energy<y.energy:x.energy>y.energy;
    }
    // Stable, deterministic folder-path order followed by filename.
    return _wcsicmp(x.path.c_str(),y.path.c_str())<0;
}
void WlRebuild() {
    if(!wlList || !IsWindow(wlList) || wlPopulating) return;
    wlPopulating=true;
    const int oldTop=ListView_GetTopIndex(wlList);
    // Preserve the selected file when the order or a folder header changes.
    const int oldSelection=ListView_GetNextItem(wlList,-1,LVNI_SELECTED);
    const int selectedTrack=oldSelection>=0 && oldSelection<(int)wlVisible.size()
        ? wlVisible[oldSelection] : -1;
    const std::wstring& key=wlAppliedKey;
    const int target=wlAppliedBpm;
    const bool searching=wlSearchSubmitted;
    SendMessageW(wlList,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(wlList);
    wlVisible.clear();
    wlHeaders.clear();
    std::vector<size_t> matches;
    if(searching) {
        matches.reserve(wlTracks.size());
        for(size_t t=0;t<wlTracks.size();++t) {
            const auto& track=wlTracks[t];
            if(!key.empty() && track.key!=key) continue;
            if(!WlTempoMatch(track.bpm,target)) continue;
            if(wlAppliedEnergy && track.energy!=wlAppliedEnergy) continue;
            matches.push_back(t);
        }
        if(wlSortColumn!=0)
            std::sort(matches.begin(),matches.end(),WlTrackLess);
    }
    std::wstring lastFolder;
    int selectedRow=-1;
    for(size_t t:matches) {
        const auto& track=wlTracks[t];
        if(track.folder!=lastFolder) {
            lastFolder=track.folder;
            wlHeaders.push_back(lastFolder);
            const std::wstring header=(WlCollapsed(lastFolder)?L"[+] ":L"[-] ")+lastFolder;
            LVITEMW item{};item.mask=LVIF_TEXT;
            item.iItem=ListView_GetItemCount(wlList);
            item.pszText=const_cast<wchar_t*>(header.c_str());
            ListView_InsertItem(wlList,&item);
            wlVisible.push_back(-static_cast<int>(wlHeaders.size()));
        }
        if(WlCollapsed(lastFolder)) continue;
        LVITEMW item{};item.mask=LVIF_TEXT;
        item.iItem=ListView_GetItemCount(wlList);
        std::wstring name=L"   "+track.name;
        item.pszText=const_cast<wchar_t*>(name.c_str());
        const int pos=ListView_InsertItem(wlList,&item);
        std::wstring bpm=track.bpm>0?std::to_wstring(track.bpm):L"--";
        ListView_SetItemText(wlList,pos,1,const_cast<wchar_t*>(track.key.c_str()));
        ListView_SetItemText(wlList,pos,2,const_cast<wchar_t*>(bpm.c_str()));
        std::wstring energy=track.energy?wlLevels[track.energy]:L"--";
        ListView_SetItemText(wlList,pos,3,energy.data());
        wlVisible.push_back(static_cast<int>(t));
        if(static_cast<int>(t)==selectedTrack) selectedRow=pos;
    }
    if(selectedRow>=0)
        ListView_SetItemState(wlList,selectedRow,LVIS_SELECTED,LVIS_SELECTED);
    // Rebuilding a ListView resets its scroll to zero; restore the previous
    // viewport rather than jumping back to the start of an 8,000-track catalog.
    const int count=ListView_GetItemCount(wlList);
    if(count>0) {
        const int top=std::max(0,std::min(oldTop,count-1));
        RECT first{};
        const int rowHeight=ListView_GetItemRect(wlList,0,&first,LVIR_BOUNDS)
            ? std::max(12,(int)(first.bottom-first.top)) : 18;
        if(top>0) ListView_Scroll(wlList,0,top*rowHeight);
    }
    SendMessageW(wlList,WM_SETREDRAW,TRUE,0);
    InvalidateRect(wlList,nullptr,FALSE);
    if(wlInfo) {
        std::wstring info=searching ?
            (std::to_wstring(matches.size())+L" cached tracks matching filters") :
            L"Choose Camelot, BPM or Energy to display results";
        SetWindowTextW(wlInfo,info.c_str());
    }
    wlPopulating=false;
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
    wlAppliedEnergy=(chosen>=1 && chosen<=3)?chosen:0;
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
    const uint64_t currentIndex=g_indexGeneration.load();
    const bool indexFinished=!g_indexRunning.load();
    const std::wstring signature=WlFolderSignature(wlFolders);
    const uint64_t revision=g_energyRevision.load();
    const bool needsScan=!wlCatalogReady ||
        (indexFinished && revision!=wlEnergyRevision) ||
        wlCatalogFolderSignature!=signature ||
        (indexFinished && wlCatalogIndexGeneration!=currentIndex);
    if(needsScan) {
        if(wlInfo) SetWindowTextW(wlInfo,L"Reading cached tracks...");
        SetCursor(LoadCursorW(nullptr,IDC_WAIT));
        wlTracks.clear();
        for(const auto& folder:wlFolders) {
            if(wlTracks.size()>=30000) break;
            WlScanFolder(folder,0);
        }
        // Overlapping roots may find the same track twice.
        std::stable_sort(wlTracks.begin(),wlTracks.end(),[](const LibraryTrack& a,const LibraryTrack& b){
            const auto aSlash=a.path.find_last_of(L"\\/");
            const auto bSlash=b.path.find_last_of(L"\\/");
            const std::wstring aDir=aSlash==std::wstring::npos?L"":a.path.substr(0,aSlash);
            const std::wstring bDir=bSlash==std::wstring::npos?L"":b.path.substr(0,bSlash);
            const int group=_wcsicmp(aDir.c_str(),bDir.c_str());
            if(group!=0) return group<0;
            return _wcsicmp(a.name.c_str(),b.name.c_str())<0;
        });
        wlTracks.erase(std::unique(wlTracks.begin(),wlTracks.end(),
            [](const LibraryTrack& a,const LibraryTrack& b) {
                return _wcsicmp(a.path.c_str(),b.path.c_str())==0;
            }),wlTracks.end());
        wlCatalogFolderSignature=signature;
        wlCatalogIndexGeneration=indexFinished?currentIndex:0;
        wlEnergyRevision=revision;
        wlCatalogReady=true;
        SetCursor(LoadCursorW(nullptr,IDC_ARROW));
    }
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
    if(!wlList) return;
    // Ctrl/Shift selection is native. Walk it in display order, skipping folder headers.
    std::vector<int> selected;
    for(int row=ListView_GetNextItem(wlList,-1,LVNI_SELECTED);
        row>=0 && row<(int)wlVisible.size();
        row=ListView_GetNextItem(wlList,row,LVNI_SELECTED)) {
        const int index=wlVisible[row];
        if(index>=0 && index<(int)wlTracks.size()) selected.push_back(index);
    }
    if(selected.empty()) return;
    ShowSetPlanner();
    if(!spWindow || !IsWindow(spWindow)) return;
    SpSnapshot();
    int insert=(int)spRows.size();
    for(int i=0;i<(int)spRows.size();++i)
        if(spRows[i].type==2) {insert=i;break;}
    // Make room once, before the reserve, and undo the whole batch together.
    auto dest=spRows.insert(spRows.begin()+insert,selected.size(),PlannerRow{});
    for(int index:selected) {
        const auto& found=wlTracks[index];
        dest->path=found.path;
        dest->title=found.name;
        dest->key=found.key;
        dest->bpm=found.bpm;
        dest->rawEnergy=found.rawEnergy;
        ++dest;
    }
    SpRender(insert,true);
}
LRESULT CALLBACK WlWndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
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
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|ES_READONLY,12,13,333,26,hwnd,
            (HMENU)(INT_PTR)WL_PATH,g_plugin.hDllInstance,nullptr);
        auto makeButton=[&](int id,const wchar_t* label,int x,int y,int w){
            HWND h=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                x,y,w,27,hwnd,(HMENU)(INT_PTR)id,g_plugin.hDllInstance,nullptr);
            if(g_font) SendMessageW(h,WM_SETFONT,(WPARAM)g_font,TRUE);
        };
        makeButton(WL_BROWSE,L"+",350,12,31);
        makeButton(WL_FOLDERS,L"▼",386,12,31);
        makeButton(WL_CLEAR,L"Clear",422,12,44);
        makeButton(WL_REFRESH,L"Search",472,12,78);
        CreateWindowExW(0,L"STATIC",L"Camelot",WS_CHILD|WS_VISIBLE,
            12,52,73,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlKey=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,87,48,64,25,hwnd,
            (HMENU)(INT_PTR)WL_KEY,g_plugin.hDllInstance,nullptr);
        CreateWindowExW(0,L"STATIC",L"BPM (+/-10)",WS_CHILD|WS_VISIBLE,
            166,52,109,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlBpm=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
            WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|ES_NUMBER,280,48,70,25,hwnd,
            (HMENU)(INT_PTR)WL_BPM,g_plugin.hDllInstance,nullptr);
        CreateWindowExW(0,L"STATIC",L"Energy",WS_CHILD|WS_VISIBLE,
            365,52,68,21,hwnd,nullptr,g_plugin.hDllInstance,nullptr);
        wlEnergy=CreateWindowExW(0,L"COMBOBOX",L"",
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,
            436,48,114,150,hwnd,(HMENU)(INT_PTR)WL_ENERGY,g_plugin.hDllInstance,nullptr);
        if(wlEnergy){
            if(g_font)SendMessageW(wlEnergy,WM_SETFONT,(WPARAM)g_font,TRUE);
            for(auto label:wlLevels)SendMessageW(wlEnergy,CB_ADDSTRING,0,(LPARAM)label);
            SendMessageW(wlEnergy,CB_SETCURSEL,0,0);
        }
        wlList=CreateWindowExW(WS_EX_CLIENTEDGE,L"SysListView32",L"",
            WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_SHOWSELALWAYS|WS_TABSTOP,
            12,88,538,530,hwnd,(HMENU)(INT_PTR)WL_LIST,g_plugin.hDllInstance,nullptr);
        ListView_SetExtendedListViewStyle(wlList,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(wlList,RGB(0,0,0));
        ListView_SetTextBkColor(wlList,RGB(0,0,0));
        const wchar_t* columns[]={L"Track / Folder",L"Key",L"BPM",L"Energy"};
        const int sizes[]={304,60,65,84};
        for(int i=0;i<4;++i){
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
        makeButton(WL_OPEN,L"Open Folder",12,633,126);
        makeButton(WL_ADD,L"Add to Planner",146,633,143);
        wlInfo=CreateWindowExW(0,L"STATIC",L"Choose a folder and Search",
            WS_CHILD|WS_VISIBLE,12,675,532,24,hwnd,(HMENU)(INT_PTR)WL_INFO,
            g_plugin.hDllInstance,nullptr);
        if(g_font) SendMessageW(wlInfo,WM_SETFONT,(WPARAM)g_font,TRUE);
        // Route wheel events from focused controls to the result list.
        for(HWND child=GetWindow(hwnd,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            if(child!=wlList && child!=wlEnergy) WlAttachWheel(child);
        return 0;
    }
    case WM_COMMAND: {
        const int id=LOWORD(wp);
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
            if(hdr->code==LVN_COLUMNCLICK) {
                const auto* click=reinterpret_cast<const NMLISTVIEW*>(lp);
                const int column=click->iSubItem;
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
                    } else if(val>=0) WlOpenFolder();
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
                        draw->iSubItem==2 && wlAppliedBpm>0 &&
                        WlTempoMatch(wlTracks[trackIndex].bpm,wlAppliedBpm)==2;
                    draw->clrTextBk=RGB(0,0,0);
                    draw->clrText=header?RGB(165,210,151):
                        (alternate?RGB(255,230,85):RGB(0,219,0));
                    return CDRF_NEWFONT;
                }
            }
        }
        break;
    }
    case WM_CLOSE:ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:
        if(wlBoldFont) {DeleteObject(wlBoldFont);wlBoldFont=nullptr;}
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
        ShowWindow(wlWindow,SW_RESTORE);SetForegroundWindow(wlWindow);return;
    }
    WlLoadRoot();
    WNDCLASSEXW cls{};cls.cbSize=sizeof(cls);
    cls.lpfnWndProc=WlWndProc;
    cls.hInstance=g_plugin.hDllInstance;
    cls.lpszClassName=L"WaveCueLibrary1";
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    if(!RegisterClassExW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
    wlWindow=CreateWindowExW(WS_EX_APPWINDOW,cls.lpszClassName,L"WaveCue - Wave Catalogue",
       WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
       CW_USEDEFAULT,CW_USEDEFAULT,572,740,g_hwnd,nullptr,
       g_plugin.hDllInstance,nullptr);
    if(wlWindow) {
        ShowWindow(wlWindow,SW_SHOW);
        UpdateWindow(wlWindow);
        // Deliberately wait for a search term and explicit Search.
        // Browsing alone must never fill the ListView with every cached track.
    }
}
