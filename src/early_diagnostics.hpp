#pragma once
#include <string>

namespace wavecue {
// UI-only snapshot. See docs/EARLY_CUE_IN.md before changing the audio hooks.
enum class CueOutputSelection { Unknown, Other, DirectSound };
struct CueDiagnostic {
    bool enabled, master;
    CueOutputSelection selection;
    int outputAbi; // Captured on successful installation, zero otherwise.
    bool waiting;
    unsigned attached, total;

    bool ready() const {
        return enabled && master && selection==CueOutputSelection::DirectSound && outputAbi!=0;
    }
    std::wstring output() const {
        if(!enabled) return L"Disabled in General";
        if(selection==CueOutputSelection::Unknown) return L"Waiting for Winamp";
        if(selection==CueOutputSelection::Other) return L"Not selected";
        if(!outputAbi) return waiting ? L"Waiting for output" : L"Unavailable";
        std::wstring result=L"v"+std::to_wstring(outputAbi);
        if(!master) return result+L" / WaveCue Auto off";
        return result+(attached ? L" / Active" : L" / No decoder attached");
    }
    std::wstring summary() const {
        if(!ready()) return L"DirectSound: "+output();
        return L"DirectSound v"+std::to_wstring(outputAbi)+L"   |   "+
            std::to_wstring(attached)+L"/"+std::to_wstring(total)+L" decoders attached";
    }
    const wchar_t* decoder(bool installed, bool loaded) const {
        if(!enabled) return L"Disabled";
        if(!loaded) return L"Not loaded";
        if(!ready()) return L"Inactive";
        return installed ? L"Attached" : L"Not attached";
    }
};
}
