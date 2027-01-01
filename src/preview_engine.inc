// Included after the Win32, Media Foundation, FLAC and Vorbis headers.
// The preview worker owns every decoder and audio interface it creates.
namespace audition {
using Microsoft::WRL::ComPtr;
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){ if(SUCCEEDED(hr)) CoUninitialize(); }
};
struct Endpoint { std::wstring id,name; };
std::vector<Endpoint> devices() {
    Apartment apartment;
    std::vector<Endpoint> result;
    ComPtr<IMMDeviceEnumerator> manager;
    ComPtr<IMMDeviceCollection> list;
    UINT count=0;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(manager.GetAddressOf()))) ||
       FAILED(manager->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&list)) ||
       FAILED(list->GetCount(&count))) return result;
    for(UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> props;
        LPWSTR raw=nullptr;
        if(FAILED(list->Item(i,&device)) || FAILED(device->GetId(&raw))) continue;
        std::wstring id(raw); CoTaskMemFree(raw);
        std::wstring name=id;
        PROPVARIANT value{};
        if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&props)) &&
           SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&value)) &&
           value.vt==VT_LPWSTR && value.pwszVal) name=value.pwszVal;
        PropVariantClear(&value);
        result.push_back({id,name});
    }
    return result;
}
struct Decoder {
    drflac* flac=nullptr;
    stb_vorbis* ogg=nullptr;
    ComPtr<IMFSourceReader> reader;
    UINT32 rate=0,channels=0;
    int64_t target=0,startMs=0;
    bool seeking=false,ended=false;
    ~Decoder(){
        if(flac) drflac_close(flac);
        if(ogg) stb_vorbis_close(ogg);
    }
    bool valid() const {return rate>=8000 && rate<=192000 && (channels==1 || channels==2);}
    bool open(const std::wstring& path,int64_t ms,bool catalogue=false) {
        if(ms<0) return false;
        startMs=ms;
        const auto fromFrames=[&](uint64_t frames){
            if(!catalogue)return true;
            if(!frames || !rate)return false;
            const uint64_t duration=(frames/rate)*1000+(frames%rate)*1000/rate;
            if(!duration)return false;
            startMs=ms=static_cast<int64_t>(wavecue::preview::catalogue_offset(duration));
            return true;
        };
        const auto dot=path.find_last_of(L'.');
        const wchar_t* ext=dot==std::wstring::npos?L"":path.c_str()+dot;
        if(!_wcsicmp(ext,L".flac")) {
            flac=drflac_open_file_w(path.c_str(),nullptr);
            if(!flac) return false;
            rate=flac->sampleRate;channels=flac->channels;
            return valid() && fromFrames(flac->totalPCMFrameCount) &&
                (!ms || drflac_seek_to_pcm_frame(flac,uint64_t(ms)*rate/1000));
        }
        if(!_wcsicmp(ext,L".ogg") || !_wcsicmp(ext,L".oga")) {
            FILE* file=nullptr;
            if(_wfopen_s(&file,path.c_str(),L"rb")!=0 || !file) return false;
            int error=0;
            ogg=stb_vorbis_open_file(file,1,&error,nullptr);
            if(!ogg) return false;
            const auto info=stb_vorbis_get_info(ogg);
            rate=info.sample_rate;channels=info.channels;
            if(!valid() || (catalogue && !fromFrames(stb_vorbis_stream_length_in_samples(ogg))))return false;
            const uint64_t frame=uint64_t(ms)*rate/1000;
            return frame<=UINT32_MAX && (!ms || stb_vorbis_seek(ogg,static_cast<unsigned>(frame)));
        }
        ComPtr<IMFMediaType> desired,actual;
        const DWORD stream=MF_SOURCE_READER_FIRST_AUDIO_STREAM;
        UINT32 bits=0;
        if(FAILED(wavecue::mp3::open(path,reader.ReleaseAndGetAddressOf())) ||
           FAILED(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE)) ||
           FAILED(reader->SetStreamSelection(stream,TRUE)) ||
           FAILED(MFCreateMediaType(&desired)) ||
           FAILED(desired->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio)) ||
           FAILED(desired->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM)) ||
           FAILED(desired->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16)) ||
           FAILED(reader->SetCurrentMediaType(stream,nullptr,desired.Get())) ||
           FAILED(reader->GetCurrentMediaType(stream,&actual)) ||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,&rate)) ||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS,&channels)) ||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,&bits)) || bits!=16 || !valid()) return false;
        if(catalogue) {
            PROPVARIANT length{};
            uint64_t duration=0;
            if(SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,MF_PD_DURATION,&length))){
                if(length.vt==VT_UI8)duration=length.uhVal.QuadPart/10000;
                else if(length.vt==VT_I8 && length.hVal.QuadPart>0)duration=uint64_t(length.hVal.QuadPart)/10000;
            }
            PropVariantClear(&length);
            if(!duration)return false;
            startMs=ms=static_cast<int64_t>(wavecue::preview::catalogue_offset(duration));
        }
        if(ms) {
            PROPVARIANT at{}; at.vt=VT_I8;at.hVal.QuadPart=ms*10000;
            if(FAILED(reader->SetCurrentPosition(GUID_NULL,at))) return false;
            target=ms;seeking=true;
        }
        return true;
    }
    // Empty packets may occur while seeking. 'ended' identifies actual EOF.
    bool read(std::vector<int16_t>& pcm) {
        pcm.clear();
        if(ended) return true;
        if(flac || ogg) {
            pcm.resize(2048*channels);
            const size_t frames=flac?static_cast<size_t>(drflac_read_pcm_frames_s16(flac,2048,pcm.data())):
                static_cast<size_t>(stb_vorbis_get_samples_short_interleaved(ogg,channels,pcm.data(),int(pcm.size())));
            pcm.resize(frames*channels);ended=!frames;return true;
        }
        DWORD flags=0;LONGLONG timestamp=0;
        ComPtr<IMFSample> sample;
        if(FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,nullptr,&flags,&timestamp,&sample)) ||
           (flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))) return false;
        ended=(flags&MF_SOURCE_READERF_ENDOFSTREAM)!=0;
        if(!sample) return true;
        ComPtr<IMFMediaBuffer> buffer;
        DWORD bytes=0;
        if(FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->GetCurrentLength(&bytes)) ||
           bytes%(2*channels) || bytes>16*1024*1024) return false;
        const uint64_t skip=seeking?wavecue::preview::skip_frames(target,timestamp,rate):0;
        if(skip>=bytes/(2*channels)) return true;
        seeking=false;
        pcm.resize(bytes/2-size_t(skip)*channels);
        BYTE* data=nullptr;
        if(FAILED(buffer->Lock(&data,nullptr,nullptr))) return false;
        std::memcpy(pcm.data(),data+size_t(skip)*channels*2,pcm.size()*2);
        buffer->Unlock();
        return true;
    }
};
struct Output {
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    UINT32 capacity=0;
    bool started=false;
    ~Output(){if(started) client->Stop();}
    bool active() const {
        DWORD state=0;
        return device && SUCCEEDED(device->GetState(&state)) && state==DEVICE_STATE_ACTIVE;
    }
    bool open(const std::wstring& id,UINT32 rate,UINT32 channels) {
        // Resolve only the explicitly chosen endpoint. Never follow the default.
        if(id.empty()) return false;
        ComPtr<IMMDeviceEnumerator> manager;
        ComPtr<IMMEndpoint> endpoint;
        EDataFlow flow=eAll;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(manager.GetAddressOf()))) || FAILED(manager->GetDevice(id.c_str(),&device)) ||
            !active() || FAILED(device.As(&endpoint)) || FAILED(endpoint->GetDataFlow(&flow)) || flow!=eRender ||
            FAILED(device->Activate(__uuidof(IAudioClient),CLSCTX_INPROC_SERVER,nullptr,
                reinterpret_cast<void**>(client.GetAddressOf())))) return false;
        WAVEFORMATEX pcm{};
        pcm.wFormatTag=WAVE_FORMAT_PCM;pcm.nChannels=WORD(channels);pcm.nSamplesPerSec=rate;
        pcm.wBitsPerSample=16;pcm.nBlockAlign=WORD(channels*2);pcm.nAvgBytesPerSec=rate*pcm.nBlockAlign;
        return SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,0x80000000u, // AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM (Win7)
                         800000,0,&pcm,nullptr)) &&
               SUCCEEDED(client->GetBufferSize(&capacity)) && capacity &&
               SUCCEEDED(client->GetService(IID_PPV_ARGS(render.GetAddressOf())));
    }
};
enum class Result { Idle, Playing, Finished, FileError, OutputError };
struct Request {std::wstring path,endpoint;int64_t ms=0;uint64_t serial=0;bool catalogue=false;};
class Player {
    std::mutex lock;
    std::condition_variable changed;
    std::thread worker;
    Request pending;
    std::atomic<uint64_t> serial{0};
    bool closing=false;
    Result play(const Request& job) {
        Decoder decoder;
        if(!decoder.open(job.path,job.ms,job.catalogue)) return Result::FileError;
        if(job.serial!=serial.load()) return Result::Idle;
        Output out;
        if(!out.open(job.endpoint,decoder.rate,decoder.channels)) return Result::OutputError;
        std::vector<int16_t> pcm;
        size_t cursor=0;
        uint64_t written=0;
        DWORD checked=GetTickCount();
        while(job.serial==serial.load()) {
            UINT32 queued=0;
            if(FAILED(out.client->GetCurrentPadding(&queued)) || queued>out.capacity) return Result::OutputError;
            if(GetTickCount()-checked>=250) {
                if(!out.active()) return Result::OutputError;
                checked=GetTickCount();
            }
            if(out.started) {
                std::lock_guard<std::mutex> guard(lock);
                if(job.serial!=serial.load()) break;
                positionMs.store(wavecue::preview::position(decoder.startMs,written,queued,decoder.rate));
            }
            if(cursor==pcm.size() && !decoder.ended) {
                if(!decoder.read(pcm)) return Result::FileError;
                cursor=0;
                if(pcm.empty()) continue;
            }
            if(cursor==pcm.size() && !queued) return Result::Finished;
            const UINT32 frames=std::min<UINT32>(out.capacity-queued,UINT32((pcm.size()-cursor)/decoder.channels));
            if(!frames) {
                std::unique_lock<std::mutex> guard(lock);
                changed.wait_for(guard,std::chrono::milliseconds(6),[&]{return job.serial!=serial.load();});
                continue;
            }
            if(job.serial!=serial.load()) break;
            BYTE* bytes=nullptr;
            if(FAILED(out.render->GetBuffer(frames,&bytes))) return Result::OutputError;
            auto* dest=reinterpret_cast<int16_t*>(bytes);
            const int gain=volume.load();
            for(UINT32 i=0;i<frames*decoder.channels;++i)
                dest[i]=wavecue::preview::scale(pcm[cursor++],gain);
            if(FAILED(out.render->ReleaseBuffer(frames,0))) return Result::OutputError;
            written+=frames;
            if(!out.started) {
                if(job.serial!=serial.load()) break;
                if(FAILED(out.client->Start())) return Result::OutputError;
                out.started=true;
            }
        }
        return Result::Idle;
    }
    void run() {
        Apartment apartment;
        const bool ready=SUCCEEDED(apartment.hr) && SUCCEEDED(MFStartup(MF_VERSION,MFSTARTUP_LITE));
        for(;;) {
            std::unique_lock<std::mutex> guard(lock);
            changed.wait(guard,[&]{return closing || !pending.path.empty();});
            if(closing) break;
            Request job=std::move(pending);pending={};
            guard.unlock();
            Result result=Result::FileError;
            try {if(ready) result=play(job);} catch(...) {result=Result::FileError;}
            guard.lock();
            if(job.serial==serial.load()) {positionMs=-1;status=result;}
        }
        if(ready) MFShutdown();
    }
public:
    std::atomic<int> volume{25};
    int64_t requestedMs=-1; // UI thread only, never a cue source
    std::atomic<int64_t> positionMs{-1};
    std::atomic<Result> status{Result::Idle};
    void stop() {
        std::lock_guard<std::mutex> guard(lock);
        ++serial;pending={};requestedMs=-1;positionMs=-1;status=Result::Idle;changed.notify_one();
    }
    void start(const std::wstring& path,const std::wstring& endpoint,int64_t ms,bool catalogue=false) {
        stop();
        if(!wavecue::preview::can_open(path,endpoint)) {status=Result::FileError;return;}
        std::lock_guard<std::mutex> guard(lock);
        if(!worker.joinable()) {
            closing=false;
            try {worker=std::thread(&Player::run,this);} catch(...) {status=Result::FileError;return;}
        }
        pending={path,endpoint,ms,serial.load(),catalogue};requestedMs=catalogue?-1:ms;status=Result::Playing;
        changed.notify_one();
    }
    void shutdown() {
        {std::lock_guard<std::mutex> guard(lock);closing=true;++serial;pending={};changed.notify_one();}
        if(worker.joinable()) worker.join();
    }
};
} // namespace audition
