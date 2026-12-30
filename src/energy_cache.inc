// Independent of RMS and .meta. A completed but unusable signal has status 0.
struct EnergyRecord {
    uint64_t size,modified;
    double score;
    uint32_t version,valid;
};
bool ReadEnergy(const Task& t,std::optional<double>& value,unsigned char* promoted=nullptr,bool needK1=false) {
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
        } else if(!g_legacyCache)return false;
    }
    if(!ok){
#endif
    FILE* f=nullptr;
    if(_wfopen_s(&f,(CachePath(t.path)+L".energy").c_str(),L"rb") || !f)return false;
    ok=fread(&rec,sizeof rec,1,f)==1 && fgetc(f)==EOF;
    fclose(f);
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
    if(fromLegacy)g_metadataDb.writeEnergy(id,{rec.size,rec.modified},rec.score,rec.version,rec.valid,true);
#endif
    if(rec.valid)value=rec.score;
    if(needK1 && rec.valid &&
       ((!direct && rec.score<wavecue::lamps::HighLimit) ||
        (legacy && wavecue::lamps::highCandidate(rec.score))))return false;
    if(promoted && rec.valid)*promoted=static_cast<unsigned char>(rec.valid-1);
    return true;
}
void SaveEnergy(const Task& t,const std::optional<double>& value,unsigned char promoted=0) {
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
        if(g_metadataDb.writeEnergy(wavecue::path_hash(t.path),{rec.size,rec.modified},rec.score,rec.version,rec.valid))
            ++g_energyRevision;
        return;
    }
#endif
    auto dest=CachePath(t.path)+L".energy",tmp=dest+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILE* f=nullptr;
    if(_wfopen_s(&f,tmp.c_str(),L"wb")||!f)return;
    bool ok=fwrite(&rec,sizeof rec,1,f)==1;
    if(fclose(f)!=0 || !ok || !MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp.c_str());
    else ++g_energyRevision;
}
