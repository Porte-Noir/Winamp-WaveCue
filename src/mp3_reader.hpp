#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <mutex>
#include <limits>
namespace wavecue::mp3 {
// ID3v2.3 does not define encoding 03. Only change the marker when the
// entire text payload is ASCII, hence identical in UTF-8 and Latin-1.
inline size_t tagBytes(const unsigned char* h,size_t n){
    if(n<10 || std::memcmp(h,"ID3\x03\x00\x00",6)!=0)return 0;
    size_t length=0;
    for(int i=6;i<10;++i){
        if(h[i]&128)return 0;
        length=length*128+h[i];
    }
    return length && length<=16u*1024*1024 ? length+10 : 0;
}
inline std::vector<size_t> markers(const unsigned char* data,size_t n){
    std::vector<size_t> result;
    if(!n || tagBytes(data,n)!=n)return {};
    for(size_t i=10;i<n;){
        if(!data[i]){
            if(!std::all_of(data+i,data+n,[](unsigned char b){return b==0;}))return {};
            break;
        }
        if(n-i<10)return {};
        for(size_t j=i;j<i+4;++j)
            if(!(data[j]>='A' && data[j]<='Z') && !(data[j]>='0' && data[j]<='9'))return {};
        uint32_t length=0;
        for(size_t j=i+4;j<i+8;++j)length=length*256+data[j];
        if(!length || length>n-i-10)return {};
        const size_t start=i+10,end=start+length;
        if(data[i]=='T' && data[i+9]==0 && data[start]==3 &&
           std::all_of(data+start+1,data+end,[](unsigned char b){return b<128;})){
            if(result.size()>=65536)return {};
            result.push_back(start);
        }
        i=end;
    }
    return result;
}
inline void patch(const std::vector<size_t>& offsets,uint64_t pos,unsigned char* buffer,size_t count){
    if(offsets.empty() || pos>offsets.back())return;
    for(auto it=std::lower_bound(offsets.begin(),offsets.end(),static_cast<size_t>(pos));
        it!=offsets.end() && *it-pos<count;++it)buffer[static_cast<size_t>(*it-pos)]=0;
}
}
#ifdef _WIN32
#include <mferror.h>
namespace wavecue::mp3 {
// A seekable, read-only view. The backing handle cannot write to the MP3.
// Only offsets are retained. Every read, including after a seek, sees the
// same tag bytes, with all MPEG frames and artwork unchanged.
class View final : public IStream {
    LONG refs_=1;
    HANDLE file_=INVALID_HANDLE_VALUE;
    LARGE_INTEGER length_{};
    std::mutex lock_;
    std::vector<size_t> offsets_;
    ~View(){if(file_!=INVALID_HANDLE_VALUE)CloseHandle(file_);}
public:
    bool init(const wchar_t* path){
        file_=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                          OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file_==INVALID_HANDLE_VALUE || !GetFileSizeEx(file_,&length_))return false;
        unsigned char header[10];DWORD got=0;
        if(!ReadFile(file_,header,sizeof header,&got,nullptr) || got!=sizeof header)return false;
        const size_t n=tagBytes(header,got);
        if(!n || length_.QuadPart<=static_cast<LONGLONG>(n))return false;
        std::vector<unsigned char> tag(n);
        std::memcpy(tag.data(),header,10);
        if(!ReadFile(file_,tag.data()+10,static_cast<DWORD>(n-10),&got,nullptr) || got!=n-10)return false;
        offsets_=markers(tag.data(),n);
        return !offsets_.empty() && SetFilePointerEx(file_,LARGE_INTEGER{},nullptr,FILE_BEGIN);
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(iid!=__uuidof(IUnknown) && iid!=__uuidof(ISequentialStream) && iid!=__uuidof(IStream))return E_NOINTERFACE;
        *out=static_cast<IStream*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return InterlockedIncrement(&refs_);}
    ULONG STDMETHODCALLTYPE Release() override {
        const auto left=InterlockedDecrement(&refs_);if(!left)delete this;return left;
    }
    HRESULT STDMETHODCALLTYPE Read(void* data,ULONG size,ULONG* read) override {
        if(read)*read=0;
        if(!size)return S_OK;
        if(!data)return STG_E_INVALIDPOINTER;
        std::lock_guard<std::mutex> guard(lock_);
        LARGE_INTEGER pos{};DWORD got=0;
        if(!SetFilePointerEx(file_,LARGE_INTEGER{},&pos,FILE_CURRENT) ||
           !ReadFile(file_,data,size,&got,nullptr))return HRESULT_FROM_WIN32(GetLastError());
        patch(offsets_,pos.QuadPart,static_cast<unsigned char*>(data),got);
        if(read)*read=got;
        return got==size?S_OK:S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER by,DWORD origin,ULARGE_INTEGER* out) override {
        if(origin>STREAM_SEEK_END)return STG_E_INVALIDFUNCTION;
        std::lock_guard<std::mutex> guard(lock_);
        LARGE_INTEGER pos{};
        if(!SetFilePointerEx(file_,by,&pos,origin))return HRESULT_FROM_WIN32(GetLastError());
        if(out)out->QuadPart=pos.QuadPart;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* out,DWORD) override {
        if(!out)return E_POINTER;
        *out={};out->type=STGTY_STREAM;out->cbSize.QuadPart=length_.QuadPart;out->grfMode=STGM_READ;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*,ULONG,ULONG*) override {return STG_E_ACCESSDENIED;}
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override {return STG_E_ACCESSDENIED;}
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*,ULARGE_INTEGER,ULARGE_INTEGER*,ULARGE_INTEGER*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE Revert() override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER,ULARGE_INTEGER,DWORD) override {return STG_E_INVALIDFUNCTION;}
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER,ULARGE_INTEGER,DWORD) override {return STG_E_INVALIDFUNCTION;}
    HRESULT STDMETHODCALLTYPE Clone(IStream**) override {return E_NOTIMPL;}
};
inline HRESULT retry(const wchar_t* path,IMFSourceReader** reader) noexcept {
    using Microsoft::WRL::ComPtr;
    try{
        ComPtr<View> view;view.Attach(new View());
        if(!view.Get()->init(path))return MF_E_INVALID_FORMAT;
        ComPtr<IMFByteStream> bytes;
        HRESULT hr=MFCreateMFByteStreamOnStream(view.Get(),bytes.GetAddressOf());
        if(FAILED(hr))return hr;
        ComPtr<IMFAttributes> hints;
        if(SUCCEEDED(bytes.As(&hints))){
            hints->SetString(MF_BYTESTREAM_CONTENT_TYPE,L"audio/mpeg");
            hints->SetString(MF_BYTESTREAM_ORIGIN_NAME,path);
        }
        return MFCreateSourceReaderFromByteStream(bytes.Get(),nullptr,reader);
    }catch(...){return E_OUTOFMEMORY;}
}
inline HRESULT open(const std::wstring& path,IMFSourceReader** reader){
    const HRESULT hr=MFCreateSourceReaderFromURL(path.c_str(),nullptr,reader);
    if(hr!=MF_E_INVALID_FORMAT || path.size()<4 || _wcsicmp(path.c_str()+path.size()-4,L".mp3"))return hr;
    return retry(path.c_str(),reader);
}
}
#endif
