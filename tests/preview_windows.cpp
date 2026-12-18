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
    DeleteFileW(path);
    MFShutdown();
    return 0;
}
