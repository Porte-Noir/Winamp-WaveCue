#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#undef INITGUID
#include <wrl/client.h>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <chrono>
#include <atomic>
#include <cstring>
#include <vector>
#include <cstdio>
#include "../src/preview_audio.hpp"
#include "../src/mp3_reader.hpp"
#define DR_FLAC_IMPLEMENTATION
#include "../src/dr_flac.h"
#include "../src/stb_vorbis.c"
#include "../src/preview_engine.inc"
#define VERIFY(x) do {if(!(x)){std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x);return 1;}}while(false)
int main(){
    audition::Apartment apt;
    VERIFY(SUCCEEDED(apt.hr));
    VERIFY(SUCCEEDED(MFStartup(MF_VERSION,MFSTARTUP_LITE)));
    // A deterministic one-second WAV. No audio hardware is required.
    char header[]="RIFF\xAC\x58\x01\x00" "WAVEfmt \x10\0\0\0\x01\0\x01\0"
                  "\x44\xAC\0\0\x88\x58\x01\0\x02\0\x10\0" "data\x88\x58\x01\0";
    static_assert(sizeof(header)==45);
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetFullPathNameW(L"preview-test.wav",MAX_PATH,path,nullptr);
    VERIFY(length>0 && length<MAX_PATH);
    FILE* f=nullptr;
    const auto fileError=_wfopen_s(&f,path,L"wb");
    VERIFY(!fileError && f);
    fwrite(header,1,44,f);
    for(int i=0;i<44100;++i){int16_t v=i<22050?1000:2000;fwrite(&v,2,1,f);}
    fclose(f);
    {
        audition::Decoder decoder;
        VERIFY(decoder.open(path,600));
        VERIFY(decoder.channels==1 && decoder.rate==44100);
        std::vector<int16_t> pcm;
        size_t frames=0;
        for(int i=0;i<200 && !decoder.ended;++i) {
            VERIFY(decoder.read(pcm));
            for(auto v:pcm) VERIFY(v==2000);
            frames+=pcm.size();
        }
        VERIFY(decoder.ended && frames>=17638 && frames<=17642);
        audition::Output out;
        const bool openedEmpty=out.open(L"",44100,1);
        VERIFY(!openedEmpty);
        const bool openedInvalid=out.open(L"WaveCue-invalid-endpoint",44100,1);
        VERIFY(!openedInvalid);
        audition::Player player;
        for(int i=0;i<15;++i) player.start(path,L"WaveCue-invalid-endpoint",i*10);
        for(int i=0;i<500 && player.status==audition::Result::Playing;++i) Sleep(10);
        const auto state=player.status.load();
        player.stop();player.shutdown();
        VERIFY(state==audition::Result::OutputError);
        VERIFY(player.status==audition::Result::Idle && player.positionMs==-1);
    }
    {
        // Catalogue opens the same file at 3/7 instead of a waveform cursor.
        audition::Decoder decoder;
        VERIFY(decoder.open(path,0,true));
        VERIFY(decoder.startMs==428);
        std::vector<int16_t> pcm;
        size_t frames=0,early=0,late=0;
        for(int i=0;i<200 && !decoder.ended;++i){
            VERIFY(decoder.read(pcm));
            for(auto v:pcm){
                VERIFY(v==1000 || v==2000);
                if(v==1000){VERIFY(late==0);++early;}
                else ++late;
            }
            frames+=pcm.size();
        }
        VERIFY(decoder.ended && early>0 && late>0 && frames>=25220 && frames<=25230);
        // Catalogue and waveform requests share one serial and one worker.
        audition::Player player;
        player.start(path,L"WaveCue-invalid-endpoint",0,true);
        VERIFY(player.requestedMs==-1);
        player.start(path,L"WaveCue-invalid-endpoint",600);
        VERIFY(player.requestedMs==600);
        player.start(path,L"WaveCue-invalid-endpoint",0,true);
        for(int i=0;i<500 && player.status==audition::Result::Playing;++i)Sleep(10);
        VERIFY(player.status==audition::Result::OutputError);
        player.stop();player.shutdown();
        VERIFY(player.status==audition::Result::Idle && player.positionMs==-1);
    }
    DeleteFileW(path);
    // Synthetic silent MPEG-1 Layer III frames, no copyrighted audio.
    // Exercise the fallback explicitly even on Windows versions which accept
    // the original ID3v2.3 UTF-8 marker on their first attempt.
    {
        const unsigned char tag[]={'I','D','3',3,0,0,0,0,0,14,'T','I','T','2',0,0,0,4,0,0,3,'A','B','C'};
        auto offsets=wavecue::mp3::markers(tag,sizeof tag);
        VERIFY(offsets.size()==1 && offsets[0]==20);
        std::vector<unsigned char> v(tag,tag+sizeof tag);
        v[3]=4;VERIFY(wavecue::mp3::markers(v.data(),v.size()).empty());
        v[3]=3;v[21]=0xc3;v[22]=0xa9;
        VERIFY(wavecue::mp3::markers(v.data(),v.size()).empty());
        v[21]='A';v[22]='B';v[17]=9;
        VERIFY(wavecue::mp3::markers(v.data(),v.size()).empty());
        v[17]=4;v[5]=128;VERIFY(wavecue::mp3::markers(v.data(),v.size()).empty());
        const DWORD len=GetFullPathNameW(L"wc-id3-test.mp3",MAX_PATH,path,nullptr);
        VERIFY(len>0 && len<MAX_PATH);
        FILE* mp=nullptr;
        const auto writeStatus=_wfopen_s(&mp,path,L"wb");VERIFY(!writeStatus && mp);
        VERIFY(fwrite(tag,1,sizeof tag,mp)==sizeof tag);
        unsigned char silence[417]={0xff,0xfb,0x90,0};
        for(int i=0;i<80;++i)VERIFY(fwrite(silence,1,sizeof silence,mp)==sizeof silence);
        VERIFY(fclose(mp)==0);
        {
            Microsoft::WRL::ComPtr<wavecue::mp3::View> view;
            view.Attach(new wavecue::mp3::View());
            VERIFY(view.Get()->init(path));
            LARGE_INTEGER pos{};pos.QuadPart=19;
            for(int pass=0;pass<2;++pass){
                VERIFY(SUCCEEDED(view.Get()->Seek(pos,STREAM_SEEK_SET,nullptr)));
                unsigned char chunk[7]{};ULONG got=0;
                VERIFY(view.Get()->Read(chunk,sizeof chunk,&got)==S_OK);
                VERIFY(got==7 && chunk[1]==0 && chunk[2]=='A' && chunk[5]==0xff && chunk[6]==0xfb);
            }
            Microsoft::WRL::ComPtr<IMFSourceReader> reader;
            const HRESULT hr=wavecue::mp3::retry(path,reader.GetAddressOf());
            if(FAILED(hr))std::fprintf(stderr,"MP3 stream open failed: %08lx\n",static_cast<unsigned long>(hr));
            VERIFY(SUCCEEDED(hr));
            const DWORD audio=MF_SOURCE_READER_FIRST_AUDIO_STREAM;
            Microsoft::WRL::ComPtr<IMFMediaType> type;
            VERIFY(SUCCEEDED(MFCreateMediaType(type.GetAddressOf())));
            VERIFY(SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio)));
            VERIFY(SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM)));
            VERIFY(SUCCEEDED(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16)));
            VERIFY(SUCCEEDED(reader->SetCurrentMediaType(audio,nullptr,type.Get())));
            bool decoded=false;
            for(int i=0;i<20 && !decoded;++i){
                Microsoft::WRL::ComPtr<IMFSample> sample;
                DWORD flags=0;
                VERIFY(SUCCEEDED(reader->ReadSample(audio,0,nullptr,&flags,nullptr,sample.GetAddressOf())));
                DWORD bytes=0;
                decoded=sample && SUCCEEDED(sample->GetTotalLength(&bytes)) && bytes>0;
            }
            VERIFY(decoded);
        }
        const auto readStatus=_wfopen_s(&mp,path,L"rb");VERIFY(!readStatus && mp);
        unsigned char original[sizeof tag]{};
        VERIFY(fread(original,1,sizeof original,mp)==sizeof original);
        VERIFY(!memcmp(tag,original,sizeof tag));fclose(mp);DeleteFileW(path);
    }
    MFShutdown();
    return 0;
}
