#include "../src/live_plan.hpp"
#include <cassert>
#include <iostream>

struct Mock {
    std::vector<std::wstring> queue;
    int current;
    // model physical row identity independently of filename; duplicates exist.
    std::vector<int> identities;
    int anchorId;
    int nextId=1000;
    bool active=true, ready=true;
    bool failAppend=false, failDelete=false, changedDuringAppend=false;
    int failAppendAt=-1;
    int appends=0, deletes=0;
    Mock(const liveplan::Snapshot& s):queue(s.paths),current(s.current),anchorId(s.current) {
        for(int i=0;i<(int)queue.size();++i)identities.push_back(i);
    }
    bool matches(int n,int row) const {
        return active && current==row && (int)queue.size()==n && identities[row]==anchorId;
    }
    std::wstring path(int index) const {return queue.at(index);}
    void enqueue(const std::wstring& path) {
        ++appends;
        if(failAppend || appends==failAppendAt)return;
        queue.push_back(path);identities.push_back(nextId++);
        if(changedDuringAppend){active=false;}
    }
    void erase(int i) {
        ++deletes;
        assert(i!=current && identities[i]!=anchorId);
        if(failDelete)return;
        queue.erase(queue.begin()+i);
        identities.erase(identities.begin()+i);
        if(i<current)--current;
    }
    bool ready_to_crop() const{return ready;}
};
int main() {
    using namespace liveplan;
    const Snapshot s{2,{L"same",L"past",L"same",L"next",L"same",L"last"}};
    const std::vector<std::wstring> tail{L"new",L"same",L"next"};
    assert(s.valid());
    assert((crop_indices(s)==std::vector<int>{5,4,3,1,0}));
    assert(!s.same(Snapshot{4,s.paths}));
    auto altered=s;altered.paths[0]=L"new";assert(!s.same(altered));
    Mock a(s);assert(replace_tail(s,tail,a)==Outcome::complete);
    assert((a.queue==std::vector<std::wstring>{L"same",L"new",L"same",L"next"}));
    assert(a.current==0 && a.identities[0]==2 && a.deletes==5);
    const Snapshot again{0,a.queue};assert(replace_tail(again,{L"again"},a)==Outcome::complete);
    assert(a.identities[0]==2);
    Mock b(s);b.failAppend=true;assert(replace_tail(s,tail,b)==Outcome::untouched);
    assert(b.queue==s.paths && b.deletes==0);
    Mock b2(s);b2.failAppendAt=2;assert(replace_tail(s,tail,b2)==Outcome::untouched);
    assert(b2.queue==s.paths && b2.deletes==1 && b2.identities[b2.current]==2);
    Mock c(s);c.changedDuringAppend=true;assert(replace_tail(s,tail,c)==Outcome::partial);
    assert(c.deletes==0);
    Mock d(s);d.failDelete=true;assert(replace_tail(s,tail,d)==Outcome::partial);
    assert(d.identities[d.current]==2 && d.deletes==1);
    Mock e(s);e.active=false;assert(replace_tail(s,tail,e)==Outcome::untouched);
    assert(e.appends==0 && e.deletes==0);
    Mock f(s);f.ready=false;assert(replace_tail(s,tail,f)==Outcome::untouched);
    assert(f.queue==s.paths && f.deletes==3);
    Snapshot last{2,{L"a",L"b",L"c"}};Mock g(last);
    assert(replace_tail(last,{},g)==Outcome::complete);
    assert(g.queue.size()==1 && g.identities[0]==2);
    Snapshot single{0,{L"c"}};Mock h(single);
    assert(replace_tail(single,{},h)==Outcome::complete && h.deletes==0);
    std::cout<<"Live playlist transaction tests passed\n";
}
