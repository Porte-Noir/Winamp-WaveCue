#pragma once
#include <string>
#include <vector>

namespace liveplan {
struct Snapshot {
    int current=-1;
    std::vector<std::wstring> paths;
    bool valid() const {
        return current>=0 && current<(int)paths.size() && !paths[current].empty();
    }
    bool same(const Snapshot& other) const {
        return valid() && other.valid() && current==other.current && paths==other.paths;
    }
};
// Append first, then delete the ORIGINAL entries other than the live anchor,
// descending by index. Never identify an occurrence solely by its file name.
inline std::vector<int> crop_indices(const Snapshot& original) {
    std::vector<int> result;
    if(!original.valid())return result;
    for(int i=(int)original.paths.size()-1;i>=0;--i)
        if(i!=original.current)result.push_back(i);
    return result;
}
enum class Outcome { complete, untouched, partial };
// Adapter methods are synchronous: matches(count, current), path(index),
// enqueue(path), erase(index). Caller validates the complete initial snapshot
// and the playback state, and checks the final full queue.
template<class Adapter>
Outcome replace_tail(const Snapshot& base,const std::vector<std::wstring>& tail,Adapter& a) {
    if(!base.valid() || !a.matches((int)base.paths.size(),base.current))return Outcome::untouched;
    const int oldCount=(int)base.paths.size();
    int count=oldCount, current=base.current;
    bool modified=false;
    // Before any old entries have been removed, an append failure can be
    // rolled back only when the original prefix and every added entry match.
    auto rollback_appends=[&]() {
        if(!a.matches(count,current))return Outcome::partial;
        for(int i=0;i<oldCount;++i)if(a.path(i)!=base.paths[i])return Outcome::partial;
        for(int i=oldCount;i<count;++i)if(a.path(i)!=tail[i-oldCount])return Outcome::partial;
        while(count>oldCount) {
            if(!a.matches(count,current))return Outcome::partial;
            a.erase(count-1);
            --count;
            if(!a.matches(count,current))return Outcome::partial;
        }
        return Outcome::untouched;
    };
    for(const auto& path:tail) {
        if(!a.matches(count,current))return modified?Outcome::partial:Outcome::untouched;
        a.enqueue(path);
        modified=true;
        if(a.matches(count,current))return rollback_appends(); // append rejected, unchanged count
        if(!a.matches(count+1,current) || a.path(count)!=path)return Outcome::partial;
        ++count;
    }
    // Confirm the exact original prefix and appended order before deleting.
    for(int i=0;i<oldCount;++i)if(a.path(i)!=base.paths[i])
        return modified?Outcome::partial:Outcome::untouched;
    for(int i=0;i<(int)tail.size();++i)if(a.path(oldCount+i)!=tail[i])return Outcome::partial;
    // Before any deletion, verify there is still time for a safe crop.
    if(!a.ready_to_crop())return rollback_appends();
    for(int index:crop_indices(base)) {
        if(!a.matches(count,current) || index==current || a.path(index)!=base.paths[index])
            return modified?Outcome::partial:Outcome::untouched;
        a.erase(index);
        modified=true;
        if(index<current)--current;
        --count;
        if(!a.matches(count,current))return Outcome::partial;
    }
    if(!a.matches((int)tail.size()+1,0) || a.path(0)!=base.paths[base.current])
        return modified?Outcome::partial:Outcome::untouched;
    for(int i=0;i<(int)tail.size();++i)if(a.path(i+1)!=tail[i])return Outcome::partial;
    return Outcome::complete;
}
}
