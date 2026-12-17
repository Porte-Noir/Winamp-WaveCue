#pragma once
#include <algorithm>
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
};

struct Score {
    int protectedBroken = 0, broken = 0, red = 0, goofyRuns = 0, yellow = 0;
    int64_t weight = 0;
};
inline bool operator<(const Score& a, const Score& b) {
    return std::tie(a.protectedBroken,a.broken,a.red,a.goofyRuns,a.yellow,a.weight) <
           std::tie(b.protectedBroken,b.broken,b.red,b.goofyRuns,b.yellow,b.weight);
}

inline std::vector<int> identity(size_t n) {
    std::vector<int> order; order.reserve(n);
    for (size_t i=0;i<n;++i) order.push_back(static_cast<int>(i));
    return order;
}

// Exactly the adjacent analysed tracks used by the visible BREAK status.
inline bool satisfied_break(const std::vector<Song>& songs,const std::vector<int>& order,size_t i) {
    if (i == 0 || i+1 >= order.size() || songs[order[i]].type != 1) return false;
    size_t p=i-1, q=i+1;
    while (p>0 && songs[order[p]].type==0 && !known(songs[order[p]].key)) --p;
    while (q<order.size() && songs[order[q]].type==0 && !known(songs[order[q]].key)) ++q;
    if (q>=order.size() || songs[order[p]].type!=0 || songs[order[q]].type!=0) return false;
    return break_matches(songs[order[p]].key,songs[order[q]].key,songs[order[i]].jump);
}

inline std::vector<unsigned char> protected_breaks(const std::vector<Song>& songs) {
    const auto order=identity(songs.size());
    std::vector<unsigned char> protect(songs.size(),0);
    for (size_t i=0;i<songs.size() && songs[i].type!=2;++i)
        if (songs[i].type==1 && satisfied_break(songs,order,i)) protect[i]=1;
    return protect;
}

// Score the complete active playlist, including both sides of locked rows.
inline Score score_order(const std::vector<Song>& songs,const std::vector<int>& order,
                         const std::vector<unsigned char>& protect,bool goofy) {
    Score result;
    Key previous{}, localPrevious{};
    int previousBpm=-1, jump=0, repetitions=0;
    for (size_t i=0;i<order.size();++i) {
        const auto& row=songs[order[i]];
        if (row.type==2) break;
        if (row.type==1) {
            if (!satisfied_break(songs,order,i)) {
                ++result.broken;
                if (i<protect.size() && protect[i]) ++result.protectedBroken;
            }
            jump=row.jump; localPrevious={}; previousBpm=-1; repetitions=0;
            continue;
        }
        if (known(row.key)) {
            const int quality=tempo_quality(harmonic_quality(previous,row.key,jump),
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
    return result;
}

// Locks and unselected rows are fixed slots, not walls. Explicit breaks
// and the reserve are the only boundaries between exchangeable groups.
// Unanalysed songs stay where the original beam pass put them.
inline std::vector<std::vector<int>> movable_groups(const std::vector<Song>& songs,
                                                     const std::vector<unsigned char>& movable) {
    std::vector<std::vector<int>> groups(1);
    for (size_t i=0;i<songs.size();++i) {
        if (songs[i].type==2) break;
        if (songs[i].type==1) {
            if (!groups.back().empty()) groups.emplace_back();
        } else if (i<movable.size() && movable[i] && known(songs[i].key))
            groups.back().push_back(static_cast<int>(i));
    }
    return groups;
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
                                 bool goofy, size_t budget) {
    auto order=identity(songs.size());
    Score current=score_order(songs,order,protect,goofy);
    const auto groups=movable_groups(songs,movable);
    for (int pass=0;pass<12 && budget>0;++pass) {
        auto best=order;
        Score bestScore=current;
        auto candidate=order;
        const auto evaluate=[&] {
            if (!budget) return;
            --budget;
            const auto score=score_order(songs,candidate,protect,goofy);
            if (score<bestScore) { bestScore=score; best=candidate; }
        };
        // Try every pair first. Even an anchor surrounded by single
        // unlocked slots can now borrow a song from anywhere in its group.
        for (const auto& g:groups) {
            for (size_t i=0;i<g.size() && budget;++i) {
                for (size_t j=i+1;j<g.size() && budget;++j) {
                    std::swap(candidate[g[i]],candidate[g[j]]);
                    evaluate();
                    std::swap(candidate[g[i]],candidate[g[j]]);
                }
            }
        }
        // Multi-slot relocation: only movable positions participate.
        if ((bestScore.red>0 || bestScore.broken>0) && budget) {
            for (const auto& g:groups) {
                for (size_t i=0;i<g.size() && budget;++i) {
                    candidate=order;
                    for (size_t j=i+1;j<g.size() && budget;++j) {
                        std::swap(candidate[g[j-1]],candidate[g[j]]);
                        if (j>i+1) evaluate();
                    }
                    candidate=order;
                    for (size_t j=i;j>0 && budget;--j) {
                        std::swap(candidate[g[j]],candidate[g[j-1]]);
                        if (j<i) evaluate();
                    }
                }
            }
            candidate=order;
        }
        // If trapped at a red/break local minimum, try three-way cycles.
        if (!(bestScore<current) && (current.red>0 || current.broken>0) && budget) {
            for (const auto& g:groups) {
                for (size_t i=0;i<g.size() && budget;++i) {
                    for (size_t j=i+1;j<g.size() && budget;++j) {
                        for (size_t k=j+1;k<g.size() && budget;++k) {
                            const int a=g[i], b=g[j], c=g[k];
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
        }
        if (!(bestScore<current)) break;
        order=std::move(best); current=bestScore;
    }
    return {std::move(order),current};
}

} // namespace wavecue::planner
