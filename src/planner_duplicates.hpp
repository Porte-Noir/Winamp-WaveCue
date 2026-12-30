#pragma once
#include <set>
#include <string>
#include <vector>
#include <utility>
namespace wavecue::duplicates {
// Exact filename stem, including punctuation and mix/version suffixes.
// Ignore the final extension so MP3 and FLAC copies can be proposed together.
// For streams, only the complete address is compared.
inline std::wstring name(const std::wstring& path){
    if(path.find(L"://")!=std::wstring::npos)return path;
    const auto slash=path.find_last_of(L"\\/");
    auto base=path.substr(slash==std::wstring::npos?0:slash+1);
    const auto dot=base.find_last_of(L'.');
    if(dot!=std::wstring::npos && dot>0)base.resize(dot);
    return base;
}
template<class Less>
std::vector<unsigned char> mark(const std::vector<std::wstring>& existing,
                               const std::vector<std::wstring>& incoming,Less less){
    std::set<std::wstring,Less> seen(less);
    for(const auto& path:existing){
        auto n=name(path);
        if(!n.empty())seen.insert(std::move(n));
    }
    std::vector<unsigned char> duplicate(incoming.size(),0);
    for(size_t i=0;i<incoming.size();++i){
        auto n=name(incoming[i]);
        if(!n.empty())duplicate[i]=!seen.insert(std::move(n)).second;
    }
    return duplicate;
}
}
