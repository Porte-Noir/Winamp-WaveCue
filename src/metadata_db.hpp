#pragma once
#include <sqlite3.h>
#include <cstdint>
#include <mutex>
#include <atomic>
#include <initializer_list>

namespace wavecue::cache {
struct Stamp {uint64_t size=0,modified=0;};
struct Row {
    bool hasMeta=false,hasEnergy=false,hasTempo=false;
    Stamp meta,energy;
    int key=-2,bpm=-2;
    double score=0,v4Score=0;
    int v4Promo=-1;
    uint32_t version=0,valid=0;
    bool alternate=false;
};
// Serialized access to a single connection. Fields are independent: a new
// energy version never invalidates Key/BPM or the user's tempo preference.
class Database {
    std::mutex mutex_;
    sqlite3* db_=nullptr;
    std::atomic<unsigned> errors_{0};
    sqlite3_stmt *read_=nullptr,*meta_=nullptr,*energy_=nullptr,*tempo_=nullptr,*v4_=nullptr;
    bool initialize(int rc) {
        if(rc!=SQLITE_OK || !db_){closeUnlocked();return false;}
        sqlite3_busy_timeout(db_,5000);
        const char* schema=
            "PRAGMA journal_mode=WAL;PRAGMA synchronous=NORMAL;"
            "CREATE TABLE IF NOT EXISTS tracks("
            "id INTEGER PRIMARY KEY,ms INTEGER,mt INTEGER,k INTEGER,b INTEGER,"
            "es INTEGER,et INTEGER,score REAL,ver INTEGER,valid INTEGER,alt INTEGER);"
            "CREATE TABLE IF NOT EXISTS energy4_v1(id INTEGER PRIMARY KEY,s INTEGER,t INTEGER,raw REAL,k INTEGER,v REAL,p INTEGER);";
        if(sqlite3_exec(db_,schema,nullptr,nullptr,nullptr)!=SQLITE_OK ||
           !prepare(read_,"SELECT ms,mt,a.k,b,es,et,score,ver,valid,alt,z.v,z.p FROM tracks a "
            "LEFT JOIN energy4_v1 z ON z.id=a.id AND z.s=a.es AND z.t=a.et AND z.raw=a.score AND z.k=a.valid WHERE a.id=?1") ||
           !prepare(meta_,"INSERT INTO tracks(id,ms,mt,k,b) VALUES(?1,?2,?3,?4,?5) "
            "ON CONFLICT(id) DO UPDATE SET "
            "k=CASE WHEN excluded.k=-2 AND tracks.ms=excluded.ms AND tracks.mt=excluded.mt THEN tracks.k ELSE excluded.k END,"
            "b=CASE WHEN excluded.b=-2 AND tracks.ms=excluded.ms AND tracks.mt=excluded.mt THEN tracks.b ELSE excluded.b END,"
            "ms=excluded.ms,mt=excluded.mt WHERE ?6=0 OR tracks.ms IS NULL") ||
           !prepare(energy_,"INSERT INTO tracks(id,es,et,score,ver,valid) VALUES(?1,?2,?3,?4,?5,?6) "
            "ON CONFLICT(id) DO UPDATE SET es=excluded.es,et=excluded.et,score=excluded.score,"
            "ver=excluded.ver,valid=excluded.valid WHERE ?7=0 OR tracks.es IS NULL") ||
           !prepare(v4_,"INSERT OR REPLACE INTO energy4_v1 VALUES(?1,?2,?3,?4,?5,?6,?7)") ||
           !prepare(tempo_,"INSERT INTO tracks(id,alt) VALUES(?1,?2) "
            "ON CONFLICT(id) DO UPDATE SET alt=excluded.alt WHERE ?3=0 OR tracks.alt IS NULL")){
            closeUnlocked();return false;
        }
        return true;
    }
    bool prepare(sqlite3_stmt*& s,const char* sql){return sqlite3_prepare_v2(db_,sql,-1,&s,nullptr)==SQLITE_OK;}
    void closeUnlocked(){
        for(auto** s:{&read_,&meta_,&energy_,&tempo_,&v4_}){sqlite3_finalize(*s);*s=nullptr;}
        if(db_) sqlite3_close(db_);
        db_=nullptr;
    }
    static void number(sqlite3_stmt* s,int i,uint64_t x){sqlite3_bind_int64(s,i,static_cast<sqlite3_int64>(x));}
    static uint64_t number(sqlite3_stmt* s,int i){return static_cast<uint64_t>(sqlite3_column_int64(s,i));}
    bool commit(sqlite3_stmt* s){
        const bool ok=sqlite3_step(s)==SQLITE_DONE;
        sqlite3_reset(s);sqlite3_clear_bindings(s);
        if(!ok)++errors_;
        return ok;
    }
public:
    Database()=default;
    Database(const Database&)=delete;
    Database& operator=(const Database&)=delete;
    ~Database(){close();}
    bool openUtf8(const char* path){std::lock_guard<std::mutex> lock(mutex_);closeUnlocked();
        const int rc=sqlite3_open(path,&db_);return initialize(rc);}
    bool openUtf16(const void* path){std::lock_guard<std::mutex> lock(mutex_);closeUnlocked();
        const int rc=sqlite3_open16(path,&db_);return initialize(rc);}
    void close(){std::lock_guard<std::mutex> lock(mutex_);closeUnlocked();}
    bool ready(){std::lock_guard<std::mutex> lock(mutex_);return db_!=nullptr;}
    unsigned errors()const{return errors_.load();}
    Row read(uint64_t id){
        std::lock_guard<std::mutex> lock(mutex_);
        Row row;
        if(!read_)return row;
        number(read_,1,id);
        const int rc=sqlite3_step(read_);
        if(rc==SQLITE_ROW){
            if(sqlite3_column_type(read_,11)!=SQLITE_NULL){
                row.v4Score=sqlite3_column_double(read_,10);row.v4Promo=sqlite3_column_int(read_,11);
            }
            row.hasMeta=sqlite3_column_type(read_,0)!=SQLITE_NULL;
            row.hasEnergy=sqlite3_column_type(read_,4)!=SQLITE_NULL;
            row.hasTempo=sqlite3_column_type(read_,9)!=SQLITE_NULL;
            if(row.hasMeta){row.meta={number(read_,0),number(read_,1)};
                row.key=sqlite3_column_int(read_,2);row.bpm=sqlite3_column_int(read_,3);}
            if(row.hasEnergy){row.energy={number(read_,4),number(read_,5)};
                row.score=sqlite3_column_double(read_,6);
                row.version=static_cast<uint32_t>(number(read_,7));
                row.valid=static_cast<uint32_t>(number(read_,8));}
            if(row.hasTempo)row.alternate=sqlite3_column_int(read_,9)!=0;
        } else if(rc!=SQLITE_DONE)++errors_;
        sqlite3_reset(read_);sqlite3_clear_bindings(read_);return row;
    }
    bool writeMeta(uint64_t id,Stamp stamp,int key,int bpm,bool import=false){
        std::lock_guard<std::mutex> lock(mutex_);if(!meta_)return false;
        number(meta_,1,id);number(meta_,2,stamp.size);number(meta_,3,stamp.modified);
        sqlite3_bind_int(meta_,4,key);sqlite3_bind_int(meta_,5,bpm);sqlite3_bind_int(meta_,6,import);
        return commit(meta_);
    }
    bool writeV4(uint64_t id,Stamp stamp,double raw,unsigned valid,double score,int promotion){
        std::lock_guard<std::mutex> lock(mutex_);if(!v4_)return false;
        number(v4_,1,id);number(v4_,2,stamp.size);number(v4_,3,stamp.modified);
        sqlite3_bind_double(v4_,4,raw);number(v4_,5,valid);
        sqlite3_bind_double(v4_,6,score);sqlite3_bind_int(v4_,7,promotion);
        return commit(v4_);
    }
    bool writeEnergy(uint64_t id,Stamp stamp,double score,uint32_t version,uint32_t valid,bool import=false){
        std::lock_guard<std::mutex> lock(mutex_);if(!energy_)return false;
        number(energy_,1,id);number(energy_,2,stamp.size);number(energy_,3,stamp.modified);
        sqlite3_bind_double(energy_,4,score);number(energy_,5,version);number(energy_,6,valid);
        sqlite3_bind_int(energy_,7,import);return commit(energy_);
    }
    bool writeTempo(uint64_t id,bool alt,bool import=false){
        std::lock_guard<std::mutex> lock(mutex_);if(!tempo_)return false;
        number(tempo_,1,id);sqlite3_bind_int(tempo_,2,alt);sqlite3_bind_int(tempo_,3,import);return commit(tempo_);
    }
};
}
