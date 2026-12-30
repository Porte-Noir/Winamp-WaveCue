#include "../src/planner_sort.hpp"
#include "../src/planner_duplicates.hpp"
#include <cassert>
#include <cwctype>
#include <iostream>
#include <numeric>
#include <chrono>
using namespace wavecue::sort;
using namespace wavecue::planner;
PlannerRow row(int n,wchar_t mode,int id,bool locked=false){
    PlannerRow r;r.key=std::to_wstring(n)+mode;r.bpm=120;r.originalIndex=id;r.locked=locked;
    return r;
}
void same_tracks(const std::vector<PlannerRow>& old,const std::vector<PlannerRow>& result){
    std::vector<int>a,b;
    for(auto& r:old)if(!r.type)a.push_back(r.originalIndex);
    for(auto& r:result)if(!r.type)b.push_back(r.originalIndex);
    std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());assert(a==b);
}
int violations(const std::vector<PlannerRow>& r){
    int n=0,b=0;for(auto& a:r){if(a.type==2)break;if(!a.type)b+=goofy_b_step(n,SpKey(&a));}return b;
}
std::vector<PlannerRow> sort_rows(const std::vector<PlannerRow>& r,bool goofy=true,bool selected=false,
                                  const std::vector<bool>& mask={}){
    size_t n=std::count_if(r.begin(),r.end(),[](const auto& a){return !a.type;});
    Progress p;
    auto result=Compute(r,std::vector<int>(n,0),selected?mask:std::vector<bool>(r.size(),true),selected,goofy,false,p);
    assert(p.percent.load()==100);
    same_tracks(r,result);
    for(size_t i=0;i<r.size();++i)
        if(r[i].locked || (selected && !mask[i]))assert(result[i].originalIndex==r[i].originalIndex);
    return result;
}
int main(){
    const auto less=[](const std::wstring& a,const std::wstring& b){
        return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end(),[](wchar_t x,wchar_t y){
            return std::towlower(x)<std::towlower(y);
        });
    };
    using wavecue::duplicates::mark;
    assert((mark({L"C:\\music\\One.flac"},{L"G:\\new\\ONE.mp3",L"D:\\Two.ogg",L"E:\\two.flac",L"Three.wav",L"",L""},less)==
            std::vector<unsigned char>{1,0,1,0,0,0}));
    assert((mark({}, {L"first.mp3",L"first.flac",L"first (remix).mp3"},less)==std::vector<unsigned char>{0,1,0}));
    assert((mark({}, {L"https://a/a.mp3",L"https://b/a.mp3",L"https://a/a.mp3"},less)==std::vector<unsigned char>{0,0,1}));
    std::vector<PlannerRow> mixed;
    for(int i=0;i<9;i++)mixed.push_back(row(i%8+1,L'B',i));
    for(int i=0;i<2;i++)mixed.push_back(row(5+i,L'A',9+i));
    assert(violations(sort_rows(mixed))==0);
    auto locked=mixed;
    locked[0].locked=locked[1].locked=locked[2].locked=true;
    assert(violations(sort_rows(locked))==0);
    std::vector<bool> selection(locked.size(),true);selection[0]=selection[1]=selection[2]=false;
    assert(violations(sort_rows(locked,true,true,selection))==0);
    auto allB=mixed;allB.resize(9);
    assert(violations(sort_rows(allB))==6);
    for(auto& r:allB)r.locked=true;
    assert(violations(sort_rows(allB))==6);
    assert(score_order(SpCompactRows(allB,std::vector<int>(9)),identity(9),{},false).bRuns==0);
    PlannerRow marker;marker.type=1;marker.jump=2;
    auto transparent=std::vector<PlannerRow>{row(1,L'B',1),row(2,L'B',2),row(3,L'B',3),marker,row(5,L'B',4)};
    assert(violations(transparent)==1);
    assert(score_order(SpCompactRows(transparent,std::vector<int>(4)),identity(5),{},true).bRuns==1);
    auto reserve=marker;reserve.type=2;transparent.push_back(reserve);transparent.push_back(row(5,L'B',5));
    assert(violations(transparent)==1);
    Progress cancelled;cancelled.cancel=true;
    assert(Compute(mixed,std::vector<int>(11),std::vector<bool>(11,true),false,true,false,cancelled).empty());
    std::vector<PlannerRow> big;
    for(int i=0;i<200;++i)big.push_back(row(i%12+1,i<140?L'B':L'A',i,i%37==0));
    auto start=std::chrono::steady_clock::now();
    auto result=sort_rows(big);
    assert(violations(result)==0);
    std::cout<<"200-track sort: "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" s\n";
    // Test the global repair by itself, with stable slots and preserved markers.
    auto repair=big;
    Progress p;
    SpRepairB(repair,std::vector<int>(200),std::vector<bool>(200,true),false,p);
    assert(violations(repair)==0);
    same_tracks(big,repair);
    for(size_t i=0;i<big.size();++i)if(big[i].locked)assert(repair[i].originalIndex==big[i].originalIndex);
    auto withBreak=mixed;
    withBreak[1]=row(2,L'B',1,true);
    withBreak[2]=row(4,L'B',2,true);
    withBreak.insert(withBreak.begin()+2,marker);
    auto before=SpCompactRows(withBreak,std::vector<int>(11));
    assert(satisfied_break(before,identity(before.size()),2));
    auto after=sort_rows(withBreak);
    auto compact=SpCompactRows(after,std::vector<int>(11));
    assert(satisfied_break(compact,identity(compact.size()),2));
    assert(violations(after)==0);
    // Mix proportionally to the available tracks: avoid front-loading
    // either mode or repeatedly spending three B tracks then a single A.
    for(int b:{12,24,36,40}){
        std::vector<PlannerRow> pool;
        constexpr int n=48;
        for(int i=0;i<n;++i)pool.push_back(row((i*7)%12+1,i<b?L'B':L'A',i));
        const auto mixedResult=sort_rows(pool);
        const auto compact=SpCompactRows(mixedResult,std::vector<int>(n));
        const auto score=score_order(compact,identity(n),{},true);
        assert(score.red==0);
        assert(score.bRuns==std::max(0,b-3*(n-b+1)));
        int seen=0,run=0;
        for(int i=0;i<n;++i){
            const bool isB=SpKey(&mixedResult[i]).mode==L'B';
            seen+=isB;run=isB?run+1:0;
            assert(std::abs(seen*n-(i+1)*b)<=n);
            if(b<=24)assert(run<=2);
        }
        assert(score_order(compact,identity(n),{},false).modeMix==0);
    }
    std::cout<<"Planner sort, duplicate and Goofy checks passed\n";
}
