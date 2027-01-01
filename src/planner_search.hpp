#pragma once
#include <algorithm>
#include <functional>
#include <cstdint>
#include <cstddef>
#include <initializer_list>
#include <utility>
#include <tuple>
#include <vector>

namespace wavecue::planner {

struct Key {
    int number = -1;
    wchar_t mode = 0;
};
inline bool known(Key key) { return key.number >= 1 && key.number <= 12; }
inline int advance(int number, int shift) {
    return ((number - 1 + shift % 12 + 12) % 12) + 1;
}
inline bool break_matches(Key a, Key b, int jump) {
    return known(a) && known(b) && a.mode == b.mode && b.number == advance(a.number, jump);
}

// Shared by the displayed transition colors and the global optimizer.
inline int harmonic_quality(Key a, Key b, int jump = 0) {
    if (!known(a) || !known(b)) return -1;
    const int goal = advance(a.number, jump);
    const bool same = a.mode == b.mode;
    if (jump != 0 && b.number == goal && same) return 2;
    if (jump == 0 && same) {
        for (int shift : {0, 1, -1, 2, 7, -2})
            if (b.number == advance(a.number, shift)) return 2;
    }
    if (jump == 0 && b.number == a.number) return 2;
    if (jump == 0 && !same) {
        for (int shift : {1, -1, 2, 7, -2})
            if (b.number == advance(a.number, shift)) return 1;
    }
    const int distance = std::min((b.number - goal + 12) % 12,
                                  (goal - b.number + 12) % 12);
    return distance <= 1 ? 1 : 0;
}

inline int tempo_gap(int a, int b, int* adjustment = nullptr) {
    if (adjustment) *adjustment = 0;
    if (a <= 0 || b <= 0) return 0;
    const int direct = a > b ? a-b : b-a;
    if (direct <= 20) return direct;
    int best = direct, rank = 0;
    const int aa[] = {a,a/2,a*2}, bb[] = {b,b/2,b*2};
    const int order[][2] = {{0,1},{0,2},{1,0},{2,0},{1,1},{1,2},{2,1},{2,2}};
    for (const auto& pair : order) {
        const int x = pair[0], y = pair[1];
        if (aa[x] <= 0 || bb[y] <= 0) continue;
        const int diff = aa[x] > bb[y] ? aa[x]-bb[y] : bb[y]-aa[x];
        if (diff <= 20 && (best > 20 || diff+3*(x+y) < best+3*rank)) {
            best = diff; rank = x+y;
        }
    }
    if (adjustment) *adjustment = rank;
    return best;
}

inline int tempo_quality(int harmonic, Key localPrevious, int previousBpm,
                         Key current, int currentBpm) {
    if (harmonic != 2 || previousBpm <= 0 || currentBpm <= 0) return harmonic;
    int adjustment = 0;
    const int gap = tempo_gap(previousBpm, currentBpm, &adjustment);
    if (adjustment > 0) return 1;
    if (known(localPrevious) && current.number == advance(localPrevious.number, 7))
        return harmonic;
    return gap > 20 ? 1 : harmonic;
}

// Preserve the established automatic harmonic preferences as a tie-breaker.
inline int transition_cost(Key a, Key b) {
    if (!known(a) || !known(b)) return 0;
    const bool same = a.mode == b.mode;
    if (same && b.number == a.number) return 0;
    if (b.number == a.number) return 6;
    if (same && b.number == advance(a.number,1)) return 12;
    if (same && b.number == advance(a.number,2)) return 26;
    if (same && b.number == advance(a.number,7)) return 40;
    if (same && b.number == advance(a.number,-2)) return 54;
    if (!same && b.number == advance(a.number,1)) return 72;
    if (!same && b.number == advance(a.number,2)) return 86;
    if (!same && b.number == advance(a.number,7)) return 92;
    if (!same && b.number == advance(a.number,-2)) return 104;
    if (!same && b.number == advance(a.number,-1)) return 116;
    return 145;
}

inline int tempo_cost(int a, int b, Key keyFrom, Key keyTo) {
    if (a <= 0 || b <= 0) return 0;
    int adjustment = 0;
    const int gap = tempo_gap(a,b,&adjustment);
    if (known(keyFrom) && known(keyTo) && keyTo.number == advance(keyFrom.number,7))
        return (gap <= 20 ? gap/5 : 5) + adjustment*3;
    if (gap <= 15) return gap/5 + adjustment*3;
    if (gap <= 20) return 3+(gap-15)*2+adjustment*3;
    return 13+std::min(160,(gap-20)*4);
}

// Goofy should avoid abrupt changes in the BPM actually displayed and
// chosen by the DJ. This is a soft planning preference, separate from
// harmonic colors, half/double-time compatibility and explicit breaks.
inline int direct_tempo_gap(int a,int b){
    if(a<=0 || b<=0)return 0;
    return a>b?a-b:b-a;
}
inline void goofy_tempo_step(int a,int b,int& jumps,int& excess){
    const int gap=direct_tempo_gap(a,b);
    if(gap>20){++jumps;excess+=gap-20;}
}

inline int goofy_cost(int previous,int current,int repetitions) {
    if (previous < 1 || current < 1) return 0;
    if (previous == current) {
        if (repetitions >= 3) return 1200;
        if (repetitions == 2) return 240;
        return 18;
    }
    if (repetitions >= 2 && (current == advance(previous,2) ||
                             current == advance(previous,7))) return -68;
    return current == advance(previous,1) ? -12 : 0;
}

struct Song {
    Key key;
    int bpm = -1;
    int type = 0; // 0 song, 1 explicit break, 2 reserve boundary
    int jump = 0;
    int level=0, target=0;
};

inline int energy_error(int level,int target) {
    if(!target) return 0;
    const int delta=level ? level-target : 1;
    return delta*delta;
}
// Only a measured Medium bridges opposite extremes. Unknowns and markers
// are transparent, so an unanalysed song cannot hide a jump.
inline int smooth_step(int& previous,int level,int target) {
    if(!level)return 0;
    int jump=(previous==1 && level==3)||(previous==3 && level==1);
    previous=level;
    // A matched explicit target authorizes this arrival only.
    return target==level ? 0 : jump;
}
struct Score {
    int protectedBroken = 0, broken = 0, red = 0, goofyRuns = 0, yellow = 0;
    int64_t weight = 0;
    int harmonicYellow=0, energyError=0, jumps=0, bRuns=0;
    int targetBreaks=0, targetMisses=0;
    int64_t modeMix=0;
    int tempoJumps=0,tempoExcess=0;
};
inline bool operator<(const Score& a, const Score& b) {
    // Manual break directives are protected. Then honour requested positions,
    // before optimizing the remaining musical preferences. With no targets
    // these new fields are zero: the established sort is unchanged.
    return std::tie(a.protectedBroken,a.targetBreaks,a.targetMisses,a.energyError,a.jumps,a.broken,a.bRuns,a.red,a.goofyRuns,a.harmonicYellow,a.tempoJumps,a.tempoExcess,a.modeMix,a.yellow,a.weight) <
           std::tie(b.protectedBroken,b.targetBreaks,b.targetMisses,b.energyError,b.jumps,b.broken,b.bRuns,b.red,b.goofyRuns,b.harmonicYellow,b.tempoJumps,b.tempoExcess,b.modeMix,b.yellow,b.weight);
}

inline std::vector<int> identity(size_t n) {
    std::vector<int> order; order.reserve(n);
    for (size_t i=0;i<n;++i) order.push_back(static_cast<int>(i));
    return order;
}

// Exactly the adjacent analysed tracks used by the visible BREAK status.
inline std::pair<int,int> break_neighbors(const std::vector<Song>& songs,
                                           const std::vector<int>& order,size_t i) {
    if (i == 0 || i+1 >= order.size() || songs[order[i]].type != 1) return {-1,-1};
    size_t p=i-1, q=i+1;
    while (p>0 && songs[order[p]].type==0 && !known(songs[order[p]].key)) --p;
    while (q<order.size() && songs[order[q]].type==0 && !known(songs[order[q]].key)) ++q;
    if (q>=order.size() || songs[order[p]].type!=0 || songs[order[q]].type!=0 ||
        !known(songs[order[p]].key) || !known(songs[order[q]].key)) return {-1,-1};
    return {static_cast<int>(p),static_cast<int>(q)};
}

inline bool satisfied_break(const std::vector<Song>& songs,const std::vector<int>& order,size_t i) {
    const auto endpoints=break_neighbors(songs,order,i);
    return endpoints.first>=0 && break_matches(songs[order[endpoints.first]].key,
        songs[order[endpoints.second]].key,songs[order[i]].jump);
}

inline std::vector<unsigned char> protected_breaks(const std::vector<Song>& songs) {
    const auto order=identity(songs.size());
    std::vector<unsigned char> protect(songs.size(),0);
    for (size_t i=0;i<songs.size() && songs[i].type!=2;++i)
        if (songs[i].type==1 && satisfied_break(songs,order,i)) protect[i]=1;
    return protect;
}

// Unknown keys and transition markers do not interrupt a known B sequence.
inline int goofy_b_step(int& consecutive, Key key) {
    if(!known(key))return 0;
    if(key.mode!=L'B'){consecutive=0;return 0;}
    return ++consecutive>3?1:0;
}
// Prefer distributing the available major/minor modes across the set.
// A one-song tolerance preserves natural groups and harmonic freedom.
// Penalize a third B lightly when enough A tracks are available, without
// forcing a fixed alternation or changing the hard three-B preference.
inline int64_t goofy_mix_step(int& seen,int& seenB,int total,int totalB,Key key,int consecutiveB){
    if(!known(key) || total<=0)return 0;
    ++seen;if(key.mode==L'B')++seenB;
    if(totalB<=0 || totalB>=total)return 0;
    int64_t drift=int64_t(seenB)*total-int64_t(seen)*totalB;
    if(drift<0)drift=-drift;
    const int64_t excess=std::max<int64_t>(0,drift-total);
    const int64_t spread=(8*excess+total-1)/total;
    const int third=(key.mode==L'B' && consecutiveB==3 && 3LL*totalB<2LL*total)?2:0;
    return spread+third;
}
// Score the complete active playlist, including both sides of locked rows.
inline Score score_order(const std::vector<Song>& songs,const std::vector<int>& order,
                         const std::vector<unsigned char>& protect,bool goofy,bool smooth=false) {
    Score result;
    int previousLevel=0;
    bool requested=false;
    int total=0,totalB=0,seen=0,seenB=0;
    if(goofy)for(const auto& row:songs){
        if(row.type==2)break;
        if(!row.type && known(row.key)){++total;totalB+=row.key.mode==L'B';}
    }
    Key previous{}, localPrevious{};
    int previousBpm=-1, jump=0, repetitions=0, consecutiveB=0;
    for (size_t i=0;i<order.size();++i) {
        const auto& row=songs[order[i]];
        if(smooth && !row.type)result.jumps+=smooth_step(previousLevel,row.level,songs[i].target);
        // Targets stay with positions, levels travel with audio.
        if(!row.type && songs[i].target){
            requested=true;
            result.targetMisses+=row.level!=songs[i].target;
            result.energyError+=energy_error(row.level,songs[i].target);
        }
        if (row.type==2) break;
        if (row.type==1) {
            if (!satisfied_break(songs,order,i)) {
                ++result.broken;
                if (i<protect.size() && protect[i]) ++result.protectedBroken;
            }
            jump=row.jump; localPrevious={}; previousBpm=-1; repetitions=0;
            continue;
        }
        if(goofy)goofy_tempo_step(previousBpm,row.bpm,result.tempoJumps,result.tempoExcess);
        if (known(row.key)) {
            if(goofy){
                result.bRuns+=goofy_b_step(consecutiveB,row.key);
                result.modeMix+=goofy_mix_step(seen,seenB,total,totalB,row.key,consecutiveB);
            }
            const int harmonic=harmonic_quality(previous,row.key,jump);
            if(harmonic==1)++result.harmonicYellow;
            const int quality=tempo_quality(harmonic,
                localPrevious,previousBpm,row.key,row.bpm);
            if (quality==0) ++result.red;
            else if (quality==1) ++result.yellow;
            if (known(localPrevious)) {
                result.weight+=transition_cost(localPrevious,row.key);
                if (goofy) {
                    result.weight+=goofy_cost(localPrevious.number,row.key.number,repetitions);
                    if (localPrevious.number==row.key.number && repetitions>=3) ++result.goofyRuns;
                }
            }
            result.weight+=tempo_cost(previousBpm,row.bpm,localPrevious,row.key);
            repetitions=(known(localPrevious) && localPrevious.number==row.key.number)
                ? repetitions+1 : 1;
            previous=row.key; localPrevious=row.key; jump=0;
        }
        if (row.bpm>0) previousBpm=row.bpm;
    }
    // Preserve the original combined yellow count for unplanned sets.
    if(!requested) result.harmonicYellow=0;
    else result.targetBreaks=result.broken;
    return result;
}

// Locks, unselected rows and explicit break markers are all fixed
// positions, not walls. Only End of Playlist excludes songs from the
// active exchange pool. Existing valid break directives are protected
// by the first component of Score on every candidate.
inline std::vector<int> movable_slots(const std::vector<Song>& songs,
                                       const std::vector<unsigned char>& movable) {
    std::vector<int> slots;
    for (size_t i=0;i<songs.size();++i) {
        if (songs[i].type==2) break;
        if (songs[i].type==0 && i<movable.size() && movable[i] && known(songs[i].key))
            slots.push_back(static_cast<int>(i));
    }
    return slots;
}

inline int key_bucket(Key key) {
    if (!known(key) || (key.mode!=L'A' && key.mode!=L'B')) return -1;
    return key.number-1+(key.mode==L'B'?12:0);
}

struct RefinedOrder {
    std::vector<int> order;
    Score score;
};

// Best-improvement local search on all movable slots, with swaps and
// relocations across fixed anchors. Three-way cycles escape some swap
// minima. A strict work budget keeps the synchronous UI operation bounded.
inline RefinedOrder refine_order(const std::vector<Song>& songs,
                                 const std::vector<unsigned char>& movable,
                                 const std::vector<unsigned char>& protect,
                                 bool goofy, size_t budget,bool smooth=false,
                                 const std::function<bool(size_t,size_t)>& progress={}) {
    const size_t initialBudget=budget;
    if(progress && !progress(0,initialBudget))budget=0;
    auto order=identity(songs.size());
    Score current=score_order(songs,order,protect,goofy,smooth);
    const auto slots=movable_slots(songs,movable);
    std::vector<unsigned char> available(songs.size(),0);
    for (int slot:slots) available[slot]=1;
    // Endpoints are fixed analysed positions for this refinement; only
    // the songs occupying them change.
    struct Break { int before, after, jump; };
    std::vector<Break> breaks;
    auto targetAvailable=available;
    for (size_t i=0;i<songs.size() && songs[i].type!=2;++i) {
        if (songs[i].type!=1) continue;
        const auto p=break_neighbors(songs,order,i);
        if(p.first>=0)targetAvailable[p.first]=targetAvailable[p.second]=0;
        if (p.first>=0 && available[p.first] && available[p.second])
            breaks.push_back({p.first,p.second,songs[i].jump});
    }
    // Seed all feasible energy assignments across locked/selected runs.
    // Never displace an already matched target, and leave break endpoints
    // to the coordinated harmonic search below. This avoids spending the
    // entire local-search budget on targets scattered through a large set.
    if(budget && current.targetMisses){
        auto seeded=order;
        for(int slot:slots){
            if(!targetAvailable[slot] || !songs[slot].target ||
                songs[seeded[slot]].level==songs[slot].target)continue;
            int best=-1,rank=3;
            for(int donor:slots){
                if(!targetAvailable[donor] || donor==slot ||
                   songs[seeded[donor]].level!=songs[slot].target ||
                   songs[donor].target==songs[seeded[donor]].level)continue;
                const int preference=songs[donor].target==songs[seeded[slot]].level?0:
                    !songs[donor].target?1:2;
                if(preference<rank){best=donor;rank=preference;if(!rank)break;}
            }
            if(best>=0)std::swap(seeded[slot],seeded[best]);
        }
        const auto score=score_order(songs,seeded,protect,goofy,smooth);
        if(score<current){order=std::move(seeded);current=score;}
    }
    for (int pass=0;pass<12 && budget>0;++pass) {
        auto best=order;
        Score bestScore=current;
        auto candidate=order;
        const auto evaluate=[&] {
            if (!budget) return;
            --budget;
            if(progress && ((initialBudget-budget)%64==0 || !budget) &&
               !progress(initialBudget-budget,initialBudget)){
                budget=0;return;
            }
            const auto score=score_order(songs,candidate,protect,goofy,smooth);
            if (score<bestScore) { bestScore=score; best=candidate; }
        };
        // A satisfied jump can require replacing BOTH neighbours at once.
        // Testing only one at a time would temporarily break the marker,
        // preventing the optimizer from finding another valid pair.
        // Reserve a bounded share of the work for coordinated exchanges.
        if (!breaks.empty() && (current.targetMisses>0 || current.jumps>0 || current.red>0 || current.broken>0 || current.bRuns>0 || current.yellow>0)) {
            std::vector<int> buckets[24];
            for (int slot:slots) {
                const int bucket=key_bucket(songs[order[slot]].key);
                if (bucket>=0) buckets[bucket].push_back(slot);
            }
            size_t pairBudget=std::min(budget,std::max<size_t>(1,budget/4));
            for (const auto& marker:breaks) {
                for (int p:slots) {
                    if (!pairBudget || !budget) break;
                    if (p==marker.before || p==marker.after) continue;
                    const Key left=songs[order[p]].key;
                    const int target=key_bucket({advance(left.number,marker.jump),left.mode});
                    if (target<0) continue;
                    for (int q:buckets[target]) {
                        if (!pairBudget || !budget) break;
                        if (q==p || q==marker.before || q==marker.after) continue;
                        std::swap(candidate[marker.before],candidate[p]);
                        std::swap(candidate[marker.after],candidate[q]);
                        evaluate();
                        --pairBudget;
                        std::swap(candidate[marker.after],candidate[q]);
                        std::swap(candidate[marker.before],candidate[p]);
                    }
                }
                if (!pairBudget || !budget) break;
            }
        }
        // Try exchanges across all fixed positions. When the budget is
        // limited, repair overlong B runs, then visit endpoints of abrupt
        // BPM changes even if they occur near the end of a large set.
        auto swapSlots=slots;
        if(goofy && (current.bRuns || current.tempoJumps)){
            std::vector<int> severity(order.size(),0);
            int previous=-1;
            std::vector<int> bSequence;
            for(size_t i=0;i<order.size();++i){
                const auto& row=songs[order[i]];
                if(row.type==2)break;
                if(row.type==1){previous=-1;continue;}
                if(current.bRuns && known(row.key)){
                    if(row.key.mode==L'B'){
                        bSequence.push_back(int(i));
                        if(bSequence.size()>3)for(int at:bSequence)severity[at]=10000+int(bSequence.size());
                    }else bSequence.clear();
                }
                if(row.bpm<=0)continue;
                if(previous>=0){
                    const int gap=direct_tempo_gap(songs[order[previous]].bpm,row.bpm);
                    if(gap>20){
                        severity[previous]=std::max(severity[previous],gap);
                        severity[i]=std::max(severity[i],gap);
                    }
                }
                previous=int(i);
            }
            std::stable_sort(swapSlots.begin(),swapSlots.end(),[&](int a,int b){return severity[a]>severity[b];});
        }
        // First visit unmatched target slots, even if near the playlist tail.
        if(current.targetMisses)std::stable_partition(swapSlots.begin(),swapSlots.end(),[&](int at){
            return songs[at].target && songs[order[at]].level!=songs[at].target;
        });
        for (size_t i=0;i<swapSlots.size() && budget;++i) {
            for (size_t j=i+1;j<swapSlots.size() && budget;++j) {
                std::swap(candidate[swapSlots[i]],candidate[swapSlots[j]]);
                evaluate();
                std::swap(candidate[swapSlots[i]],candidate[swapSlots[j]]);
            }
        }
        // Multi-slot relocation: only movable positions participate.
        if ((bestScore.targetMisses>0 || bestScore.jumps>0 || bestScore.red>0 || bestScore.broken>0 || bestScore.bRuns>0 || bestScore.tempoJumps>0) && budget) {
            for (size_t i=0;i<slots.size() && budget;++i) {
                candidate=order;
                for (size_t j=i+1;j<slots.size() && budget;++j) {
                    std::swap(candidate[slots[j-1]],candidate[slots[j]]);
                    if (j>i+1) evaluate();
                }
                candidate=order;
                for (size_t j=i;j>0 && budget;--j) {
                    std::swap(candidate[slots[j]],candidate[slots[j-1]]);
                    if (j<i) evaluate();
                }
            }
            candidate=order;
        }
        // If trapped at a red/break local minimum, try three-way cycles.
        if (!(bestScore<current) && (current.targetMisses>0 || current.jumps>0 || current.red>0 || current.broken>0 || current.bRuns>0 || current.tempoJumps>0) && budget) {
            for (size_t i=0;i<slots.size() && budget;++i) {
                for (size_t j=i+1;j<slots.size() && budget;++j) {
                    for (size_t k=j+1;k<slots.size() && budget;++k) {
                        const int a=slots[i], b=slots[j], c=slots[k];
                        const int av=order[a], bv=order[b], cv=order[c];
                        candidate[a]=bv;candidate[b]=cv;candidate[c]=av;
                        evaluate();
                        candidate[a]=cv;candidate[b]=av;candidate[c]=bv;
                        evaluate();
                        candidate[a]=av;candidate[b]=bv;candidate[c]=cv;
                    }
                }
            }
        }
        if (!(bestScore<current)) break;
        order=std::move(best); current=bestScore;
    }
    return {std::move(order),current};
}

} // namespace wavecue::planner


