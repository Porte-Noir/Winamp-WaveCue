// Persistent file formats, cue settings and waveform/metadata cache.
// Included inside the plugin namespace; unknown cue keys are ignored by older builds.
bool ReadFileStamp(const std::wstring& path, FileStamp& out) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return false;
    if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    out.size = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    out.modified = (static_cast<uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32)
                 | d.ftLastWriteTime.dwLowDateTime;
    return true;
}

std::wstring HexHash(const std::wstring& path) {
    wchar_t buf[32]{};
    swprintf_s(buf, 32, L"%016llx", wavecue::path_hash(path));
    return buf;
}

std::wstring CuePath(const std::wstring& path) {
    return g_dataDir + L"\\cues_" + HexHash(path) + L".txt";
}
std::wstring CachePath(const std::wstring& path) {
    return g_cacheDir + L"\\" + HexHash(path) + L".wfc";
}

Cues LoadCues(const std::wstring& path) {
    Cues result;
    if (path.empty()) return result;
    FILE* f = nullptr;
    if (_wfopen_s(&f, CuePath(path).c_str(), L"rb") != 0 || !f) return result;
    char line[128]{};
    while (fgets(line, sizeof line, f)) {
        long long ms = -1;
        if (sscanf_s(line, "S=%lld", &ms) == 1 && ms >= 0) result.start_ms = ms;
        else if (sscanf_s(line, "E=%lld", &ms) == 1 && ms >= 0) result.end_ms = ms;
        else if (sscanf_s(line, "A=%lld", &ms) == 1) result.auto_apply = (ms == 1);
        else if (sscanf_s(line, "LINK_IN=%lld", &ms) == 1 && ms >= 0 && ms<=INT32_MAX) result.link_in=ms;
        else if (sscanf_s(line, "LINK_OUT=%lld", &ms) == 1 && ms >= 0 && ms<=INT32_MAX) result.link_out=ms;
        else if (sscanf_s(line, "LINK_AUTO=%lld", &ms) == 1) result.auto_loop=(ms==1);
        else if (sscanf_s(line, "C=%lld", &ms) == 1 && ms >= 0 && result.marks.size() < 10000)
            result.marks.push_back(ms);
    }
    fclose(f);
    wavecue::tidy(result);
    return result;
}

void SaveCues(const std::wstring& path, const Cues& c) {
    if (path.empty()) return;
    const std::wstring dest = CuePath(path), temp = dest + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, temp.c_str(), L"wb") != 0 || !f) return;
    fputs("# WaveCue v1\n", f);
    if (c.start_ms >= 0) fprintf(f, "S=%lld\n", static_cast<long long>(c.start_ms));
    if (c.end_ms >= 0) fprintf(f, "E=%lld\n", static_cast<long long>(c.end_ms));
    fprintf(f, "A=%d\n", c.auto_apply ? 1 : 0);
    if(c.link_in>=0) fprintf(f,"LINK_IN=%lld\n",static_cast<long long>(c.link_in));
    if(c.link_out>=0) fprintf(f,"LINK_OUT=%lld\n",static_cast<long long>(c.link_out));
    fprintf(f,"LINK_AUTO=%d\n",c.auto_loop?1:0);
    for (auto ms : c.marks) fprintf(f, "C=%lld\n", static_cast<long long>(ms));
    if (fclose(f) == 0) {
        if (!MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            DeleteFileW(temp.c_str());
    } else DeleteFileW(temp.c_str());
}

void LoadMasterAuto() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\master_auto.txt").c_str(), L"rb") != 0 || !f) return;
    int enabled = 1;
    if (fscanf_s(f, "%d", &enabled) == 1)
        g_masterAuto = enabled != 0;
    fclose(f);
}

void SaveMasterAuto() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\master_auto.txt").c_str(), L"wb") != 0 || !f) return;
    fprintf(f, "%d\n", g_masterAuto ? 1 : 0);
    fclose(f);
}

void LoadStreamDelay() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\stream_delay.txt").c_str(), L"rb") != 0 || !f) return;
    int enabled = 0, seconds = 10;
    if (fscanf_s(f, "%d %d", &enabled, &seconds) == 2) {
        g_streamDelayEnabled = enabled != 0;
        g_streamDelaySeconds = std::clamp(seconds, 0, 60);
    }
    fclose(f);
}

void SaveStreamDelay() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\stream_delay.txt").c_str(), L"wb") != 0 || !f) return;
    fprintf(f, "%d %d\n", g_streamDelayEnabled ? 1 : 0, g_streamDelaySeconds);
    fclose(f);
}

#pragma pack(push,1)
struct CacheHeader {
    uint32_t magic;       // WCUE
    uint32_t version;
    uint64_t file_size;
    uint64_t last_write;
    uint64_t duration_ms;
    uint32_t interval_ms;
    uint32_t peak_count;
    int32_t reserved; // legacy field; Key/BPM now live exclusively in .meta
};
#pragma pack(pop)
static_assert(sizeof(CacheHeader) == 44, "Cache header must be stable");
constexpr uint32_t CACHE_MAGIC = 0x45554357u;
constexpr uint32_t RMS_CACHE_VERSION = 5; // BPM enabled, re-analyze constructor-only diagnostic caches

// Keep each track's original/alternative tempo preference independent from analysis.
#define WAVECUE_SQLITE_CACHE 1
#include "energy_cache.inc"
#undef WAVECUE_SQLITE_CACHE
std::wstring BpmChoicePath(const std::wstring& path) { return CachePath(path) + L".fast"; }
bool ReadBpmChoice(const std::wstring& path) {
    if(path.empty())return false;
    const bool db=g_metadataDb.ready();
    const auto id=wavecue::path_hash(path);
    if(db){
        const auto row=g_metadataDb.read(id);
        if(row.hasTempo)return row.alternate;
        if(!g_legacyCache)return false;
    }
    FILE* f = nullptr;
    if (path.empty() || _wfopen_s(&f, BpmChoicePath(path).c_str(), L"rb") != 0 || !f)
        return false;
    const int c = fgetc(f);
    fclose(f);
    if(db && (c=='0' || c=='1'))g_metadataDb.writeTempo(id,c=='1',true);
    return c == '1';
}
void WriteBpmChoice(const std::wstring& path, bool alternative) {
    if (path.empty()) return;
    if(g_metadataDb.ready()){
        g_metadataDb.writeTempo(wavecue::path_hash(path),alternative);
        return;
    }
    const std::wstring dest = BpmChoicePath(path);
    const std::wstring temp = dest + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, temp.c_str(), L"wb") != 0 || !f) return;
    bool ok = fputc(alternative ? '1' : '0', f) != EOF;
    if (fclose(f) != 0) ok = false;
    if (!ok || !MoveFileExW(temp.c_str(), dest.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        DeleteFileW(temp.c_str());
}
// One independent metadata cache for Key and BPM; the waveform .wfc format
// remains a separate visualization artifact. Old .key/.bpm data are ignored:
// users can rebuild metadata through Index Folder.
std::wstring MetadataPath(const std::wstring& path) {
    return CachePath(path)+L".meta";
}
bool ValidTrackMetadata(int key, int bpm) {
    return key >= -2 && key < 24 &&
           (bpm == -2 || bpm == -1 || (bpm >= 80 && bpm <= 160));
}
bool ReadTrackMetadata(const Task& task,int& key,int& bpm) {
    key=-2;
    bpm=-2;
    const bool db=g_metadataDb.ready();
    const auto id=wavecue::path_hash(task.path);
    if(db){
        const auto row=g_metadataDb.read(id);
        if(row.hasMeta){
            if(row.meta.size!=task.stamp.size || row.meta.modified!=task.stamp.modified ||
               !ValidTrackMetadata(row.key,row.bpm))return false;
            key=row.key;bpm=row.bpm;return true;
        }
        if(!g_legacyCache)return false;
    }
    FILE* f=nullptr;
    if(_wfopen_s(&f,MetadataPath(task.path).c_str(),L"rb")!=0 || !f)
        return false;
    int version=0,k=-2,b=-2;
    unsigned long long size=0,modified=0;
    const int got=fscanf_s(f,"%d %llu %llu %d %d",
                            &version,&size,&modified,&k,&b);
    fclose(f);
    if(got!=5 || version!=1 || size!=task.stamp.size ||
       modified!=task.stamp.modified ||
       !ValidTrackMetadata(k,b)) return false;
    key=k;
    bpm=b;
    if(db)g_metadataDb.writeMeta(id,{task.stamp.size,task.stamp.modified},k,b,true);
    return true;
}
int ReadKeyCache(const Task& task) {
    int key=-2,bpm=-2;
    ReadTrackMetadata(task,key,bpm);
    return key;
}
void WriteTrackMetadata(const Task& task,int key,int bpm) {
    if(!ValidTrackMetadata(key,bpm)) return;
    FileStamp stamp{};
    if(!ReadFileStamp(task.path,stamp) || stamp.size!=task.stamp.size ||
       stamp.modified!=task.stamp.modified) return;
    int currentKey=-2,currentBpm=-2;
    ReadTrackMetadata(task,currentKey,currentBpm);
    if(key==-2) key=currentKey;
    if(bpm==-2) bpm=currentBpm;
    if(key==-2 && bpm==-2) return;
    if(key==currentKey && bpm==currentBpm) return;
    if(g_metadataDb.ready()){
        g_metadataDb.writeMeta(wavecue::path_hash(task.path),{stamp.size,stamp.modified},key,bpm);
        return;
    }
    const auto target=MetadataPath(task.path),temporary=target+L".tmp";
    FILE* f=nullptr;
    if(_wfopen_s(&f,temporary.c_str(),L"wb")!=0 || !f) return;
    bool ok=fprintf(f,"1 %llu %llu %d %d\n",
                    (unsigned long long)stamp.size,
                    (unsigned long long)stamp.modified,key,bpm)>0;
    if(fclose(f)!=0) ok=false;
    if(!ok || !MoveFileExW(temporary.c_str(),target.c_str(),
            MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        DeleteFileW(temporary.c_str());
}


// Only a verified header is needed for the playlist clock; never load the
// peak/RMS arrays or start a waveform-analysis job.
int64_t ReadCachedDuration(const std::wstring& path, const FileStamp& stamp) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, CachePath(path).c_str(), L"rb") != 0 || !f) return -1;
    CacheHeader hdr{};
    const bool ok = fread(&hdr, sizeof hdr, 1, f) == 1 &&
        hdr.magic == CACHE_MAGIC && hdr.version == RMS_CACHE_VERSION &&
        hdr.file_size == stamp.size && hdr.last_write == stamp.modified &&
        hdr.interval_ms == 50 && hdr.peak_count > 0 && hdr.peak_count <= 1000000 &&
        hdr.duration_ms > 0 && hdr.duration_ms <= 31ULL * 24 * 60 * 60 * 1000;
    fclose(f);
    return ok ? static_cast<int64_t>(hdr.duration_ms) : -1;
}

std::shared_ptr<WaveData> LoadCache(const Task& task) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, CachePath(task.path).c_str(), L"rb") != 0 || !f) return {};
    CacheHeader hdr{};
    if (fread(&hdr, sizeof hdr, 1, f) != 1 || hdr.magic != CACHE_MAGIC ||
        hdr.version != RMS_CACHE_VERSION || hdr.file_size != task.stamp.size ||
        hdr.last_write != task.stamp.modified || hdr.interval_ms != 50 ||
        hdr.peak_count == 0 || hdr.peak_count > 1000000 || hdr.duration_ms == 0) {
        fclose(f);
        return {};
    }
    auto wave = std::make_shared<WaveData>();
    wave->duration_ms = hdr.duration_ms;
    int metadataKey=-2,metadataBpm=-2;
    ReadTrackMetadata(task,metadataKey,metadataBpm);
    wave->bpm=metadataBpm;
    wave->energyDone=ReadEnergy(task,wave->energyScore,&wave->k1,task.doEnergy,&wave->variant);
    wave->harmonicKey=metadataKey;
    wave->bpmDouble = ReadBpmChoice(task.path);
    wave->peaks.resize(hdr.peak_count);
    if (fread(wave->peaks.data(), sizeof(uint16_t), hdr.peak_count, f) != hdr.peak_count) {
        fclose(f);
        return {};
    }
    wave->rms.resize(hdr.peak_count);
    if (fread(wave->rms.data(), sizeof(uint16_t), hdr.peak_count, f) != hdr.peak_count) {
        fclose(f);
        return {};
    }
    fclose(f);
    SetRmsDisplayGain(*wave);
    wave->fromCache = true;
    return wave;
}

void SaveCache(const Task& task, const WaveData& wave) {
    if (wave.peaks.empty() || wave.peaks.size() > 1000000 ||
        wave.rms.size() != wave.peaks.size()) return;
    FileStamp current{};
    if (!ReadFileStamp(task.path, current) || current.size != task.stamp.size ||
        current.modified != task.stamp.modified) return;
    std::wstring dest = CachePath(task.path), temp = dest + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, temp.c_str(), L"wb") != 0 || !f) return;
    CacheHeader hdr{CACHE_MAGIC, RMS_CACHE_VERSION, current.size, current.modified,
                    wave.duration_ms, 50, static_cast<uint32_t>(wave.peaks.size()), -2};
    bool ok = fwrite(&hdr, sizeof hdr, 1, f) == 1 &&
        fwrite(wave.peaks.data(), sizeof(uint16_t), wave.peaks.size(), f) == wave.peaks.size() &&
        fwrite(wave.rms.data(), sizeof(uint16_t), wave.rms.size(), f) == wave.rms.size();
    if (fclose(f) != 0) ok = false;
    if (!ok || !MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        DeleteFileW(temp.c_str());
    else WriteTrackMetadata(task,wave.harmonicKey,wave.bpm);
}
