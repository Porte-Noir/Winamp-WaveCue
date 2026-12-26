// Independent of RMS and .meta. A completed but unusable signal has status 0.
struct EnergyRecord {
    uint64_t size,modified;
    double score;
    uint32_t version,valid;
};
bool ReadEnergy(const Task& t,std::optional<double>& value) {
    value.reset();
    FILE* f=nullptr;
    if(_wfopen_s(&f,(CachePath(t.path)+L".energy").c_str(),L"rb") || !f)return false;
    EnergyRecord rec{};
    bool ok=fread(&rec,sizeof rec,1,f)==1 && fgetc(f)==EOF;
    fclose(f);
    if(!ok || rec.version!=0x57450301 || rec.valid>1 || rec.size!=t.stamp.size ||
       rec.modified!=t.stamp.modified || !std::isfinite(rec.score))return false;
    if(rec.valid)value=rec.score;
    return true;
}
void SaveEnergy(const Task& t,const std::optional<double>& value) {
    FileStamp current{};
    if(!ReadFileStamp(t.path,current)||current.size!=t.stamp.size||
       current.modified!=t.stamp.modified)return;
    EnergyRecord rec{current.size,current.modified,value.value_or(0.),0x57450301,value?1u:0u};
    auto dest=CachePath(t.path)+L".energy",tmp=dest+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILE* f=nullptr;
    if(_wfopen_s(&f,tmp.c_str(),L"wb")||!f)return;
    bool ok=fwrite(&rec,sizeof rec,1,f)==1;
    if(fclose(f)!=0 || !ok || !MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp.c_str());
    else ++g_energyRevision;
}
