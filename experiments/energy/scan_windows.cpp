// Windows-only local-file scanner. No network, no shell, no playback.
// FFmpeg must be an existing local executable. Only numeric descriptors are
// exported; paths are relative to the directory explicitly chosen by user.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "energy_probe.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <cwchar>
#include <locale>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
    Handle()=default;
    explicit Handle(HANDLE h):value(h){}
    ~Handle(){ close(); }
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    bool valid() const {return value && value!=INVALID_HANDLE_VALUE;}
    void close(){if(valid()) CloseHandle(value); value=INVALID_HANDLE_VALUE;}
};
std::wstring quote(const std::wstring& arg) {
    // Windows CRT command-line quoting. No cmd.exe or shell interpretation.
    std::wstring out=L"\"";
    std::size_t slashes=0;
    for(wchar_t c:arg) {
        if(c==L'\\') {++slashes;continue;}
        if(c==L'"') out.append(slashes*2+1,L'\\');
        else out.append(slashes,L'\\');
        slashes=0;out.push_back(c);
    }
    out.append(slashes*2,L'\\');
    out.push_back(L'"');
    return out;
}
std::wstring absolute(const wchar_t* path) {
    const DWORD count=GetFullPathNameW(path,0,nullptr,nullptr);
    if(!count) return {};
    std::wstring buf(count,L'\0');
    const DWORD got=GetFullPathNameW(path,count,buf.data(),nullptr);
    if(!got || got>=count) return {};
    buf.resize(got);return buf;
}
std::string utf8(const std::wstring& s) {
    if(s.empty()) return {};
    // Vista/Win7+ flags=0 replaces invalid UTF-16 rather than aborting.
    // Valid Unicode names are preserved in UTF-8.
    int len=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if(!len) return "[unrepresentable name]";
    std::string result(len,'\0');
    if(!WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),result.data(),len,nullptr,nullptr))
        return "[unrepresentable name]";
    return result;
}
std::string csv(const std::string& s) {
    std::string result="\"";
    for(char c:s) {if(c=='"')result+='"';result+=c;}
    return result+'"';
}
bool write_line(HANDLE file,const std::string& line) {
    DWORD written=0;
    return WriteFile(file,line.data(),static_cast<DWORD>(line.size()),&written,nullptr) && written==line.size();
}
// Write UTF-16 directly to a real console rather than using std::wcout
// with the legacy C locale. UTF-8 is used when stdout is redirected.
void progress(const std::wstring& line) {
    const HANDLE out=GetStdHandle(STD_OUTPUT_HANDLE);
    if(!out || out==INVALID_HANDLE_VALUE) return;
    DWORD mode=0,written=0;
    if(GetConsoleMode(out,&mode)) {
        (void)WriteConsoleW(out,line.data(),static_cast<DWORD>(line.size()),&written,nullptr);
    } else {
        const auto data=utf8(line);
        (void)WriteFile(out,data.data(),static_cast<DWORD>(data.size()),&written,nullptr);
    }
}
bool audio_extension(const std::wstring& name) {
    auto i=name.find_last_of(L'.'); if(i==std::wstring::npos)return false;
    auto ext=name.substr(i);
    for(auto& c:ext)c=static_cast<wchar_t>(std::towlower(c));
    static const std::array<std::wstring,12> supported{L".mp3",L".flac",L".ogg",L".oga",L".aif",L".aiff",L".aifc",L".m4a",L".wav",L".opus",L".aac",L".wma"};
    return std::find(supported.begin(),supported.end(),ext)!=supported.end();
}
struct ScanResult {
    wavecue::energy::Result analysis{};
    std::uint64_t samples=0;
    double seconds=0;
    const char* status="decode_error";
};
ScanResult analyze(const std::wstring& ffmpeg,const std::wstring& path,unsigned timeout_s) {
    using namespace wavecue::energy;
    ScanResult result;
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    HANDLE read_pipe=nullptr,write_pipe=nullptr;
    if(!CreatePipe(&read_pipe,&write_pipe,&security,0)) return result;
    Handle reader(read_pipe),writer(write_pipe);
    if(!SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0)) return result;
    Handle nul(CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          &security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!nul.valid()) return result;
    std::wstring command=quote(ffmpeg)+
        L" -nostdin -v error -xerror -i "+quote(path)+
        L" -map 0:a:0 -vn -ac 2 -ar 22050 -c:a pcm_f32le -f f32le pipe:1";
    STARTUPINFOW start{}; start.cb=sizeof(start);start.dwFlags=STARTF_USESTDHANDLES;
    start.hStdInput=nul.value;start.hStdOutput=writer.value;start.hStdError=nul.value;
    PROCESS_INFORMATION info{};
    Probe probe(22050,2);
    if(!CreateProcessW(ffmpeg.c_str(),command.data(),nullptr,nullptr,TRUE,
                       CREATE_NO_WINDOW,nullptr,nullptr,&start,&info)) return result;
    Handle process(info.hProcess),thread(info.hThread);
    writer.close();
    using Clock=std::chrono::steady_clock;
    const auto clock=Clock::now();
    const auto deadline=clock+std::chrono::seconds(timeout_s);
    const auto elapsed=[&](){return std::chrono::duration<double>(Clock::now()-clock).count();};
    const auto remaining_ms=[&](){
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
        return static_cast<DWORD>(std::max<std::int64_t>(0,ms));
    };
    std::array<unsigned char,16384> bytes{};
    std::array<float,4096> samples{};
    std::size_t trailing=0;
    bool ok=true,timed_out=false;
    while(true) {
        // The old blocking ReadFile could wait forever before the post-EOF
        // timeout. Peek first, read only available bytes, enforce the same
        // absolute deadline even if the child continues to stream forever.
        if(Clock::now()>=deadline){timed_out=true;break;}
        DWORD available=0;
        if(!PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr)) {
            if(GetLastError()!=ERROR_BROKEN_PIPE)ok=false;
            break;
        }
        if(!available) {
            const DWORD state=WaitForSingleObject(process.value,std::min<DWORD>(20,remaining_ms()));
            if(state==WAIT_FAILED){ok=false;break;}
            if(state==WAIT_OBJECT_0) {
                // Drain bytes that arrived between peek and child exit.
                if(!PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr)) {
                    if(GetLastError()!=ERROR_BROKEN_PIPE)ok=false;
                    break;
                }
                if(!available)break;
            } else continue;
        }
        DWORD read=0;
        const DWORD count=std::min<DWORD>(available,static_cast<DWORD>(bytes.size()-trailing));
        if(!ReadFile(reader.value,bytes.data()+trailing,count,&read,nullptr)) {
            if(GetLastError()!=ERROR_BROKEN_PIPE)ok=false;
            break;
        }
        if(!read)break;
        const auto size=trailing+read,frames=size/8;
        for(std::size_t i=0;i<frames*2;++i) {
            const auto* p=bytes.data()+4*i;
            std::uint32_t bits=std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|
                (std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
            std::memcpy(&samples[i],&bits,4);
        }
        probe.add_interleaved(samples.data(),frames);
        result.samples+=frames;
        trailing=size-frames*8;
        std::memmove(bytes.data(),bytes.data()+frames*8,trailing);
    }
    reader.close();
    DWORD exit_code=1;
    if(!timed_out && ok) {
        const DWORD state=WaitForSingleObject(process.value,remaining_ms());
        if(state==WAIT_TIMEOUT)timed_out=true;
        else if(state!=WAIT_OBJECT_0)ok=false;
    }
    if(timed_out || !ok) {
        // Never publish a partial energy score. Bound cleanup as well.
        // Terminate only this private decoder, never unrelated FFmpeg jobs.
        if(WaitForSingleObject(process.value,0)!=WAIT_OBJECT_0) {
            (void)TerminateProcess(process.value,1);
            (void)WaitForSingleObject(process.value,2000);
        }
        result.seconds=elapsed();
        result.status=timed_out?"timeout":"decode_error";
        return result;
    }
    result.seconds=elapsed();
    if(trailing || !GetExitCodeProcess(process.value,&exit_code) || exit_code!=0) return result;
    result.analysis=probe.result();
    result.status=result.analysis.valid?"ok":"insufficient_audio";
    return result;
}
struct Walker {
    const std::wstring& ffmpeg;
    HANDLE output;
    unsigned timeout_s;
    unsigned total=0,valid=0,failed=0,skipped_folders=0,timeouts=0;
    bool walk(const std::wstring& folder,const std::wstring& relative,unsigned depth=0) {
        if(depth>64){++skipped_folders;return true;}
        WIN32_FIND_DATAW entry{};
        const auto base=folder.back()==L'\\'?folder:folder+L"\\";
        HANDLE find=FindFirstFileW((base+L"*").c_str(),&entry);
        if(find==INVALID_HANDLE_VALUE){++skipped_folders;return true;}
        bool ok=true;
        do {
            const std::wstring name=entry.cFileName;
            if(name==L"." || name==L".." || (entry.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            const auto full=base+name,rel=relative.empty()?name:relative+L"\\"+name;
            if(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
                if(!walk(full,rel,depth+1)){ok=false;break;}
                continue;
            }
            if(!audio_extension(name))continue;
            ++total;
            progress(L"["+std::to_wstring(total)+L"] "+rel+L" : ");
            auto r=analyze(ffmpeg,full,timeout_s);
            if(r.analysis.valid) ++valid; else ++failed;
            if(std::strcmp(r.status,"timeout")==0) ++timeouts;
            std::ostringstream line;
            line.imbue(std::locale::classic());
            line<<std::fixed<<std::setprecision(6)<<csv(utf8(rel))<<','<<r.status<<','<<(r.analysis.valid?1:0)<<',';
            if(r.analysis.valid)line<<r.analysis.energy;
            for(auto f:r.analysis.features){line<<',';if(r.analysis.valid)line<<f;}
            line<<','<<double(r.samples)/22050<<','<<r.analysis.active_seconds<<','<<r.seconds<<"\r\n";
            if(!write_line(output,line.str())){ok=false;break;}
            progress(r.analysis.valid?L"OK\r\n":std::strcmp(r.status,"timeout")==0?L"TIMEOUT - skipped\r\n":
                    std::strcmp(r.status,"insufficient_audio")==0?L"insufficient audio - skipped\r\n":L"decode error - skipped\r\n");
        }while(FindNextFileW(find,&entry));
        if(ok && GetLastError()!=ERROR_NO_MORE_FILES) ++skipped_folders;
        FindClose(find);
        return ok;
    }
};
} // namespace
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc!=4 && argc!=5) {
            std::wcerr<<L"Usage: wavecue_energy_scan.exe \"C:\\path\\ffmpeg.exe\" \"C:\\Music\" \"C:\\energy.csv\" [timeout seconds]\n";
            return 1;
        }
        unsigned timeout_s=30;
        if(argc==5) {
            std::size_t consumed=0;
            const auto limit=std::stoul(argv[4],&consumed);
            if(consumed!=std::wcslen(argv[4]) || limit<1 || limit>600)
                throw std::invalid_argument("timeout must be 1-600 seconds");
            timeout_s=static_cast<unsigned>(limit);
        }
        const auto ffmpeg=absolute(argv[1]),root=absolute(argv[2]),out=absolute(argv[3]);
        const auto dir=GetFileAttributesW(root.c_str()), exe=GetFileAttributesW(ffmpeg.c_str());
        if(ffmpeg.empty() || root.empty() || out.empty() || dir==INVALID_FILE_ATTRIBUTES ||
           !(dir&FILE_ATTRIBUTE_DIRECTORY) || exe==INVALID_FILE_ATTRIBUTES ||
           (exe&FILE_ATTRIBUTE_DIRECTORY)) {
            std::wcerr<<L"Invalid ffmpeg or music directory.\n";return 1;
        }
        // CREATE_NEW prevents accidentally overwriting an existing report.
        Handle output(CreateFileW(out.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,
                                 CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output.valid()){std::wcerr<<L"Cannot create CSV (file already exists or directory is inaccessible).\n";return 1;}
        std::string header="track,status,valid,energy";
        for(const auto* name:wavecue::energy::feature_names)header+=std::string(",")+name;
        header+=",duration_seconds,active_seconds,elapsed_seconds\r\n";
        if(!write_line(output.value,header))return 1;
        progress(L"Per-track timeout: "+std::to_wstring(timeout_s)+L" seconds\r\n");
        Walker walker{ffmpeg,output.value,timeout_s};
        if(!walker.walk(root,L"")){std::wcerr<<L"CSV write failed; partial report.\n";return 1;}
        progress(L"Analyzed "+std::to_wstring(walker.valid)+L" / "+std::to_wstring(walker.total)+
                 L", skipped files "+std::to_wstring(walker.failed)+L" (timeouts "+
                 std::to_wstring(walker.timeouts)+L"), skipped folders "+std::to_wstring(walker.skipped_folders)+L"\r\n");
        return walker.valid?0:2;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
