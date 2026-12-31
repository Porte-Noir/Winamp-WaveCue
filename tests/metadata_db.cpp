#include "../src/metadata_db.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <thread>
#include <vector>
#include <cmath>
using wavecue::cache::Database;
#include "../src/core.hpp"
#include "../src/energy_lamps.hpp"
#include <optional>
#include <cstdio>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
int _wfopen_s(FILE** f,const wchar_t* p,const wchar_t* m){
    *f=fopen(std::filesystem::path(p).c_str(),m[0]=='r'?"rb":"wb");return !*f;
}
int GetCurrentProcessId(){return 1;}
constexpr int MOVEFILE_REPLACE_EXISTING=1,MOVEFILE_WRITE_THROUGH=8;
bool MoveFileExW(const wchar_t* a,const wchar_t* b,int){std::filesystem::rename(a,b);return true;}
void DeleteFileW(const wchar_t* a){std::filesystem::remove(a);}
#endif
struct FileStamp{uint64_t size,modified;};
struct Task{std::wstring path;FileStamp stamp;};
FileStamp stamp{123,456};
bool ReadFileStamp(const std::wstring&,FileStamp& out){out=stamp;return true;}
std::wstring CachePath(const std::wstring& path){return path;}
Database g_metadataDb;
bool g_legacyCache=true;
uint64_t g_energyRevision=0;
#define WAVECUE_SQLITE_CACHE 1
#include "../src/energy_cache.inc"
#undef WAVECUE_SQLITE_CACHE
int main(){
    const auto dir=std::filesystem::temp_directory_path()/("wavecue-db-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(std::filesystem::create_directory(dir));
    const auto path=dir/"metadata.sqlite3";
    Database db;
#ifdef _WIN32
    assert(db.openUtf16(path.c_str()));
#else
    assert(db.openUtf8(path.c_str()));
#endif
    assert(db.ready()&&!db.read(1).hasMeta);
    // A migrated record may fill an empty column, never override a newer row.
    assert(db.writeMeta(1,{10,20},4,120,true));
    assert(db.writeMeta(1,{99,88},7,140,true));
    assert(db.read(1).meta.size==10&&db.read(1).key==4);
    assert(db.writeEnergy(1,{10,20},10.82,0x57450403u,3,true));
    assert(db.writeEnergy(1,{10,20},8.0,0x57450301u,1,true));
    assert(db.writeTempo(1,true));assert(db.writeTempo(1,false,true));
    auto row=db.read(1);assert(row.hasEnergy&&row.score==10.82&&row.valid==3&&row.alternate);
    assert(db.writeMeta(1,{10,20},-2,130));row=db.read(1);assert(row.key==4&&row.bpm==130);
    assert(db.writeMeta(1,{11,21},-2,140));row=db.read(1);assert(row.key==-2&&row.bpm==140);
    assert(row.energy.size==10&&row.energy.modified==20&&row.alternate);
    assert(db.writeEnergy(2,{3,4},0,0x57450301u,0));assert(db.read(2).hasEnergy&&!db.read(2).valid);
    // Eight simultaneous independent writers and readers.
    constexpr int count=1000;
    std::vector<std::thread> writers;
    for(int slot=0;slot<8;++slot)writers.emplace_back([&,slot]{
        for(int n=0;n<count;++n){
            const uint64_t id=0x8000000000000000ULL+slot*count+n;
            assert(db.writeMeta(id,{123,456},n%24,120+slot));
            assert(db.writeEnergy(id,{123,456},9.0+slot/10.,0x57450403u,1));
            auto r=db.read(id);assert(r.hasMeta&&r.hasEnergy&&r.key==n%24&&r.bpm==120+slot);
            assert(r.score==9.0+slot/10.&&r.energy.modified==456);
        }
    });
    for(auto& thread:writers)thread.join();
    assert(db.errors()==0);db.close();
#ifdef _WIN32
    assert(db.openUtf16(path.c_str()));
#else
    assert(db.openUtf8(path.c_str()));
#endif
    assert(db.read(1).alternate&&db.read(1).valid==3);
    for(int slot=0;slot<8;++slot)for(int n=0;n<count;++n){
        const uint64_t id=0x8000000000000000ULL+slot*count+n;
        auto r=db.read(id);assert(r.hasMeta&&r.hasEnergy&&r.bpm==120+slot&&r.key==n%24);
    }
    db.close();
    // Exercise the production energy-cache adapter with a real legacy record.
    const auto migrationPath=dir/"migration.sqlite3";
#ifdef _WIN32
    assert(g_metadataDb.openUtf16(migrationPath.c_str()));
#else
    assert(g_metadataDb.openUtf8(migrationPath.c_str()));
#endif
    const auto source=dir/"legacy-track";
    Task task{source.wstring(),stamp};
    const auto old=task.path+L".energy";
    FILE* f=nullptr;assert(!_wfopen_s(&f,old.c_str(),L"wb") && f);
    const EnergyRecord legacy{stamp.size,stamp.modified,10.85,0x57450403u,3};
    assert(fwrite(&legacy,sizeof legacy,1,f)==1);fclose(f);
    std::optional<double> score;unsigned char k=0;
    assert(!ReadEnergy(task,score,&k,true)&&score==10.85&&k==2);
    assert(ReadEnergy(task,score,&k)&&score==10.85&&k==2);
    assert(g_metadataDb.read(wavecue::path_hash(task.path)).valid==3);
    SaveEnergy(task,9.5,1);
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(!ReadEnergy(task,score,&k,true)); // Missing V4, whichever profile is selected.
        assert(ReadEnergy(task,score,&k) && score==9.5 && k==(mode==EnergyMode::V3?0:1));
    }
    g_energyMode=EnergyMode::V3;
    SaveEnergy(task,9.5,1,{10.2,0}); // A single backfill prepares all profiles.
    const auto allProfilesRevision=g_energyRevision;
    g_energyMode=EnergyMode::V4;
    assert(ReadEnergy(task,score,&k,true) && score==10.2 && k==0);
    EnergyVariant both;
    assert(ReadEnergy(task,score,&k,true,&both) && score==9.5 && k==1 && both.score==10.2);
    g_energyMode=EnergyMode::V3;
    assert(ReadEnergy(task,score,&k,true) && score==9.5 && k==0);
    g_energyMode=EnergyMode::K1;
    assert(ReadEnergy(task,score,&k,true) && score==9.5 && k==1);
    assert(g_energyRevision==allProfilesRevision);
    // Restart the cache connection: the full record is persistent, and
    // each active profile sees a cache hit without a new write.
    g_metadataDb.close();
#ifdef _WIN32
    assert(g_metadataDb.openUtf16(migrationPath.c_str()));
#else
    assert(g_metadataDb.openUtf8(migrationPath.c_str()));
#endif
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(ReadEnergy(task,score,&k,true));
        assert(score==(mode==EnergyMode::V4?10.2:9.5));
        assert(k==(mode==EnergyMode::K1?1:0));
        assert(ReadEnergy(task,score,&k,true,&both) && score==9.5 && k==1 && both.score==10.2);
    }
    assert(g_energyRevision==allProfilesRevision);
    g_energyMode=EnergyMode::K1;
    const auto id=wavecue::path_hash(task.path);
    // A previously indexed track in the widened band needs only energy
    // analysis; key, BPM and the user's alternate-tempo choice stay intact.
    assert(g_metadataDb.writeMeta(id,{stamp.size,stamp.modified},7,116));
    assert(g_metadataDb.writeTempo(id,true));
    assert(g_metadataDb.writeEnergy(id,{stamp.size,stamp.modified},9.28786,EnergyDirectVersion,1));
    assert(g_metadataDb.writeV4(id,{stamp.size,stamp.modified},9.28786,1,9.16843,0));
    assert(ReadEnergy(task,score,&k) && score==9.28786 && k==0);
    assert(!ReadEnergy(task,score,&k,true));
    SaveEnergy(task,9.28786,1,{9.25,1});
    assert(ReadEnergy(task,score,&k,true) && score==9.28786 && k==1);
    auto updated=g_metadataDb.read(id);
    assert(updated.version==EnergyChill250Version && updated.v4Promo==EnergyV4PolicyBit+1);
    assert(updated.key==7 && updated.bpm==116 && updated.alternate);
    g_energyMode=EnergyMode::V4;
    assert(ReadEnergy(task,score,&k,true) && score==9.25 && k==1);
    // No kick match: a completed negative check must not be requeued.
    SaveEnergy(task,9.28786,0,{9.27,0});
    assert(ReadEnergy(task,score,&k,true) && score==9.27 && k==0);
    // Existing V4 results in the new band need a new negative or positive
    // decision even when the V3 score does not lie in that band.
    assert(g_metadataDb.writeEnergy(id,{stamp.size,stamp.modified},9.5,EnergyDirectVersion,1));
    assert(g_metadataDb.writeV4(id,{stamp.size,stamp.modified},9.5,1,9.3,0));
    for(auto mode:{EnergyMode::V3,EnergyMode::K1,EnergyMode::V4}){
        g_energyMode=mode;
        assert(!ReadEnergy(task,score,&k,true) && score==(mode==EnergyMode::V4?9.3:9.5));
    }
    SaveEnergy(task,9.5,0,{9.3,0});
    assert(ReadEnergy(task,score,&k,true) && score==9.3 && k==0);
    // Old positive K1 results suffice to correct the old V4 display.
    assert(g_metadataDb.writeEnergy(id,{stamp.size,stamp.modified},9.5,EnergyDirectVersion,2));
    assert(g_metadataDb.writeV4(id,{stamp.size,stamp.modified},9.5,2,9.10,0));
    assert(ReadEnergy(task,score,&k,true) && score==9.25 && k==1);
    g_energyMode=EnergyMode::K1;
    assert(std::filesystem::exists(std::filesystem::path(old)));
    // Legacy source is untouched, even when new analysis supersedes it.
    assert(!_wfopen_s(&f,old.c_str(),L"rb")&&f);
    EnergyRecord observed{};assert(fread(&observed,sizeof observed,1,f)==1);fclose(f);
    assert(observed.score==10.85&&observed.valid==3);
    ++stamp.modified;task.stamp=stamp;assert(!ReadEnergy(task,score,&k,true));
    SaveEnergy(task,{});assert(ReadEnergy(task,score,&k,true)&&!score&&k==0);
    g_metadataDb.close();
    std::filesystem::remove_all(dir);
}
