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
    int len=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if(!len) throw std::runtime_error("path conversion failed");
    std::string result(len,'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),result.data(),len,nullptr,nullptr))
        throw std::runtime_error("path conversion failed");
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
ScanResult analyze(const std::wstring& ffmpeg,const std::wstring& path) {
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
    const auto clock=std::chrono::steady_clock::now();
    std::array<unsigned char,16384> bytes{};
    std::array<float,4096> samples{};
    std::size_t trailing=0;
    bool ok=true;
    while(true) {
        DWORD read=0;
        if(!ReadFile(reader.value,bytes.data()+trailing,static_cast<DWORD>(bytes.size()-trailing),&read,nullptr)) {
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
    if(WaitForSingleObject(process.value,30000)!=WAIT_OBJECT_0) {
        TerminateProcess(process.value,1);
        WaitForSingleObject(process.value,5000);
        return result;
    }
    result.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-clock).count();
    if(!ok || trailing || !GetExitCodeProcess(process.value,&exit_code) || exit_code!=0) return result;
    result.analysis=probe.result();
    result.status=result.analysis.valid?"ok":"insufficient_audio";
    return result;
}
struct Walker {
    const std::wstring& ffmpeg;
    HANDLE output;
    unsigned total=0,valid=0,failed=0,skipped_folders=0;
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
            auto r=analyze(ffmpeg,full);
            if(r.analysis.valid) ++valid; else ++failed;
            std::ostringstream line;
            line.imbue(std::locale::classic());
            line<<std::fixed<<std::setprecision(6)<<csv(utf8(rel))<<','<<r.status<<','<<(r.analysis.valid?1:0)<<',';
            if(r.analysis.valid)line<<r.analysis.energy;
            for(auto f:r.analysis.features){line<<',';if(r.analysis.valid)line<<f;}
            line<<','<<double(r.samples)/22050<<','<<r.analysis.active_seconds<<','<<r.seconds<<"\r\n";
            if(!write_line(output,line.str())){ok=false;break;}
            std::wcout<<L"["<<total<<L"] "<<rel<<L" : "<<(r.analysis.valid?L"OK":L"skipped")<<L'\n';
        }while(FindNextFileW(find,&entry));
        if(ok && GetLastError()!=ERROR_NO_MORE_FILES) ++skipped_folders;
        FindClose(find);
        return ok;
    }
};
} // namespace
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc!=4) {
            std::wcerr<<L"Usage: wavecue_energy_scan.exe \"C:\\path\\ffmpeg.exe\" \"C:\\Music\" \"C:\\energy.csv\"\n";
            return 1;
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
        Walker walker{ffmpeg,output.value};
        if(!walker.walk(root,L"")){std::wcerr<<L"CSV write failed; partial report.\n";return 1;}
        std::wcout<<L"Analyzed "<<walker.valid<<L" / "<<walker.total
                  <<L", skipped files "<<walker.failed<<L", skipped folders "<<walker.skipped_folders<<L"\n";
        return walker.valid?0:2;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
