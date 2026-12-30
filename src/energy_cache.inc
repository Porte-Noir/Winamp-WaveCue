// Independent of RMS and .meta. A completed but unusable signal has status 0.
struct EnergyRecord {
    uint64_t size,modified;
    double score;
    uint32_t version,valid;
};
bool ReadEnergy(const Task& t,std::optional<double>& value,bool* promoted=nullptr,bool needK1=false) {
    if(promoted)*promoted=false;
    value.reset();
    FILE* f=nullptr;
    if(_wfopen_s(&f,(CachePath(t.path)+L".energy").c_str(),L"rb") || !f)return false;
    EnergyRecord rec{};
    bool ok=fread(&rec,sizeof rec,1,f)==1 && fgetc(f)==EOF;
    fclose(f);
    // Keep the unchanged V3 score and every previous positive promotion.
    // Only an old negative Chill candidate needs the new density check.
    const bool legacy=rec.version==0x57450301;
    const bool firstK1=rec.version==0x57450401;
    const bool chillDensity=rec.version==0x57450402;
    if(!ok || (!legacy && !firstK1 && !chillDensity) ||
       rec.valid>(legacy?1u:2u) || rec.size!=t.stamp.size ||
       rec.modified!=t.stamp.modified || !std::isfinite(rec.score))return false;
    if(rec.valid)value=rec.score;
    if(needK1 && rec.valid &&
       ((legacy && wavecue::lamps::candidate(rec.score)) ||
        (firstK1 && rec.valid==1 && wavecue::lamps::chillCandidate(rec.score))))return false;
    if(promoted)*promoted=rec.valid==2;
    return true;
}
void SaveEnergy(const Task& t,const std::optional<double>& value,bool promoted=false) {
    FileStamp current{};
    if(!ReadFileStamp(t.path,current)||current.size!=t.stamp.size||
       current.modified!=t.stamp.modified)return;
    const bool testedChill=value && wavecue::lamps::chillCandidate(*value);
    const bool testedHigh=value && wavecue::lamps::highCandidate(*value);
    EnergyRecord rec{current.size,current.modified,value.value_or(0.),
                     testedChill?0x57450402u:testedHigh?0x57450401u:0x57450301u,
                     (testedChill||testedHigh)&&promoted?2u:value?1u:0u};
    auto dest=CachePath(t.path)+L".energy",tmp=dest+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILE* f=nullptr;
    if(_wfopen_s(&f,tmp.c_str(),L"wb")||!f)return;
    bool ok=fwrite(&rec,sizeof rec,1,f)==1;
    if(fclose(f)!=0 || !ok || !MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp.c_str());
    else ++g_energyRevision;
}
