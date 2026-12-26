#include <cstdio>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <cassert>
#include <filesystem>
#include <chrono>
namespace fs=std::filesystem;
struct FileStamp{uint64_t size,modified;};
struct Task{std::wstring path;FileStamp stamp;};
FileStamp stamp{123,456};
bool ReadFileStamp(const std::wstring&,FileStamp& out){out=stamp;return true;}
std::wstring CachePath(const std::wstring& p){return p;}
#ifdef _WIN32
#include <windows.h>
#else
int _wfopen_s(FILE** f,const wchar_t* p,const wchar_t* m){
    *f=fopen(fs::path(p).c_str(),m[0]=='r'?"rb":"wb");return !*f;
}
int GetCurrentProcessId(){return 1;}
constexpr int MOVEFILE_REPLACE_EXISTING=1;
bool MoveFileExW(const wchar_t* a,const wchar_t* b,int){fs::rename(a,b);return true;}
void DeleteFileW(const wchar_t* a){fs::remove(a);}
#endif
uint64_t g_energyRevision=0;
#include "../src/energy_cache.inc"
int main(){
    auto temp=fs::temp_directory_path()/("wc-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!fs::create_directory(temp))return 2;
    Task task{(temp/"cache").wstring(),stamp};
    std::optional<double> score;
    assert(!ReadEnergy(task,score));
    SaveEnergy(task,8.5);assert(ReadEnergy(task,score)&&score==8.5);
    assert(g_energyRevision==1);
    ++stamp.modified;
    SaveEnergy(task,2.0);assert(ReadEnergy(task,score)&&score==8.5);
    assert(g_energyRevision==1);
    task.stamp=stamp;assert(!ReadEnergy(task,score));
    SaveEnergy(task,{});assert(ReadEnergy(task,score)&&!score);
    fs::resize_file(temp/"cache.energy",4);assert(!ReadEnergy(task,score));
    fs::remove_all(temp);
}
