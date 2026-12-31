#include "../src/energy_lamps.hpp"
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
    // A V3-only cache is readable, but incomplete in every profile.
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(ReadEnergy(task,score)&&score==8.5);
        assert(!ReadEnergy(task,score,nullptr,true)&&score==8.5);
    }
    g_energyMode=EnergyMode::K1;
    ++stamp.modified;
    SaveEnergy(task,2.0);assert(ReadEnergy(task,score)&&score==8.5);
    assert(g_energyRevision==1);
    task.stamp=stamp;assert(!ReadEnergy(task,score));
    SaveEnergy(task,{});
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(ReadEnergy(task,score,nullptr,true)&&!score);
    }
    g_energyMode=EnergyMode::K1;
    unsigned char k=0;
    // Supply the second result, just as FinishDecodedWave does. The
    // legacy fixtures below isolate K1 version handling using a valid V4.
    auto saveAll=[&](double v,unsigned char promotion=0){
        SaveEnergy(task,v,promotion,{v,0});
    };
    auto validV4=[&](double v){
        FILE* extra=nullptr;
        assert(!_wfopen_s(&extra,(task.path+L".energy4").c_str(),L"wb") && extra);
        EnergyRecord record{stamp.size,stamp.modified,v,EnergyV4NewVersion,0};
        assert(fwrite(&record,sizeof record,1,extra)==1);
        assert(fclose(extra)==0);
    };
    saveAll(11.2,true);
    assert(ReadEnergy(task,score,&k,true) && k && score==11.2);
    saveAll(11.2,false);
    assert(ReadEnergy(task,score,&k,true) && !k && score==11.2);
    FILE* legacy=nullptr;
    if(_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") || !legacy)return 3;
    EnergyRecord rec{stamp.size,stamp.modified,11.2,0x57450301,1};
    fwrite(&rec,sizeof rec,1,legacy);
    fclose(legacy);
    assert(ReadEnergy(task,score,&k) && !k && score==11.2);
    assert(!ReadEnergy(task,score,&k,true));
    // Cache records from the previous 11.500 cutoff. Keep the V3 score;
    // request K1 only for an old record that is now in the candidate band.
    for(double v:{11.49999,11.500,11.50696014,11.74999,11.750,12.0}){
        legacy=nullptr;
        if(_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") || !legacy)return 4;
        const bool oldTested=v<11.500;
        EnergyRecord old{stamp.size,stamp.modified,v,oldTested?0x57450401u:0x57450301u,oldTested?2u:1u};
        fwrite(&old,sizeof old,1,legacy);
        fclose(legacy);
        validV4(v);
        assert(ReadEnergy(task,score,&k) && score==v && k==oldTested);
        const bool needsNew=v>=11.500 && v<11.750;
        assert(ReadEnergy(task,score,&k,true)==!needsNew && score==v);
        saveAll(v,false);
        assert(ReadEnergy(task,score,&k,true) && score==v && !k);
    }
    // Pre-Chill-K1 records: only the new eligible range needs a scan.
    for(double v:{9.39999,9.400,9.527,9.72699,9.727,10.044}){
        legacy=nullptr;
        if(_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") || !legacy)return 5;
        EnergyRecord old{stamp.size,stamp.modified,v,0x57450301u,1u};
        fwrite(&old,sizeof old,1,legacy);
        fclose(legacy);
        validV4(v);
        const bool eligible=wavecue::lamps::chillCandidate(v);
        assert(ReadEnergy(task,score,&k) && score==v && !k);
        assert(ReadEnergy(task,score,&k,true)==(v>=11.070) && score==v);
        saveAll(v,eligible);
        assert(ReadEnergy(task,score,&k,true) && score==v && k==eligible);
        saveAll(v,false);
        assert(ReadEnergy(task,score,&k,true) && score==v && !k);
    }
    // Older K1 records below High require new descriptors on indexing.
    for(double v:{9.39999,9.4,9.64132235,9.72699,9.727,10.044,11.070,11.74999,11.750}){
        for(uint32_t valid:{1u,2u}){
            legacy=nullptr;
            if(_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") || !legacy)return 6;
            EnergyRecord old{stamp.size,stamp.modified,v,0x57450401u,valid};
            fwrite(&old,sizeof old,1,legacy);
            fclose(legacy);
            validV4(v);
            assert(ReadEnergy(task,score,&k) && score==v && k==(valid==2));
            const bool needs=v<11.070;
            assert(ReadEnergy(task,score,&k,true)==!needs && score==v);
            saveAll(v,true);
            assert(ReadEnergy(task,score,&k,true) && score==v && k==wavecue::lamps::candidate(v));
            saveAll(v,false);
            assert(ReadEnergy(task,score,&k,true) && score==v && !k);
        }
    }
    for(double v:{8.5,9.712,9.9,10.903,11.06999}){
        for(unsigned version:{0x57450301u,0x57450401u,0x57450402u}){
            if(_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") || !legacy)return 7;
            EnergyRecord old{stamp.size,stamp.modified,v,version,1u};
            fwrite(&old,sizeof old,1,legacy);fclose(legacy);
            validV4(v);
            assert(ReadEnergy(task,score,&k) && score==v && !k);
            assert(!ReadEnergy(task,score,&k,true));
        }
        saveAll(v,wavecue::lamps::DirectHigh);
        assert(ReadEnergy(task,score,&k,true) && score==v && k==wavecue::lamps::DirectHigh);
        assert(wavecue::lamps::level(score,k)==4);
        saveAll(v);
        assert(ReadEnergy(task,score,&k,true) && score==v && !k);
    }
    // The old direct-High version tested the former Chill floor only.
    for(double v:{9.24999,9.25,9.28786,9.39999,9.4,9.8,11.069}){
        assert(!_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") && legacy);
        EnergyRecord old{stamp.size,stamp.modified,v,EnergyDirectVersion,1u};
        fwrite(&old,sizeof old,1,legacy);fclose(legacy);
        validV4(v);
        assert(ReadEnergy(task,score,&k) && score==v && k==0);
        const bool stale=wavecue::lamps::newChillBand(v);
        assert(ReadEnergy(task,score,&k,true)==!stale);
        for(auto mode:{EnergyMode::V3,EnergyMode::V4}){
            g_energyMode=mode;
            assert(ReadEnergy(task,score,&k,true)==!stale && score==v && k==0);
        }
        g_energyMode=EnergyMode::K1;
        saveAll(v,0);
        assert(ReadEnergy(task,score,&k,true) && score==v && k==0);
    }
    // A cached V4 score in the extended band can require a scan even
    // if the original score is outside it. A positive K1 flag, however,
    // allows preservation without rescanning.
    auto oldV4=[&](double raw,unsigned char promotion,double variant){
        assert(!_wfopen_s(&legacy,(task.path+L".energy").c_str(),L"wb") && legacy);
        EnergyRecord base{stamp.size,stamp.modified,raw,EnergyDirectVersion,uint32_t(promotion+1)};
        fwrite(&base,sizeof base,1,legacy);fclose(legacy);
        assert(!_wfopen_s(&legacy,(task.path+L".energy4").c_str(),L"wb") && legacy);
        EnergyRecord extra{stamp.size,stamp.modified,variant,EnergyV4OldVersion,0u};
        fwrite(&extra,sizeof extra,1,legacy);fclose(legacy);
    };
    oldV4(9.5,0,9.30);
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(!ReadEnergy(task,score,&k,true));
        assert(score==(mode==EnergyMode::V4?9.30:9.5));
    }
    SaveEnergy(task,9.5,0,{9.30,0});
    assert(ReadEnergy(task,score,&k,true) && score==9.30 && !k);
    oldV4(9.5,1,9.10);
    assert(ReadEnergy(task,score,&k,true) && score==9.25 && k==1);
    g_energyMode=EnergyMode::K1;
    fs::remove(fs::path(task.path+L".energy4"));
    SaveEnergy(task,9.5,1);
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(!ReadEnergy(task,score,&k,true)); // Needs a V4 backfill in every profile.
        assert(ReadEnergy(task,score,&k) && score==9.5 && k==(mode==EnergyMode::V3?0:1));
    }
    // Index while V3 is displayed. All later profile switches are cache hits.
    g_energyMode=EnergyMode::V3;
    SaveEnergy(task,9.5,1,{10.2,0});
    const auto revision=g_energyRevision;
    g_energyMode=EnergyMode::V4;
    assert(ReadEnergy(task,score,&k,true) && score==10.2 && k==0);
    EnergyVariant both;
    assert(ReadEnergy(task,score,&k,true,&both) && score==9.5 && k==1 && both.score==10.2);
    g_energyMode=EnergyMode::V3;
    assert(ReadEnergy(task,score,&k,true) && score==9.5 && k==0);
    g_energyMode=EnergyMode::K1;
    assert(ReadEnergy(task,score,&k,true) && score==9.5 && k==1);
    assert(g_energyRevision==revision);
    fs::resize_file(temp/"cache.energy",4);assert(!ReadEnergy(task,score));
    fs::remove_all(temp);
}
