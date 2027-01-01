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
    PlannerRow track;
    assert(!track.plannerEnergy());
    auto blend=[&](double raw,unsigned char promotion,double expected){
        track.rawEnergy=raw;track.promotion=promotion;
        const auto first=track.plannerEnergy();
        assert(first && std::abs(*first-expected)<1e-10);
        assert(track.rawEnergy==raw && track.plannerEnergy()==first);
    };
    blend(9.25,1,9.6793);
    blend(9.24999,1,9.24999);
    blend(9.5,1,9.7043);
    blend(9.712,2,10.9342);
    blend(10.9,2,11.053);
    blend(11.2,1,11.695);
    blend(9.5,0,9.5);
    blend(10.5,1,10.5);
    blend(11.75,1,11.75);
    blend(11.07,2,11.07);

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
    // Tempo preference must outrank the softer A/B distribution.
    // Large displayed jumps remain expensive even on +7 and half-time
    // transitions; explicit break markers still bypass the preference.
    const std::vector<Song> tempoExample={{{1,L'A'},83},{{8,L'A'},152},{{8,L'B'},132}};
    auto tempoScore=score_order(tempoExample,identity(3),{},true);
    assert(tempoScore.tempoJumps==1 && tempoScore.tempoExcess==49);
    assert(score_order(tempoExample,identity(3),{},false).tempoJumps==0);
    auto explicitJump=tempoExample;
    Song jumpRow;jumpRow.type=1;jumpRow.jump=7;
    explicitJump.insert(explicitJump.begin()+1,jumpRow);
    assert(score_order(explicitJump,identity(4),protected_breaks(explicitJump),true).tempoJumps==0);
    Score mixedBetter,tempoBetter;
    mixedBetter.tempoJumps=1;mixedBetter.tempoExcess=49;
    tempoBetter.modeMix=10000;
    assert(tempoBetter<mixedBetter);
    assert(SpSmoothFuture(1,0,0,1,0)==1);
    assert(SpSmoothFuture(1,1,1,1,1)==1);
    assert(SpSmoothFuture(1,1,2,1,1)==0);
    assert(SpSmoothFuture(2,1,0,1,0)==1);
    // Two distant BPM pools with differing A/B proportions. Only one
    // major tempo change is necessary; alternating pools to balance the
    // global A/B ratio would create avoidable tempo jumps.
    std::vector<PlannerRow> tempoPool;
    for(int i=0;i<48;++i){
        bool high=i>=24;
        auto r=row(i%3+1,(high ? i%4!=0 : i%4==0)?L'B':L'A',i);
        r.bpm=high?150:85;
        tempoPool.push_back(r);
    }
    const auto orderedTempo=sort_rows(tempoPool);
    const auto orderedCompact=SpCompactRows(orderedTempo,std::vector<int>(48));
    const auto orderedScore=score_order(orderedCompact,identity(48),{},true);
    assert(orderedScore.tempoJumps==1 && orderedScore.bRuns==0 && orderedScore.red==0);
    // Smooth is best effort. Missing Medium tracks must not prevent a
    // complete result, even with fixed anchors or a restricted selection.
    auto smoothSort=[](const std::vector<PlannerRow>& pool, bool goofy,
                       bool selected, const std::vector<bool>& mask, int expectedJumps){
        const size_t n=std::count_if(pool.begin(),pool.end(),[](const auto& r){return !r.type;});
        const std::vector<int> targets(n,0);
        Progress progress;
        auto result=Compute(pool,targets,mask,selected,goofy,true,progress);
        assert(!result.empty() && result.size()==pool.size());
        assert(progress.percent.load()==100);
        same_tracks(pool,result);
        bool reserve=false;
        for(size_t i=0;i<pool.size();++i){
            reserve=reserve || pool[i].type==2;
            if(reserve || pool[i].type || pool[i].locked || !mask[i])
                assert(result[i].type==pool[i].type && result[i].originalIndex==pool[i].originalIndex);
        }
        const auto compact=SpCompactRows(result,targets);
        assert(score_order(compact,identity(compact.size()),{},goofy,true).jumps==expectedJumps);
        return result;
    };
    for(bool goofy:{false,true}){
        std::vector<PlannerRow> extremes;
        for(int i=0;i<8;++i){
            auto r=row(i%4+1,L'A',i);
            r.level=i%2?3:1;
            extremes.push_back(r);
        }
        auto result=smoothSort(extremes,goofy,false,std::vector<bool>(8,true),1);
        assert(!std::equal(extremes.begin(),extremes.end(),result.begin(),
            [](const auto& a,const auto& b){return a.originalIndex==b.originalIndex;}));
        // A measured Medium should still prevent the jump when available.
        auto bridge=row(2,L'A',8);bridge.level=2;
        extremes.push_back(bridge);
        smoothSort(extremes,goofy,false,std::vector<bool>(9,true),0);
        // Locked opposing anchors require three jumps.
        extremes.resize(6);
        extremes[0].locked=extremes[1].locked=extremes[4].locked=true;
        extremes[5].locked=true;
        // Low / High / [movable] / [movable] / Low / High.
        smoothSort(extremes,goofy,false,std::vector<bool>(6,true),3);
        // Selection leaves the same fixed anchors. A reserve Medium is
        // not available to repair the active set.
        for(auto& r:extremes)r.locked=false;
        PlannerRow divider;divider.type=2;
        extremes.push_back(divider);
        extremes.push_back(bridge);
        smoothSort(extremes,goofy,true,{false,false,true,true,false,false,true,true},3);
    }
    // Explicit targets are position requests, not a late harmonic tie-break.
    // RC4 preferred two better harmonic transitions and ignored the High request.
    auto targetSort=[](const std::vector<PlannerRow>& pool,const std::vector<int>& targets,
                       const std::vector<bool>& mask,bool selectionOnly,bool goofy,bool smooth){
        Progress p;
        auto result=Compute(pool,targets,mask,selectionOnly,goofy,smooth,p);
        assert(p.percent.load()==100 && result.size()==pool.size());
        same_tracks(pool,result);
        bool reserve=false;
        for(size_t i=0;i<pool.size();++i){
            reserve=reserve || pool[i].type==2;
            if(reserve || pool[i].type || pool[i].locked || !mask[i])
                assert(result[i].type==pool[i].type && result[i].originalIndex==pool[i].originalIndex);
        }
        return result;
    };
    auto low=row(1,L'A',1);low.level=1;
    auto high=row(2,L'B',2);high.level=3;
    auto fixed=row(1,L'A',0,true);fixed.level=1;
    for(bool goofy:{false,true})for(bool smooth:{false,true}){
        auto result=targetSort({fixed,low,high},{0,3,0},{true,true,true},false,goofy,smooth);
        assert(result[1].level==3);
    }
    // Do not spend the only High before a later High target.
    std::vector<PlannerRow> planned;
    for(int i=0;i<12;++i){
        auto r=row(1+i%4,L'A',i);r.level=i==0?3:1;planned.push_back(r);
    }
    std::vector<int> wishes(12,0);wishes[10]=3;
    assert(targetSort(planned,wishes,std::vector<bool>(12,true),false,true,true)[10].level==3);
    // A target may require exchanging songs across a locked position.
    auto middle=row(6,L'A',3,true);middle.level=2;
    for(bool goofy:{false,true})for(bool smooth:{false,true}){
        auto result=targetSort({low,middle,high},{3,0,1},{true,true,true},false,goofy,smooth);
        assert(result[0].level==3 && result[2].level==1);
    }
    // Selection and reserve are never sources of extra movable tracks.
    auto reserveTrack=row(2,L'A',4);reserveTrack.level=3;
    auto unselected=row(3,L'A',5);unselected.level=3;
    auto divider=marker;divider.type=2;
    auto resultTarget=targetSort({low,unselected,middle,divider,reserveTrack},
        {3,0,0,0},{true,false,true,true,true},true,true,true);
    assert(resultTarget[0].level==1);
    // Protected manual jumps must win when a target conflicts.
    auto exit=row(3,L'A',6);exit.level=1;
    resultTarget=targetSort({fixed,marker,exit,high},{0,3,0},
        {true,true,true,true},false,true,true);
    auto targetCompact=SpCompactRows(resultTarget,{0,3,0});
    assert(satisfied_break(targetCompact,identity(targetCompact.size()),1));
    // If every requested slot is High but only one High is available,
    // satisfy one exactly rather than using two approximate Mediums.
    auto med=row(2,L'A',7);med.level=2;
    auto med2=row(3,L'A',8);med2.level=2;
    resultTarget=targetSort({med,med2,high},{3,3,0},{true,true,true},false,false,true);
    assert(resultTarget[0].level==3 || resultTarget[1].level==3);
    // A larger plan uses all available levels across many fixed anchors.
    // The target pass must not run out of local-search budget before the tail.
    std::vector<PlannerRow> abundant;
    std::vector<int> manyTargets(120,0), freeLevels;
    for(int i=0;i<120;++i){
        auto r=row(i%12+1,i%4==0?L'B':L'A',i,i%11==0);
        r.level=i<40?1:i<80?2:3;
        if(!r.locked)freeLevels.push_back(r.level);
        abundant.push_back(r);
    }
    size_t pos=0;
    for(size_t i=0;i<abundant.size();++i)if(!abundant[i].locked)
        manyTargets[i]=freeLevels[(pos++ + 40)%freeLevels.size()];
    const auto arranged=targetSort(abundant,manyTargets,std::vector<bool>(120,true),false,true,true);
    for(size_t i=0;i<arranged.size();++i)if(manyTargets[i])
        assert(arranged[i].level==manyTargets[i]);
    std::cout<<"Planner sort, duplicate and Goofy checks passed\n";
}

