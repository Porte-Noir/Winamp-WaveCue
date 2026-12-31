// Dedicated metadata-only indexer. The regular waveform worker stays separate.
// All audio math goes through ProcessAnalysisTask, exactly as Index Folder does.
constexpr int TU_X2=6201,TU_X4=6202,TU_X8=6203,TU_START=6204,TU_LOG=6205;
enum TurboPhase {TU_READY,TU_DISCOVER,TU_SCAN,TU_DONE,TU_CANCELLED,TU_FAILED};
std::atomic<int> tuPhase{TU_READY},tuFailures{0};
std::atomic<int> tuWorkers{2};
std::atomic<uint64_t> tuStarted{0};
std::mutex tuSlotsMutex;
std::atomic<unsigned> tuSlotRevision{0};
struct TurboSlot {std::wstring name,operation;};
TurboSlot tuSlots[8];
std::thread tuCoordinator;
int tuSpeed=2,tuCpu=-1;
uint64_t tuLastIdle=0,tuLastTotal=0;
constexpr UINT_PTR TU_TIMER=1;
// One reusable back buffer for the small status window. Never erase the
// visible surface before drawing a new frame.
HDC tuBackDc=nullptr;
HBITMAP tuBackBitmap=nullptr;
HGDIOBJ tuBackOriginal=nullptr;
int tuBackWidth=0,tuBackHeight=0;
int tuLastPhase=-1,tuLastDone=-1,tuLastPaintTotal=-1,tuLastFailures=-1;
int tuLastIndexDone=-1,tuLastIndexTotal=-1;
bool tuLastBusy=false,tuLastStopping=false,tuLastIndexRunning=false;
unsigned tuLastSlotRevision=~0u;
uint64_t tuLastSecond=0;

void TurboReleaseBuffer(){
    if(tuBackDc && tuBackOriginal)SelectObject(tuBackDc,tuBackOriginal);
    if(tuBackBitmap)DeleteObject(tuBackBitmap);
    if(tuBackDc)DeleteDC(tuBackDc);
    tuBackDc=nullptr;tuBackBitmap=nullptr;tuBackOriginal=nullptr;
    tuBackWidth=tuBackHeight=0;
}
bool TurboEnsureBuffer(HDC screen,int width,int height){
    if(tuBackDc && width==tuBackWidth && height==tuBackHeight)return true;
    TurboReleaseBuffer();
    if(width<=0 || height<=0)return false;
    tuBackDc=CreateCompatibleDC(screen);
    if(!tuBackDc)return false;
    tuBackBitmap=CreateCompatibleBitmap(screen,width,height);
    if(!tuBackBitmap){TurboReleaseBuffer();return false;}
    HGDIOBJ previous=SelectObject(tuBackDc,tuBackBitmap);
    if(!previous || previous==HGDI_ERROR){TurboReleaseBuffer();return false;}
    tuBackOriginal=previous;
    tuBackWidth=width;tuBackHeight=height;
    return true;
}
void TurboInvalidate(HWND hwnd,int top,int bottom){
    RECT r{};GetClientRect(hwnd,&r);r.top=top;r.bottom=std::min<LONG>(r.bottom,bottom);
    if(r.bottom>r.top)InvalidateRect(hwnd,&r,FALSE);
}
void TurboEnable(HWND child,bool enable){
    if(child && (IsWindowEnabled(child)!=FALSE)!=enable)EnableWindow(child,enable);
}

void TurboDescribe(int slot,const std::wstring& path,const wchar_t* operation){
    if(slot<0 || slot>=8)return;
    std::lock_guard<std::mutex> lock(tuSlotsMutex);
    const auto slash=path.find_last_of(L"\\/");
    TurboSlot next{slash==std::wstring::npos?path:path.substr(slash+1),operation};
    if(tuSlots[slot].name!=next.name || tuSlots[slot].operation!=next.operation){
        tuSlots[slot]=std::move(next);++tuSlotRevision;
    }
}

// Local, timestamped diagnostics outside the shareable analysis cache.
std::mutex tuLogMutex;
std::atomic<bool> tuLogError{false};
std::wstring TurboLogPath(){return g_dataDir+L"\\Turbo-errors.txt";}
bool TurboLogFailure(const Task& task,const std::wstring& reason) noexcept {
    try {
        std::lock_guard<std::mutex> guard(tuLogMutex);
        SYSTEMTIME now{};GetLocalTime(&now);
        wchar_t stamp[80]{};
        swprintf_s(stamp,80,L"%04u-%02u-%02u %02u:%02u:%02u  x%d  ",
            unsigned(now.wYear),unsigned(now.wMonth),unsigned(now.wDay),
            unsigned(now.wHour),unsigned(now.wMinute),unsigned(now.wSecond),tuWorkers.load());
        const auto line=std::wstring(stamp)+task.path+L"  |  "+reason+L"\n";
        // CRT writes the Unicode BOM on first creation for Windows 7 Notepad.
        FILE* file=nullptr;
        if(_wfopen_s(&file,TurboLogPath().c_str(),L"a, ccs=UTF-8") || !file)return false;
        const bool written=fputws(line.c_str(),file)>=0;
        return fclose(file)==0 && written;
    } catch(...) {return false;}
}
void TurboRun(std::vector<std::wstring> roots,int workers,uint64_t generation){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    bool failed=false;
    const unsigned initialDbErrors=g_metadataDb.errors();
    try{
        std::vector<Task> pending;
        for(const auto& root:roots){
            if(g_turboStop.load() || generation!=g_indexGeneration.load())break;
            WlIndexCollect(root,0,pending,generation,std::numeric_limits<size_t>::max(),true);
        }
        if(!g_turboStop.load() && generation==g_indexGeneration.load()){
            std::sort(pending.begin(),pending.end(),[](const Task& a,const Task& b){
                return _wcsicmp(a.path.c_str(),b.path.c_str())<0;
            });
            pending.erase(std::unique(pending.begin(),pending.end(),[](const Task& a,const Task& b){
                return _wcsicmp(a.path.c_str(),b.path.c_str())==0;
            }),pending.end());
            g_indexTotal=static_cast<int>(pending.size());g_turboTotal=g_indexTotal.load();
            tuStarted=GetTickCount64();
            tuPhase=TU_SCAN;
            std::atomic<size_t> next{0};
            std::vector<std::thread> threads;
            auto run=[&](int slot){
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
                const bool mf=SUCCEEDED(com) && SUCCEEDED(MFStartup(MF_VERSION,MFSTARTUP_LITE));
                while(!g_turboStop.load() && generation==g_indexGeneration.load()){
                    const size_t i=next.fetch_add(1);
                    if(i>=pending.size())break;
                    const Task& task=pending[i];
                    if(!TaskCurrent(task))break;
                    bool success=false;
                    std::wstring reason;
                    try {
                        TurboDescribe(slot,task.path,L"Checking cache");
                        int key=-2,bpm=-2;
                        std::optional<double> energy;
                        ReadTrackMetadata(task,key,bpm);
                        // Another foreground analysis may have finished this title.
                        if(key==-2 || bpm==-2 ||
                            (task.doEnergy && g_energyEnabled.load() && !ReadEnergy(task,energy,nullptr,true)))
                        {
                            auto result=ProcessAnalysisTask(task,mf,slot);
                            reason=std::move(result->error);
                            if(reason.empty() && !result->wave)reason=L"No decoded audio";
                        }
                        if(TaskCurrent(task)){
                            ReadTrackMetadata(task,key,bpm);
                            const bool energyOK=!task.doEnergy || !g_energyEnabled.load() ||
                                ReadEnergy(task,energy,nullptr,true);
                            success=key!=-2 && bpm!=-2 && energyOK;
                            if(!success && reason.empty()){
                                FileStamp current{};
                                if(!ReadFileStamp(task.path,current))reason=L"File inaccessible after analysis";
                                else if(current.size!=task.stamp.size || current.modified!=task.stamp.modified)
                                    reason=L"File changed during analysis";
                                else {
                                    reason=L"Cache verification failed. Missing or invalid:";
                                    if(key==-2)reason+=L" Key";
                                    if(bpm==-2)reason+=L" BPM";
                                    if(!energyOK)reason+=L" Energy (V3/K1/V4)";
                                }
                            }
                        }
                    } catch(...) {success=false;}
                    if(!TaskCurrent(task))break;
                    if(!success){
                        try{
                            if(reason.empty()){
                                std::lock_guard<std::mutex> guard(tuSlotsMutex);
                                reason=L"Exception during "+tuSlots[slot].operation;
                            }
                            if(!TurboLogFailure(task,reason))tuLogError=true;
                        }catch(...){tuLogError=true;}
                        ++tuFailures;
                    }
                    ++g_indexCompleted;++g_turboCompleted;
                }
                TurboDescribe(slot,L"",L"Idle");
                if(mf)MFShutdown();
                if(SUCCEEDED(com))CoUninitialize();
            };
            try{
                for(int i=0;i<workers && !pending.empty();++i)
                    threads.emplace_back(run,i);
            } catch(...) {
                failed=true;g_turboStop=true;
            }
            for(auto& thread:threads)if(thread.joinable())thread.join();
        }
    } catch(...) {failed=true;}
    if(g_metadataDb.errors()!=initialDbErrors)failed=true;
    tuPhase=failed?TU_FAILED:(g_turboStop.load() || generation!=g_indexGeneration.load()?TU_CANCELLED:TU_DONE);
    g_indexRunning=false;
    g_turboActive=false;
    if(HWND target=g_noticeHwnd.load())PostMessageW(target,WM_WAVE_RESULT,0,0);
}

void TurboCancel(){
    if(g_turboActive.load())WlIndexCancel();
}
void TurboStart(HWND hwnd){
    if(g_turboActive.load()){TurboCancel();return;}
    if(SendMessageW(g_winamp,WM_WA_IPC,0,IPC_ISPLAYING)==1){
        MessageBoxW(hwnd,
            L"Turbo is unavailable while Winamp is playing. Running several scans at once can cause audio dropouts.\n\n"
            L"Pause or stop playback to start Turbo, or use Index Folder while listening.",
            L"WaveCue - Turbo Index",MB_OK|MB_ICONINFORMATION);
        return;
    }
    if(g_indexRunning.load()){
        MessageBoxW(hwnd,L"Cancel or finish the current folder index first.",L"WaveCue - Turbo",MB_OK|MB_ICONINFORMATION);
        return;
    }
    if(!g_metadataDb.ready()){
        MessageBoxW(hwnd,L"SQLite cache unavailable. Check the cache folder and restart Winamp.",L"WaveCue - Turbo",MB_OK|MB_ICONWARNING);
        return;
    }
    WlLoadIndexFolders();
    if(wlIndexFolders.empty()){
        MessageBoxW(hwnd,L"Select folders to index in Wave Catalogue preferences.",L"WaveCue - Turbo",MB_OK|MB_ICONINFORMATION);
        return;
    }
    if(tuCoordinator.joinable())tuCoordinator.join();
    const auto roots=wlIndexFolders;
    const uint64_t generation=++g_indexGeneration;
    g_indexCompleted=0;g_indexTotal=0;g_turboCompleted=0;g_turboTotal=0;
    tuLogError=false;tuFailures=0;tuWorkers=tuSpeed;tuStarted=0;
    {std::lock_guard<std::mutex> lock(tuSlotsMutex);for(auto& slot:tuSlots)slot={};++tuSlotRevision;}
    g_turboStoppedForPlayback=false;
    g_turboStop=false;g_indexRunning=true;g_turboActive=true;tuPhase=TU_DISCOVER;
    try{tuCoordinator=std::thread(TurboRun,roots,tuSpeed,generation);}
    catch(...){tuPhase=TU_FAILED;g_turboActive=false;g_indexRunning=false;}
    WlIndexStatus();
}

uint64_t TurboTime(const FILETIME& t){
    return (static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;
}
void TurboReadCpu(){
    FILETIME idle{},kernel{},user{};
    if(!GetSystemTimes(&idle,&kernel,&user))return;
    uint64_t i=TurboTime(idle),t=TurboTime(kernel)+TurboTime(user);
    if(tuLastTotal && t>tuLastTotal && i>=tuLastIdle){
        const double fraction=1.0-double(i-tuLastIdle)/double(t-tuLastTotal);
        tuCpu=static_cast<int>(std::clamp(fraction,0.0,1.0)*100+.5);
    }
    tuLastIdle=i;tuLastTotal=t;
}
void TurboText(HDC dc,RECT rect,const std::wstring& text,COLORREF color,UINT flags=DT_LEFT){
    SetTextColor(dc,color);
    DrawTextW(dc,text.c_str(),-1,&rect,flags|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
}
void TurboMeter(HDC dc,RECT r,int percent,bool moving=false){
    RectFill(dc,r,RGB(16,20,20));
    DrawEdge(dc,&r,EDGE_SUNKEN,BF_RECT);
    constexpr int segments=50;
    const int lit=std::clamp(percent,0,100)*segments/100;
    const int pos=int((GetTickCount64()/120)%segments);
    for(int i=0;i<segments;++i){
        const LONG left=r.left+3+(r.right-r.left-6)*i/segments;
        const LONG right=r.left+3+(r.right-r.left-6)*(i+1)/segments-1;
        RectFill(dc,{left,r.top+3,right,r.bottom-3},(moving?(i>=pos && i<pos+5):i<lit)?RGB(0,235,0):RGB(0,50,0));
    }
}
void TurboPaint(HWND hwnd){
    PAINTSTRUCT ps{};HDC screen=BeginPaint(hwnd,&ps);RECT client{};GetClientRect(hwnd,&client);
    const bool buffered=TurboEnsureBuffer(screen,client.right,client.bottom);
    HDC dc=buffered?tuBackDc:screen;
    const int saved=SaveDC(dc);
    if(buffered && saved)IntersectClipRect(dc,ps.rcPaint.left,ps.rcPaint.top,ps.rcPaint.right,ps.rcPaint.bottom);
    RectFill(dc,client,PANEL);
    SetBkMode(dc,TRANSPARENT);
    if(g_font)SelectObject(dc,g_font);
    const int phase=tuPhase.load(),done=g_turboCompleted.load(),total=g_turboTotal.load();
    const bool busy=g_turboActive.load();
    TurboText(dc,{14,12,506,32},L"CPU load (system)  "+(tuCpu>=0?std::to_wstring(tuCpu)+L"%":L"--"),LCD);
    TurboMeter(dc,{14,34,506,48},tuCpu);
    std::wstring title;
    if(busy && g_turboStop.load())title=L"Stopping after the current operations...";
    else if(phase==TU_DISCOVER)title=L"Finding files that need indexing  -  "+std::to_wstring(total)+L" found";
    else if(phase==TU_SCAN || phase==TU_DONE || phase==TU_CANCELLED || phase==TU_FAILED){
        title=phase==TU_DONE?L"Complete  ":phase==TU_CANCELLED?L"Cancelled  ":phase==TU_FAILED?L"Indexing error  ":L"Indexing  ";
        title+=std::to_wstring(done)+L" / "+std::to_wstring(total)+L"   ("+std::to_wstring(tuFailures.load())+L" failed)";
    } else title=L"Select 2, 4 or 8 simultaneous scans";
    if(phase==TU_READY)title=L"Select 2, 4 or 8 simultaneous scans";
    TurboText(dc,{14,59,506,79},title,TEXT);
    TurboMeter(dc,{14,80,506,96},phase==TU_READY?0:total?int(100LL*done/total):phase==TU_DONE?100:0,phase==TU_DISCOVER&&busy);
    std::wstring rate=L"Completed titles are saved immediately.";
    const auto since=tuStarted.load();
    if(phase==TU_SCAN && since && done>0){
        const auto elapsed=GetTickCount64()-since;
        const uint64_t eta=elapsed*static_cast<uint64_t>(std::max(0,total-done))/static_cast<uint64_t>(done)/1000;
        rate=L"Estimated remaining: "+std::to_wstring(eta/3600)+L"h "+std::to_wstring(eta%3600/60)+L"m";
    }
    if(g_turboStoppedForPlayback && phase==TU_CANCELLED)
        rate=L"Playback started. Completed scans saved. Restart Turbo when ready.";
    if(tuLogError.load())rate=L"Unable to write Turbo-errors.txt";
    TurboText(dc,{14,99,506,119},rate,tuLogError.load()?RGB(255,222,75):MUTED);
    TurboText(dc,{14,130,70,150},L"Workers",LCD);
    TurboText(dc,{74,130,345,150},L"Track",LCD);
    TurboText(dc,{350,130,506,150},L"Operation",LCD);
    TurboSlot local[8];
    {std::lock_guard<std::mutex> lock(tuSlotsMutex);for(int i=0;i<8;++i)local[i]=tuSlots[i];}
    const int count=busy?tuWorkers.load():tuSpeed;
    for(int i=0;i<8;++i){
        const int y=153+22*i;
        if(i%2==0)RectFill(dc,{14,y,506,y+22},RGB(29,29,41));
        const bool enabled=i<count;
        TurboText(dc,{18,y,65,y+22},std::to_wstring(i+1),enabled?LCD:MUTED);
        TurboText(dc,{74,y,345,y+22},enabled?local[i].name:L"",TEXT);
        TurboText(dc,{350,y,505,y+22},enabled?(local[i].operation.empty()?L"Idle":local[i].operation):L"",local[i].name.empty()?MUTED:LCD);
    }
    TurboText(dc,{14,335,506,355},L"Turbo stops when Winamp plays. It may slow other programs.",RGB(255,222,75));
    TurboText(dc,{14,356,506,376},L"Esc: stop scanning. Speed depends on CPU and disk.",MUTED);
    if(saved)RestoreDC(dc,saved);
    if(buffered){
        const RECT& r=ps.rcPaint;
        BitBlt(screen,r.left,r.top,r.right-r.left,r.bottom-r.top,dc,r.left,r.top,SRCCOPY);
    }
    EndPaint(hwnd,&ps);
}

LRESULT CALLBACK TurboChildProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_KEYDOWN && wp==VK_ESCAPE){
        if(g_turboActive.load())TurboCancel();
        else if(tuWindow)SendMessageW(tuWindow,WM_CLOSE,0,0);
        return 0;
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,TurboChildProc,1);
    return DefSubclassProc(hwnd,msg,wp,lp);
}
LRESULT CALLBACK TurboWndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:{
        const wchar_t* labels[]={L"x2",L"x4",L"x8",L"Start",L"Error log"};
        const int ids[]={TU_X2,TU_X4,TU_X8,TU_START,TU_LOG};
        for(int i=0;i<5;++i){
            HWND child=CreateWindowExW(0,L"BUTTON",labels[i],WS_VISIBLE|WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
                i==3?374:i==4?278:14+i*88,386,i==3?132:i==4?88:80,29,hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ids[i])),
                g_plugin.hDllInstance,nullptr);
            if(child){if(g_font)SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(g_font),TRUE);
                SetWindowSubclass(child,TurboChildProc,1,0);}
        }
        SetTimer(hwnd,TU_TIMER,250,nullptr);return 0;
    }
    case WM_TIMER:{
        if(wp!=TU_TIMER)break;
        const int previousCpu=tuCpu;
        TurboReadCpu();
        if(tuCpu!=previousCpu)TurboInvalidate(hwnd,8,53);
        const int phase=tuPhase.load(),done=g_turboCompleted.load(),total=g_turboTotal.load(),failures=tuFailures.load();
        const bool busy=g_turboActive.load(),stopping=g_turboStop.load();
        const uint64_t second=GetTickCount64()/1000;
        if(phase!=tuLastPhase || done!=tuLastDone || total!=tuLastPaintTotal || failures!=tuLastFailures ||
           busy!=tuLastBusy || stopping!=tuLastStopping || phase==TU_DISCOVER ||
           (phase==TU_SCAN && second!=tuLastSecond))
            TurboInvalidate(hwnd,55,122);
        const unsigned slots=tuSlotRevision.load();
        if(slots!=tuLastSlotRevision || busy!=tuLastBusy)
            TurboInvalidate(hwnd,126,332);
        tuLastPhase=phase;tuLastDone=done;tuLastPaintTotal=total;tuLastFailures=failures;
        tuLastBusy=busy;tuLastStopping=stopping;tuLastSlotRevision=slots;tuLastSecond=second;
        for(int id:{TU_X2,TU_X4,TU_X8})TurboEnable(GetDlgItem(hwnd,id),!busy);
        HWND start=GetDlgItem(hwnd,TU_START);
        const wchar_t* label=busy?L"Stop":L"Start";
        wchar_t old[16]{};GetWindowTextW(start,old,16);
        if(wcscmp(old,label)!=0)SetWindowTextW(start,label);
        TurboEnable(start,!busy || !stopping);
        const int indexDone=g_indexCompleted.load(),indexTotal=g_indexTotal.load();
        const bool indexRunning=g_indexRunning.load();
        if(indexDone!=tuLastIndexDone || indexTotal!=tuLastIndexTotal || indexRunning!=tuLastIndexRunning){
            WlIndexStatus();
            tuLastIndexDone=indexDone;tuLastIndexTotal=indexTotal;tuLastIndexRunning=indexRunning;
        }
        return 0;
    }
    case WM_DRAWITEM:{
        auto* d=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if(!d)return FALSE;
        const bool chosen=(d->CtlID==TU_X2&&tuSpeed==2)||(d->CtlID==TU_X4&&tuSpeed==4)||(d->CtlID==TU_X8&&tuSpeed==8);
        RectFill(d->hDC,d->rcItem,chosen?RGB(53,76,53):RGB(53,51,68));
        RECT r=d->rcItem;DrawEdge(d->hDC,&r,(d->itemState&ODS_SELECTED)?EDGE_SUNKEN:EDGE_RAISED,BF_RECT);
        wchar_t label[32]{};GetWindowTextW(d->hwndItem,label,32);
        SetBkMode(d->hDC,TRANSPARENT);if(g_font)SelectObject(d->hDC,g_font);
        TurboText(d->hDC,r,label,chosen?LCD:(d->itemState&ODS_DISABLED?MUTED:TEXT),DT_CENTER);
        return TRUE;
    }
    case WM_COMMAND:
        if(HIWORD(wp)==BN_CLICKED){
            const int id=LOWORD(wp);
            if(id==TU_START){TurboStart(hwnd);return 0;}
            if(id==TU_LOG){
                const auto path=TurboLogPath();
                if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)
                    MessageBoxW(hwnd,L"No Turbo errors logged yet.",L"WaveCue - Turbo",MB_OK|MB_ICONINFORMATION);
                else if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
                    MessageBoxW(hwnd,path.c_str(),L"Could not open error log",MB_OK|MB_ICONWARNING);
                return 0;
            }
            if(!g_turboActive.load() && id>=TU_X2 && id<=TU_X8){
                tuSpeed=id==TU_X2?2:id==TU_X4?4:8;
                for(int button:{TU_X2,TU_X4,TU_X8})InvalidateRect(GetDlgItem(hwnd,button),nullptr,TRUE);
                TurboInvalidate(hwnd,126,332);return 0;
            }
        }
        break;
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE){if(g_turboActive.load())TurboCancel();else DestroyWindow(hwnd);return 0;}
        break;
    case WM_PAINT:TurboPaint(hwnd);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_CLOSE:
        if(g_turboActive.load()){TurboCancel();return 0;}
        DestroyWindow(hwnd);return 0;
    case WM_DESTROY:KillTimer(hwnd,TU_TIMER);TurboReleaseBuffer();tuWindow=nullptr;return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void TurboOpen(){
    if(tuWindow){ShowWindow(tuWindow,SW_RESTORE);SetForegroundWindow(tuWindow);return;}
    WNDCLASSW cls{};cls.lpfnWndProc=TurboWndProc;cls.hInstance=g_plugin.hDllInstance;
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpszClassName=L"WaveCueTurboIndex";
    if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
    RECT bounds{0,0,520,432};
    const DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    AdjustWindowRect(&bounds,style,FALSE);
    tuCpu=-1;tuLastIdle=tuLastTotal=0;
    tuLastPhase=tuLastDone=tuLastPaintTotal=tuLastFailures=-1;
    tuLastIndexDone=tuLastIndexTotal=-1;tuLastSlotRevision=~0u;
    tuWindow=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"WaveCue - Turbo Index",style,
        CW_USEDEFAULT,CW_USEDEFAULT,bounds.right-bounds.left,bounds.bottom-bounds.top,
        g_hwnd,nullptr,g_plugin.hDllInstance,nullptr);
    if(tuWindow){ShowWindow(tuWindow,SW_SHOW);SetForegroundWindow(tuWindow);SetFocus(tuWindow);}
}
void TurboShutdown(){
    TurboCancel();
    if(tuCoordinator.joinable())tuCoordinator.join();
    if(tuWindow)DestroyWindow(tuWindow);
    UnregisterClassW(L"WaveCueTurboIndex",g_plugin.hDllInstance);
}
