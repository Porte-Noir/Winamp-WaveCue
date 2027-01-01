#pragma once
#include "planner_search.hpp"
#include "energy_lamps.hpp"
#include <atomic>
#include <cmath>
#include <cwchar>
#include <optional>
#include <string>
#include <vector>
namespace wavecue::sort {
struct PlannerRow {
    int type=0; // 0 = song, 1 = transition, 2 = end of playlist
    std::wstring title, path, key;
    int bpm=-1, jump=0, originalIndex=-1;
    bool locked=false;
    std::optional<double> rawEnergy;
    int level=0;
    bool energyWarning=false;
    unsigned char promotion=0;
    // Always blend from the cached raw score, including after Undo and re-sort.
    std::optional<double> plannerEnergy() const {
        if(!rawEnergy || !promotion)return rawEnergy;
        const double raw=*rawEnergy;
        double threshold;
        if(promotion==lamps::DirectHigh && raw<lamps::HighLimit)threshold=lamps::HighLimit;
        else if(promotion==1 && lamps::chillCandidate(raw))threshold=lamps::ChillLimit;
        else if(promotion==1 && lamps::highCandidate(raw))threshold=lamps::FullLimit;
        else return rawEnergy;
        return raw+0.90*(threshold-raw);
    }
};
// Only this progress state crosses from worker to UI; the playlist is a snapshot.
struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<int> stage{0},percent{0};
    size_t total=0,completed=0; // worker only
    void advance(size_t n){completed+=n;percent.store(int(70*completed/std::max<size_t>(1,total)));}
};
inline int SpNumber(const std::wstring& k) {
    if(k.empty()) return -1;
    wchar_t* end=nullptr;
    const long n=wcstol(k.c_str(),&end,10);
    return end!=k.c_str() && n>=1 && n<=12 ? (int)n : -1;
}
inline wavecue::planner::Key SpKey(const PlannerRow* row) {
    return row && !row->key.empty()
        ? wavecue::planner::Key{SpNumber(row->key),row->key.back()}
        : wavecue::planner::Key{};
}
// Beam-search harmonic optimizer. This is entirely in-memory; it never
// modifies Winamp's playlist or audio playback.
// Intentionally biased automatic mixing cost; do not unify with SpHarmonicQuality.
inline int SpTransitionCost(const PlannerRow* from,const PlannerRow& to) {
    return wavecue::planner::transition_cost(SpKey(from),SpKey(&to));
}
inline int SpTempoCost(const PlannerRow* from,const PlannerRow& to,
                const PlannerRow* harmonicFrom=nullptr) {
    return wavecue::planner::tempo_cost(from?from->bpm:-1,to.bpm,
        SpKey(harmonicFrom?harmonicFrom:from),SpKey(&to));
}
// Fixed boundaries are never crossed. Unanalysed tracks can be skipped
// when determining the harmonic reference, as in SpQuality.
inline const PlannerRow* SpNeighbourKey(const std::vector<PlannerRow>& spRows,int from,int step) {
    for(int i=from;i>=0 && i<(int)spRows.size();i+=step) {
        const auto& row=spRows[i];
        if(row.type==2 || row.type==1) return nullptr;
        if(row.type==0 && SpNumber(row.key)>0) return &row;
    }
    return nullptr;
}
inline const PlannerRow* SpNeighbourBpm(const std::vector<PlannerRow>& spRows,int from,int step) {
    for(int i=from;i>=0 && i<(int)spRows.size();i+=step) {
        const auto& row=spRows[i];
        if(row.type==2 || row.type==1) return nullptr;
        if(row.type==0 && row.bpm>0) return &row;
    }
    return nullptr;
}
// Explicit break markers are directives, not weights in the scoring model.
// For the first analysed song following a marker, the Camelot number and
// A/B letter must match exactly the last analysed song + the marked jump.
struct SpBreakConstraint {
    const PlannerRow* anchor=nullptr;
    int jump=0;
};
inline SpBreakConstraint SpBreakBeforeRun(const std::vector<PlannerRow>& spRows,int firstSlot) {
    int i=firstSlot-1;
    while(i>=0 && spRows[i].type==0 && SpNumber(spRows[i].key)<0) --i;
    if(i<0 || spRows[i].type!=1) return {};
    const int shift=spRows[i].jump;
    const PlannerRow* anchor=SpNeighbourKey(spRows,i-1,-1);
    return {anchor,shift};
}
inline bool SpBreakMatches(const PlannerRow& before,const PlannerRow& next,int shift) {
    return wavecue::planner::break_matches(SpKey(&before),SpKey(&next),shift);
}
// Goofy is a separate planning preference. It never changes the
// harmonic-color evaluation, BPM matching, or manual break rules.
inline int SpGoofyTransitionCost(int previous,int current,int repetitions) {
    return wavecue::planner::goofy_cost(previous,current,repetitions);
}
inline int SpPriorRepeatCount(const std::vector<PlannerRow>& spRows,int firstSlot,int number) {
    if(number<1) return 0;
    int repeated=0;
    for(int i=firstSlot-1;i>=0;--i) {
        const auto& row=spRows[i];
        if(row.type!=0) break;
        const int k=SpNumber(row.key);
        if(k<1) continue;
        if(k!=number) break;
        ++repeated;
    }
    return repeated;
}
inline int SpAdjacentBCount(const std::vector<PlannerRow>& rows,int index,int step) {
    int count=0;
    for(int i=index;i>=0 && i<int(rows.size());i+=step){
        const auto& row=rows[i];
        if(row.type==2)break;
        if(row.type || !wavecue::planner::known(SpKey(&row)))continue;
        if(SpKey(&row).mode!=L'B')break;
        ++count;
    }
    return count;
}
// Lower bound on future opposite-energy transitions for a run without
// explicit energy targets. Reserve enough Medium tracks for the remaining
// Low/High groups and the fixed exit instead of spending every bridge early.
inline int SpSmoothFuture(int previous,int low,int medium,int high,int next){
    auto switches=[&](int first,int second){
        int last=previous==1||previous==3?previous:0,n=0;
        for(int level:{first,second}){
            if((level==1 && !low)||(level==3 && !high))continue;
            if(last && last!=level)++n;
            last=level;
        }
        if((next==1||next==3) && last && last!=next)++n;
        return n;
    };
    return std::max(0,std::min(switches(1,3),switches(3,1))-medium);
}
struct SpBeamNode {
    std::vector<int> path;
    std::vector<unsigned char> used;
    int score=0;
    int red=0, yellow=0, harmonicYellow=0, energyError=0;
    int orderScore=0, jumps=0, lastLevel=0;
    int targetMisses=0, targetEstimate=0;
    int last=-1;
    int lastNumber=-1;
    int repeatCount=0, consecutiveB=0, bRuns=0, bEstimate=0, remainingB=0, remainingA=0;
    int seen=0,seenB=0;
    int64_t modeMix=0;
    int tempoJumps=0,tempoExcess=0;
    int smoothEstimate=0;
    int remainingLevel[4]{};
};
inline std::vector<PlannerRow> SpBeamOrder(const std::vector<PlannerRow>& pool,
                                    const PlannerRow* before,
                                    const PlannerRow* after,
                                    const PlannerRow* beforeTempo,
                                    SpBreakConstraint forced,
                                    bool goofy,int initialRepetitions,const std::vector<int>& targets,int priorLevel,int nextLevel,int nextTarget,
                                    int priorB,int exitB,bool spSmooth,Progress& progress) {
    const int n=(int)pool.size();
    if(n<=1){progress.advance(n);return pool;}
    const bool requested=std::any_of(targets.begin(),targets.end(),[](int t){return t!=0;});
    const bool anticipateSmooth=goofy && spSmooth && !requested && !nextTarget;
    // A hard break is enforced only if the selected run actually contains
    // a matching key. If no such song exists, keep the segment as it was;
    // the marker remains visibly unsatisfied rather than silently weakened.
    bool hasMatch=false;
    if(forced.anchor) {
        for(const auto& song:pool)
            if(SpBreakMatches(*forced.anchor,song,forced.jump)) {
                hasMatch=true;break;
            }
        if(!hasMatch){progress.advance(n);return pool;}
    }
    constexpr size_t width=96;
    std::vector<SpBeamNode> beam(1);
    beam[0].used.assign(n,0);
    beam[0].lastLevel=priorLevel;
    if(anticipateSmooth || requested)for(const auto& row:pool)
        if(row.level>=1 && row.level<=3 && (!requested || SpNumber(row.key)>0))
            ++beam[0].remainingLevel[row.level];
    // Reserve the required energy levels for future requested positions.
    // The shortage is a lower bound on still-unavoidable target misses.
    int futureTargets[4]{};
    if(requested)for(int t:targets)if(t>=1 && t<=3)++futureTargets[t];
    if(before) beam[0].lastNumber=SpNumber(before->key);
    if(goofy){
        beam[0].repeatCount=initialRepetitions;
        beam[0].consecutiveB=priorB;
        for(const auto& row:pool){
            auto key=SpKey(&row);
            if(wavecue::planner::known(key)){
                if(key.mode==L'B')++beam[0].remainingB;
                else ++beam[0].remainingA;
            }
        }
    }
    const int totalB=beam[0].remainingB,totalKnown=totalB+beam[0].remainingA;
    for(int depth=0;depth<n;++depth) {
        if(progress.cancel.load())return pool;
        if(requested && targets[depth]>=1 && targets[depth]<=3)--futureTargets[targets[depth]];
        std::vector<SpBeamNode> next;
        next.reserve(beam.size()*n);
        for(const auto& node:beam) {
            if(progress.cancel.load())return pool;
            const PlannerRow* previous=node.last>=0?&pool[node.last]:before;
            // Harmonic and tempo references can come from different tracks.
            // A song with known key but no BPM must not hide the last
            // measured tempo (e.g. 78 -> unknown -> 123).
            const PlannerRow* tempoPrevious=beforeTempo;
            for(int k=(int)node.path.size()-1;k>=0;--k) {
                const PlannerRow& past=pool[node.path[k]];
                if(past.bpm>0) {tempoPrevious=&past;break;}
            }
            bool hasKnown=false;
            for(int j=0;j<n;++j)
                if(!node.used[j] && SpNumber(pool[j].key)>0) {
                    hasKnown=true;break;
                }
            for(int j=0;j<n;++j) {
                if(node.used[j]) continue;
                // Hard constraint on the FIRST analysed track after a marker.
                // Silent tracks are transparent to harmonic comparisons.
                if(forced.anchor && node.path.empty() && hasMatch &&
                   !SpBreakMatches(*forced.anchor,pool[j],forced.jump))
                    continue;
                // A fourth matching Camelot number is forbidden whenever
                // another analysed number remains in this movable section.
                // A/B are treated as the same number for this rule.
                if(goofy && !requested && !(forced.anchor && node.path.empty()) &&
                   node.repeatCount>=3 &&
                   SpNumber(pool[j].key)==node.lastNumber) {
                    bool alternative=false;
                    for(int t=0;t<n;++t)
                        if(!node.used[t] && t!=j &&
                           SpNumber(pool[t].key)>0 &&
                           SpNumber(pool[t].key)!=node.lastNumber) {
                            alternative=true;break;
                        }
                    if(alternative && !(node.consecutiveB>=3 && SpKey(&pool[j]).mode!=L'B')) continue;
                }
                // Keep unknown/silent songs at the end of the movable run.
                if(hasKnown && SpNumber(pool[j].key)<0) continue;
                SpBeamNode candidate=node;
                candidate.used[j]=1;
                if(spSmooth){
                    candidate.jumps+=wavecue::planner::smooth_step(candidate.lastLevel,pool[j].level,targets[depth]);
                    if(depth==n-1)candidate.jumps+=wavecue::planner::smooth_step(candidate.lastLevel,nextLevel,nextTarget);
                    candidate.smoothEstimate=candidate.jumps;
                    if(anticipateSmooth){
                        const int level=pool[j].level;
                        if(level>=1 && level<=3)--candidate.remainingLevel[level];
                        if(depth!=n-1)candidate.smoothEstimate+=SpSmoothFuture(candidate.lastLevel,
                            candidate.remainingLevel[1],candidate.remainingLevel[2],candidate.remainingLevel[3],nextLevel);
                    }
                }
                if(requested){
                    const int level=pool[j].level;
                    if(level>=1 && level<=3 && SpNumber(pool[j].key)>0)--candidate.remainingLevel[level];
                    candidate.targetMisses+=targets[depth] && level!=targets[depth];
                    candidate.targetEstimate=candidate.targetMisses;
                    for(int t=1;t<=3;++t)
                        candidate.targetEstimate+=std::max(0,futureTargets[t]-candidate.remainingLevel[t]);
                }
                candidate.energyError+=wavecue::planner::energy_error(pool[j].level,targets[depth]);
                candidate.path.push_back(j);
                candidate.last=j;
                const int number=SpNumber(pool[j].key);
                const int playful=goofy ? SpGoofyTransitionCost(node.lastNumber,number,node.repeatCount) : 0;
                if(goofy && number>0){
                    const auto key=SpKey(&pool[j]);
                    candidate.bRuns+=wavecue::planner::goofy_b_step(candidate.consecutiveB,key);
                    candidate.modeMix+=wavecue::planner::goofy_mix_step(candidate.seen,candidate.seenB,
                        totalKnown,totalB,key,candidate.consecutiveB);
                    if(key.mode==L'B')--candidate.remainingB;
                    else --candidate.remainingA;
                    // Lower bound on further overlong sequences, including the fixed exit.
                    const int unavoidable=std::max(0,candidate.remainingB+
                        std::min(3,candidate.consecutiveB)+std::min(3,exitB)-
                        3*(candidate.remainingA+1));
                    candidate.bEstimate=candidate.bRuns+unavoidable;
                }
                if(number>0) {
                    candidate.repeatCount=(number==node.lastNumber)?node.repeatCount+1:1;
                    candidate.lastNumber=number;
                }
                const int cost=SpTransitionCost(previous,pool[j])+
                               SpTempoCost(tempoPrevious,pool[j],previous);
                candidate.score+=cost+playful;
                const int jump=forced.anchor && node.path.empty()?forced.jump:0;
                const int harmonic=wavecue::planner::harmonic_quality(SpKey(previous),SpKey(&pool[j]),jump);
                if(requested && harmonic==1)++candidate.harmonicYellow;
                const int quality=wavecue::planner::tempo_quality(harmonic,
                    jump?wavecue::planner::Key{}:SpKey(previous),
                    tempoPrevious?tempoPrevious->bpm:-1,SpKey(&pool[j]),pool[j].bpm);
                candidate.red+=quality==0;
                candidate.yellow+=quality==1;
                if(goofy)wavecue::planner::goofy_tempo_step(tempoPrevious?tempoPrevious->bpm:-1,
                    pool[j].bpm,candidate.tempoJumps,candidate.tempoExcess);
                // Stable order for equally good sequences.
                candidate.orderScore+=abs(j-depth);
                // On the final track, evaluate the fixed exit track as well.
                if(depth==n-1 && after) {
                    if(goofy){
                        // The last known tempo can belong to a different
                        // track than the last known harmonic key.
                        const int lastBpm=pool[j].bpm>0?pool[j].bpm:(tempoPrevious?tempoPrevious->bpm:-1);
                        wavecue::planner::goofy_tempo_step(lastBpm,after->bpm,
                            candidate.tempoJumps,candidate.tempoExcess);
                    }
                    // Ignore silent/unanalysed trailers for the endpoint,
                    // just as the Planner's transition indicators do.
                    const PlannerRow* exitFrom=nullptr;
                    for(int k=(int)candidate.path.size()-1;k>=0;--k) {
                        const PlannerRow& tail=pool[candidate.path[k]];
                        if(SpNumber(tail.key)>0) {exitFrom=&tail;break;}
                    }
                    if(exitFrom) {
                        const int harmonic=wavecue::planner::harmonic_quality(SpKey(exitFrom),SpKey(after));
                        if(requested && harmonic==1)++candidate.harmonicYellow;
                        const int quality=wavecue::planner::tempo_quality(harmonic,
                            SpKey(exitFrom),exitFrom->bpm,SpKey(after),after->bpm);
                        candidate.red+=quality==0;
                        candidate.yellow+=quality==1;
                        candidate.score+=SpTransitionCost(exitFrom,*after)*2+
                                         SpTempoCost(exitFrom,*after);
                    }
                }
                next.push_back(std::move(candidate));
            }
        }
        // Prefer visible transition quality, then the musical cost and original position.
        std::stable_sort(next.begin(),next.end(),[](const SpBeamNode& a,
                                                     const SpBeamNode& b) {
            if(a.targetEstimate!=b.targetEstimate)return a.targetEstimate<b.targetEstimate;
            if(a.targetMisses!=b.targetMisses)return a.targetMisses<b.targetMisses;
            if(a.energyError!=b.energyError)return a.energyError<b.energyError;
            if(a.smoothEstimate!=b.smoothEstimate)return a.smoothEstimate<b.smoothEstimate;
            if(a.jumps!=b.jumps)return a.jumps<b.jumps;
            if(a.bEstimate!=b.bEstimate)return a.bEstimate<b.bEstimate;
            if(a.red!=b.red) return a.red<b.red;
            if(a.harmonicYellow!=b.harmonicYellow) return a.harmonicYellow<b.harmonicYellow;
            if(a.tempoJumps!=b.tempoJumps)return a.tempoJumps<b.tempoJumps;
            if(a.tempoExcess!=b.tempoExcess)return a.tempoExcess<b.tempoExcess;
            if(a.modeMix!=b.modeMix)return a.modeMix<b.modeMix;
            if(a.yellow!=b.yellow) return a.yellow<b.yellow;
            if(a.score!=b.score) return a.score<b.score;
            return a.orderScore<b.orderScore;
        });
        if(next.size()>width) next.resize(width);
        beam=std::move(next);
        progress.advance(1);
        if(beam.empty()){progress.advance(n-depth-1);return pool;}
    }
    std::vector<PlannerRow> result;
    result.reserve(n);
    for(int id:beam.front().path) result.push_back(pool[id]);
    return result;
}
inline std::vector<wavecue::planner::Song> SpCompactRows(const std::vector<PlannerRow>& rows,const std::vector<int>& spTargets) {
    std::vector<wavecue::planner::Song> compact;compact.reserve(rows.size());
    size_t slot=0;
    for(const auto& row:rows){
        int target=row.type?0:spTargets.at(slot++);
        compact.push_back({SpKey(&row),row.bpm,row.type,row.jump,row.level,target});
    }
    return compact;
}
// A local beam can consume the A tracks too early, especially across locks.
// Construct a globally feasible A/B layout before harmonic refinement. The
// dynamic program charges one violation for each excess B and then minimizes
// changed slots. Preserve satisfied break endpoints and all fixed rows.
inline void SpRepairB(std::vector<PlannerRow>& rows,const std::vector<int>& targets,
                      const std::vector<bool>& selection,bool smooth,Progress& progress){
    using namespace wavecue::planner;
    auto songs=SpCompactRows(rows,targets);
    const auto order=identity(songs.size());
    const auto protect=protected_breaks(songs);
    const auto originalScore=score_order(songs,order,protect,true,smooth);
    if(!originalScore.bRuns)return;
    std::vector<unsigned char> fixed(rows.size(),0);
    for(size_t i=0;i<rows.size();++i)fixed[i]=rows[i].locked || !selection[i];
    for(size_t i=0;i<protect.size();++i)if(protect[i]){
        auto endpoints=break_neighbors(songs,order,i);
        if(endpoints.first>=0)fixed[endpoints.first]=fixed[endpoints.second]=1;
    }
    std::vector<int> slots;
    int totalB=0;
    for(size_t i=0;i<rows.size() && rows[i].type!=2;++i){
        if(rows[i].type || !known(songs[i].key))continue;
        slots.push_back(int(i));totalB+=songs[i].key.mode==L'B';
    }
    // Bounded memory even for exceptional catalogue imports.
    const size_t stride=4*(size_t(totalB)+1);
    if(!slots.size() || stride>32000000/(slots.size()+1))return;
    const int inf=0x3fffffff,weight=int(slots.size())+1;
    std::vector<int> prev(stride,inf),next(stride,inf);
    std::vector<unsigned char> trace((slots.size()+1)*stride,255);
    prev[0]=0;
    for(size_t i=0;i<slots.size();++i){
        if(progress.cancel.load())return;
        const int slot=slots[i],wasB=songs[slot].key.mode==L'B';
        std::fill(next.begin(),next.end(),inf);
        for(int b=0;b<=totalB && b<=int(i);++b)for(int run=0;run<4;++run){
            const int value=prev[4*b+run];if(value==inf)continue;
            for(int mode=0;mode<2;++mode){
                if((fixed[slot] && mode!=wasB) || b+mode>totalB)continue;
                const int nr=mode?std::min(run+1,3):0;
                const int val=value+(mode && run==3?weight:0)+(mode!=wasB);
                const size_t state=4*(b+mode)+nr;
                if(val<next[state]){
                    next[state]=val;trace[(i+1)*stride+state]=static_cast<unsigned char>(run);
                }
            }
        }
        prev.swap(next);
    }
    int run=0;
    for(int r=1;r<4;++r)if(prev[4*totalB+r]<prev[4*totalB+run])run=r;
    if(prev[4*totalB+run]==inf || prev[4*totalB+run]/weight>=originalScore.bRuns)return;
    std::vector<int> toA,toB;
    int b=totalB;
    for(size_t i=slots.size();i>0;--i){
        const int slot=slots[i-1],mode=run!=0;
        const int wasB=songs[slot].key.mode==L'B';
        if(mode!=wasB)(mode?toB:toA).push_back(slot);
        int prior=trace[i*stride+4*b+run];
        b-=mode;run=prior;
    }
    if(toA.size()!=toB.size())return;
    auto candidate=order;
    // Prefer exchanges at the same energy and Camelot number. Retain a
    // candidate only if protected transitions and Smooth are preserved.
    for(int a:toA){
        if(progress.cancel.load())return;
        size_t best=0;int bestCost=inf;
        for(size_t j=0;j<toB.size();++j){
            int z=toB[j];
            int cost=(smooth && songs[a].level!=songs[z].level?10000:0)
                +20*std::min(abs(songs[a].key.number-songs[z].key.number),
                             12-abs(songs[a].key.number-songs[z].key.number))
                +std::min(100,direct_tempo_gap(songs[a].bpm,songs[z].bpm))
                +(direct_tempo_gap(songs[a].bpm,songs[z].bpm)>20?3000:0);
            if(cost<bestCost){bestCost=cost;best=j;}
        }
        std::swap(candidate[a],candidate[toB[best]]);
        toB.erase(toB.begin()+best);
    }
    const auto score=score_order(songs,candidate,protect,true,smooth);
    if(score<originalScore){
        std::vector<PlannerRow> result;result.reserve(rows.size());
        for(int i:candidate)result.push_back(std::move(rows[i]));
        rows=std::move(result);
    }
}
inline void SpRefineAcrossLocks(std::vector<PlannerRow>& spRows,const std::vector<PlannerRow>& original,
                         const std::vector<bool>& selection,const std::vector<int>& spTargets,
                         bool spGoofy,bool spSmooth,Progress& progress) {
    if(original.size()!=spRows.size()) return;
    const auto before=SpCompactRows(original,spTargets), seed=SpCompactRows(spRows,spTargets);
    const auto protectedBreaks=wavecue::planner::protected_breaks(before);
    std::vector<unsigned char> movable(spRows.size(),0);
    for(size_t i=0;i<original.size() && original[i].type!=2;++i)
        movable[i]=original[i].type==0 && !original[i].locked && selection[i];
    const size_t budget=std::min<size_t>(16000,std::max<size_t>(100,3000000/std::max<size_t>(1,original.size())));
    auto observer=[&](int start){
        return [&,start](size_t used,size_t total){
            progress.percent.store(start+int(14*used/std::max<size_t>(1,total)));
            return !progress.cancel.load();
        };
    };
    progress.stage.store(1);
    auto fromBeam=wavecue::planner::refine_order(seed,movable,protectedBreaks,spGoofy,budget,spSmooth,observer(70));
    if(progress.cancel.load())return;
    progress.stage.store(2);
    auto fromOriginal=wavecue::planner::refine_order(before,movable,protectedBreaks,spGoofy,budget,spSmooth,observer(85));
    if(progress.cancel.load())return;
    const bool useOriginal=fromOriginal.score<fromBeam.score;
    const auto& source=useOriginal?original:spRows;
    const auto& order=useOriginal?fromOriginal.order:fromBeam.order;
    std::vector<PlannerRow> result;result.reserve(source.size());
    for(int i:order) result.push_back(source[i]);
    spRows=std::move(result);
}
inline std::vector<PlannerRow> Compute(const std::vector<PlannerRow>& original,
                                const std::vector<int>& spTargets,const std::vector<bool>& selection,
                                bool selectionOnly,bool spGoofy,bool spSmooth,Progress& progress) {
    auto spRows=original;
    for(size_t i=0;i<spRows.size() && spRows[i].type!=2;++i)
        if(!spRows[i].type && !spRows[i].locked && selection[i])++progress.total;
    const auto positions=SpCompactRows(spRows,spTargets);
    // Seed the search with the existing local beam pass. Fixed positions
    // remain intact; later refinement may exchange songs across locks.
    int start=0;
    while(start<(int)spRows.size()) {
        if(progress.cancel.load())return {};
        if(spRows[start].type==2) break; // reserve is not sorted
        if(spRows[start].type==1) {
            ++start;continue;
        }
        if(spRows[start].locked) {
            ++start;continue;
        }
        int finish=start;
        while(finish<(int)spRows.size() && spRows[finish].type==0 &&
              !spRows[finish].locked) ++finish;
        std::vector<int> slots;
        for(int i=start;i<finish;++i) if(selection[i]) {
            slots.push_back(i);
        }
        // Each contiguous selection is optimized separately. Unselected
        // tracks within the same unlocked section stay fixed and become
        // possible entry/exit anchors for adjacent selected runs.
        int cursor=0;
        while(cursor<(int)slots.size()) {
            int last=cursor+1;
            while(last<(int)slots.size() && slots[last]==slots[last-1]+1)
                ++last;
            const int firstSlot=slots[cursor], lastSlot=slots[last-1];
            std::vector<PlannerRow> run;
            run.reserve(last-cursor);
            for(int j=cursor;j<last;++j) run.push_back(spRows[slots[j]]);
            const PlannerRow* before=SpNeighbourKey(spRows,firstSlot-1,-1);
            // Exit is optional. An immediately following unknown/silent
            // track or the end of the playlist is NOT a target to chase.
            // Unlike the entry lookup, do not skip over unknown tracks to
            // impose a distant harmonic endpoint.
            const PlannerRow* after=nullptr;
            if(lastSlot+1<(int)spRows.size()) {
                const PlannerRow& next=spRows[lastSlot+1];
                if(next.type==0 && SpNumber(next.key)>0)
                    after=&next;
            }
            const PlannerRow* beforeTempo=SpNeighbourBpm(spRows,firstSlot-1,-1);
            const SpBreakConstraint forced=SpBreakBeforeRun(spRows,firstSlot);
            // The marker's predecessor is the real harmonic starting point,
            // even though the marker separates the two sorted sections.
            if(forced.anchor) before=forced.anchor;
            const int repetitions=spGoofy && before ? SpPriorRepeatCount(spRows,firstSlot,SpNumber(before->key)) : 0;
            std::vector<int> targets;
            for(int j=cursor;j<last;++j) targets.push_back(positions[slots[j]].target);
            auto nearby=[&](int i,int step,bool target=false){
                if(spSmooth)for(;i>=0 && i<int(spRows.size());i+=step){
                    if(spRows[i].type==2)break;
                    if(!spRows[i].type && spRows[i].level)return target?positions[i].target:spRows[i].level;
                }
                return 0;
            };
            const auto optimized=SpBeamOrder(run,before,after,beforeTempo,forced,spGoofy,repetitions,targets,
                nearby(firstSlot-1,-1),nearby(lastSlot+1,1),nearby(lastSlot+1,1,true),
                SpAdjacentBCount(spRows,firstSlot-1,-1),SpAdjacentBCount(spRows,lastSlot+1,1),
                spSmooth,progress);
            if(progress.cancel.load())return {};
            for(int j=cursor;j<last;++j)
                spRows[slots[j]]=optimized[j-cursor];
            cursor=last;
        }
        start=finish;
    }
    if(spGoofy)SpRepairB(spRows,spTargets,selection,spSmooth,progress);
    SpRefineAcrossLocks(spRows,original,selection,spTargets,spGoofy,spSmooth,progress);
    if(progress.cancel.load())return {};
    if(!selectionOnly) {
        // When the final active section has no fixed anchors after it,
        // unscanned tracks at its tail become the reserve. This cannot shift
        // any locked row or manually positioned transition.
        int end=(int)spRows.size();
        for(int i=0;i<(int)spRows.size();++i)
            if(spRows[i].type==2) {end=i;break;}
        int fixed=-1;
        for(int i=0;i<end;++i)
            if(spRows[i].type!=0 || spRows[i].locked) fixed=i;
        int firstUnknown=end;
        while(firstUnknown>fixed+1 && firstUnknown>0 &&
              spRows[firstUnknown-1].type==0 &&
              SpNumber(spRows[firstUnknown-1].key)<0 &&
              !spRows[firstUnknown-1].locked)
            --firstUnknown;
        if(firstUnknown<end) {
            if(end==(int)spRows.size()) {
                PlannerRow divider;divider.type=2;
                spRows.insert(spRows.begin()+firstUnknown,divider);
            } else if(!spRows[end].locked) {
                // Move an existing unlocked divider upward, preserving all
                // song order within both the reserve and active section.
                PlannerRow divider=std::move(spRows[end]);
                spRows.erase(spRows.begin()+end);
                spRows.insert(spRows.begin()+firstUnknown,std::move(divider));
            }
        }
    }
    progress.percent.store(100);
    return spRows;
}
}

