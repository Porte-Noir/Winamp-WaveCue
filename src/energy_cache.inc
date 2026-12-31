// Independent of RMS and .meta. A completed but unusable signal has status 0.
struct EnergyRecord {
    uint64_t size,modified;
    double score;
    uint32_t version,valid;
};
using EnergyMode=wavecue::lamps::Profile;
using EnergyVariant=wavecue::lamps::Variant;
std::atomic<EnergyMode> g_energyMode{EnergyMode::K1};
// Requesting both outputs keeps the original fields intact in WaveData.
// View-only consumers (catalogue and planner) receive the selected projection.
bool ReadEnergy(const Task& t,std::optional<double>& value,unsigned char* promoted=nullptr,bool needK1=false,EnergyVariant* both=nullptr) {
    if(both)*both={};
    const auto mode=g_energyMode.load();
    EnergyVariant variant{};
    if(promoted)*promoted=false;
    value.reset();
    EnergyRecord rec{};
    bool ok=false;
#ifdef WAVECUE_SQLITE_CACHE
    const bool db=g_metadataDb.ready();
    const auto id=wavecue::path_hash(t.path);
    bool fromLegacy=false;
    if(db){
        const auto row=g_metadataDb.read(id);
        if(row.hasEnergy){
            rec={row.energy.size,row.energy.modified,row.score,row.version,row.valid};ok=true;
            if(row.v4Promo>=0 && row.v4Promo<=2 && std::isfinite(row.v4Score))
                variant={row.v4Score,static_cast<unsigned char>(row.v4Promo)};
        } else if(!g_legacyCache)return false;
    }
    if(!ok){
#endif
    FILE* f=nullptr;
    if(_wfopen_s(&f,(CachePath(t.path)+L".energy").c_str(),L"rb") || !f)return false;
    ok=fread(&rec,sizeof rec,1,f)==1 && fgetc(f)==EOF;
    fclose(f);
    if(ok && rec.valid && !_wfopen_s(&f,(CachePath(t.path)+L".energy4").c_str(),L"rb") && f){
        EnergyRecord extra{};
        if(fread(&extra,sizeof extra,1,f)==1 && fgetc(f)==EOF &&
           extra.version==0x57450475 && extra.size==rec.size && extra.modified==rec.modified &&
           extra.valid<=2 && std::isfinite(extra.score))
            variant={extra.score,static_cast<unsigned char>(extra.valid)};
        fclose(f);
    }
#ifdef WAVECUE_SQLITE_CACHE
        fromLegacy=ok && db;
    }
#endif
    // Read existing scores until the audio is reindexed. Legacy records
    // below High lack the descriptors needed for direct promotion.
    const bool legacy=rec.version==0x57450301;
    const bool direct=rec.version==0x57450403;
    if(!ok || (!legacy && !direct && rec.version!=0x57450401 && rec.version!=0x57450402) ||
       rec.valid>(legacy?1u:direct?3u:2u) || rec.size!=t.stamp.size ||
       rec.modified!=t.stamp.modified || !std::isfinite(rec.score))return false;
#ifdef WAVECUE_SQLITE_CACHE
    if(fromLegacy){
        g_metadataDb.writeEnergy(id,{rec.size,rec.modified},rec.score,rec.version,rec.valid,true);
        if(variant.score)g_metadataDb.writeV4(id,{rec.size,rec.modified},rec.score,rec.valid,*variant.score,variant.promotion);
    }
#endif
    if(rec.valid)value=rec.score;
    unsigned char k=rec.valid?static_cast<unsigned char>(rec.valid-1):0;
    if(both)*both=variant;
    else wavecue::lamps::project(mode,value,k,variant);
    if(promoted)*promoted=k;
    if(needK1 && rec.valid && mode==EnergyMode::V4 && !variant.score)return false;
    if(needK1 && rec.valid && mode!=EnergyMode::V3 &&
       ((!direct && rec.score<wavecue::lamps::HighLimit) ||
        (legacy && wavecue::lamps::highCandidate(rec.score))))return false;
    return true;
}
void SaveEnergy(const Task& t,const std::optional<double>& value,unsigned char promoted=0,EnergyVariant variant={}) {
    FileStamp current{};
    if(!ReadFileStamp(t.path,current)||current.size!=t.stamp.size||
       current.modified!=t.stamp.modified)return;
    const bool below=value && *value<wavecue::lamps::HighLimit;
    const bool high=value && wavecue::lamps::highCandidate(*value);
    const bool direct=below && promoted==wavecue::lamps::DirectHigh;
    const bool ordinary=value && promoted==1 && wavecue::lamps::candidate(*value);
    EnergyRecord rec{current.size,current.modified,value.value_or(0.),
                     below?0x57450403u:high?0x57450401u:0x57450301u,
                     direct?3u:ordinary?2u:value?1u:0u};
#ifdef WAVECUE_SQLITE_CACHE
    if(g_metadataDb.ready()){
        if(g_metadataDb.writeEnergy(wavecue::path_hash(t.path),{rec.size,rec.modified},rec.score,rec.version,rec.valid)){
            if(value && variant.score)
                g_metadataDb.writeV4(wavecue::path_hash(t.path),{rec.size,rec.modified},rec.score,rec.valid,*variant.score,variant.promotion);
            ++g_energyRevision;
        }
        return;
    }
#endif
    auto writeRecord=[&](const wchar_t* suffix,const EnergyRecord& data){
        auto dest=CachePath(t.path)+suffix,tmp=dest+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        FILE* f=nullptr;
        if(_wfopen_s(&f,tmp.c_str(),L"wb")||!f)return;
        bool ok=fwrite(&data,sizeof data,1,f)==1;
        if(fclose(f)!=0 || !ok || !MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING))
            DeleteFileW(tmp.c_str());
        else ++g_energyRevision;
    };
    writeRecord(L".energy",rec);
    if(value && variant.score)
        writeRecord(L".energy4",{rec.size,rec.modified,*variant.score,0x57450475u,variant.promotion});
}
