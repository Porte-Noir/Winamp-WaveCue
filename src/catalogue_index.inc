void WlIndexStatus() {
    if(!g_indexProgressLabel || !IsWindow(g_indexProgressLabel)) return;
    const int done=g_indexCompleted.load(),total=g_indexTotal.load();
    std::wstring line;
    if(g_indexRunning.load())
        line=L"Indexing: "+std::to_wstring(done)+L" / "+std::to_wstring(total);
    else if(total>0)
        line=L"Index: "+std::to_wstring(done)+L" / "+std::to_wstring(total)+
            (done<total?L" - cancelled":L" - complete");
    else line=g_energyEnabled.load()?L"Ready. Index missing Key, BPM and Energy.":L"Ready. Index missing Key and BPM.";
    SetWindowTextW(g_indexProgressLabel,line.c_str());
}
void WlIndexCancel() {
    if(g_turboActive.load()){
        RequestTurboStop();
        WlIndexStatus();return;
    }
    {
        std::lock_guard<std::mutex> lock(g_taskMutex);
        ++g_indexGeneration;
        g_indexTasks.clear();
        g_indexRunning=false;
    }
    WlIndexStatus();
}
void WlIndexCollect(const std::wstring& folder,int depth,std::vector<Task>& pending,
                    uint64_t generation,size_t limit=10000,bool turbo=false) {
    if(depth>35 || pending.size()>=limit ||
       generation!=g_indexGeneration.load()) return;
    WIN32_FIND_DATAW data{};
    HANDLE h=FindFirstFileW((folder+L"\\*").c_str(),&data);
    if(h==INVALID_HANDLE_VALUE) return;
    do {
        if(generation!=g_indexGeneration.load()) break;
        const std::wstring name=data.cFileName;
        if(name==L"." || name==L"..") continue;
        if(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        const std::wstring path=folder+L"\\"+name;
        if(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WlIndexCollect(path,depth+1,pending,generation,limit,turbo);
        } else if(WlAudioFile(name)) {
            FileStamp stamp{};
            if(!ReadFileStamp(path,stamp)) continue;
            Task task{path,stamp};
            task.generation=generation;
            task.index=true;
            task.turbo=turbo;
            task.doKey=true;
            task.doBpm=true;
            // Read only the small metadata sidecar:
            // no peaks, RMS or audio data are loaded for completed titles.
            int key=-2,bpm=-2;
            ReadTrackMetadata(task,key,bpm);
            task.doEnergy=g_energyEnabled.load();
            std::optional<double> prior;
            if(key!=-2 && bpm!=-2 && (!task.doEnergy || ReadEnergy(task,prior,nullptr,true))) continue;
            pending.push_back(std::move(task));
            if(turbo){g_turboTotal=static_cast<int>(pending.size());g_indexTotal=g_turboTotal.load();}
        }
    } while(pending.size()<limit && FindNextFileW(h,&data));
    FindClose(h);
}
void WlIndexUpdateField() {
    HWND edit=GetDlgItem(g_propertiesHwnd,ID_PREF_INDEX_PATH);
    if(edit) SetWindowTextW(edit,WlFolderSummary(wlIndexFolders).c_str());
}
void WlIndexSaveFolders() {
    WlSaveFoldersTo(L"wave_catalogue_index_folders.txt",wlIndexFolders);
    WlIndexUpdateField();
}
void WlIndexBrowsePref() {
    if(WlChooseFolder(g_propertiesHwnd,wlIndexFolders))
        WlIndexSaveFolders();
}
void WlIndexMenuPref() {
    if(WlFolderMenu(g_propertiesHwnd,
        GetDlgItem(g_propertiesHwnd,ID_PREF_INDEX_MENU),wlIndexFolders))
        WlIndexSaveFolders();
}
void WlIndexClearPref() {
    if(wlIndexFolders.empty()) return;
    wlIndexFolders.clear();
    WlIndexSaveFolders();
}
#include "turbo_index.inc"

void WlIndexStart() {
    if(g_indexRunning.load() || g_turboActive.load()) {
        MessageBoxW(g_propertiesHwnd,L"An indexing job is already running.",
                    L"Wave Catalogue",MB_OK|MB_ICONINFORMATION);
        return;
    }
    WlLoadIndexFolders();
    if(wlIndexFolders.empty()) {
        MessageBoxW(g_propertiesHwnd,L"Add one or more folders before indexing.",
                    L"Wave Catalogue",MB_OK|MB_ICONWARNING);
        return;
    }
    const std::wstring message=std::wstring(g_energyEnabled.load()?
        L"Index missing Key, BPM and Energy (all profiles) in ":L"Index missing Key and BPM in ")+
        std::to_wstring(wlIndexFolders.size())+
        L" selected folder(s), including subfolders?\r\n\r\n"
        L"Existing caches are reused; decoding may take time.";
    if(MessageBoxW(g_propertiesHwnd,message.c_str(),L"Index Folder",
                   MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
    const uint64_t generation=++g_indexGeneration;
    std::vector<Task> pending;
    for(const auto& root:wlIndexFolders) {
        if(pending.size()>=10000 || generation!=g_indexGeneration.load()) break;
        WlIndexCollect(root,0,pending,generation);
    }
    // Overlapping search roots should never schedule duplicate analyses.
    std::sort(pending.begin(),pending.end(),[](const Task& a,const Task& b){
        return _wcsicmp(a.path.c_str(),b.path.c_str())<0;
    });
    pending.erase(std::unique(pending.begin(),pending.end(),
        [](const Task& a,const Task& b){
            return _wcsicmp(a.path.c_str(),b.path.c_str())==0;
        }),pending.end());
    {
        std::lock_guard<std::mutex> lock(g_taskMutex);
        g_indexTasks.clear();
        for(auto& task:pending) g_indexTasks.push_back(std::move(task));
        g_indexCompleted=0;
        g_indexTotal=static_cast<int>(pending.size());
        g_indexRunning=!pending.empty();
    }
    WlIndexStatus();
    if(!pending.empty()) g_taskWake.notify_one();
}
