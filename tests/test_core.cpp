#include "../src/core.hpp"
#include "../src/planner_search.hpp"
#include <cstdlib>
#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed: " #expr << " at line " << __LINE__ << '\n'; return EXIT_FAILURE; } } while (false)
#include <iostream>
int main() {
    using namespace wavecue;
    // Playback owns its analysis even when both panels want the same file.
    CHECK(next_wave_queue(false, false) == WaveQueue::None);
    CHECK(next_wave_queue(true, false) == WaveQueue::Selected);
    CHECK(next_wave_queue(false, true) == WaveQueue::Playing);
    CHECK(next_wave_queue(true, true) == WaveQueue::Playing);
    CHECK(selected_wave_owner(true, true) == WaveQueue::Playing);
    CHECK(selected_wave_owner(false, true) == WaveQueue::Selected);
    CHECK(selected_wave_owner(true, false) == WaveQueue::Selected);
    Cues c;
    CHECK(add_mark(c, 2000, 30000));
    CHECK(add_mark(c, 1000, 30000));
    CHECK(!add_mark(c, 1004, 30000));
    CHECK((c.marks == std::vector<int64_t>{1000, 2000}));
    CHECK(set_start(c, 1500, 30000));
    CHECK(set_end(c, 25000, 30000));
    CHECK(!set_start(c, 26000, 30000));
    CHECK(!set_end(c, 1000, 30000));
    CHECK(valid_range(c, 30000));
    CHECK(clamp_ms(40000, 30000) == 30000);
    CHECK(path_hash(L"C:\\Music\\TRACK.mp3") == path_hash(L"c:\\music\\track.mp3"));
    CHECK(!valid_range(c, 20000));
    CHECK(!set_end(c, 1500, 30000));
    CHECK(clamp_ms(-20, 30000) == 0);
    CHECK(!add_mark(c, -1, 30000));
    CHECK(!add_mark(c, 30001, 30000));
    c.marks = {2000, 1000, 2000};
    tidy(c);
    CHECK((c.marks == std::vector<int64_t>{1000, 2000}));
    Cues cut; cut.auto_apply = true; cut.start_ms = 10000; cut.end_ms = 70000;
    const auto full = playlist_timing(120000, Cues{}, true);
    const auto cropped = playlist_timing(100000, cut, true);
    CHECK(cropped.full_ms == 90000 && cropped.played_ms == 60000);
    CHECK(playlist_timing(100000, cut, false).played_ms == 100000);
    CHECK(playlist_timing(50000, cut, true).played_ms == 50000); // stale cue
    // A scheduled crossfade can exceed the nominal output buffer. The
    // buffer only limits the residual manual-stop fade.
    const auto fades = playlist_fades(12000, 5555, 5555);
    const auto fade = fades.natural_ms;
    CHECK(fade == 12000 && fades.stop_ms == 5555);
    CHECK(playlist_fades(0, 0, 5555).natural_ms == 0);
    CHECK(playlist_fades(12000, 8000, 5555).stop_ms == 5555);
    CHECK(playlist_total_ms({}, fade, 5555) == 0);
    CHECK(playlist_total_ms({full}, fade, 5555) == 120000);
    CHECK(playlist_total_ms({full, full}, fade, 5555) == 228000);
    CHECK(playlist_total_ms({cropped, full}, fade, 5555) == 180000);
    CHECK(playlist_total_ms({full, cropped}, fade, 5555) == 173555);
    CHECK(playlist_total_ms({cropped}, fade, 5555) == 65555);
    CHECK(playlist_total_ms({{120000, 118000}, full}, fade, 5555) == 228000);
    CHECK(playlist_total_ms({{120000, 118000}}, fade, 5555) == 120000);
    cut.auto_apply = false;
    CHECK(playlist_timing(100000, cut, true).played_ms == 100000);
    CHECK(playlist_total_ms({full, {}, full}, fade, 5555) == 240000);
    CHECK(playlist_total_ms({{1000, 1000}, {2000, 2000}}, fade, 5555) == 2000);
    CHECK(playlist_total_ms({full, full}, 0, 0) == 240000);

    // The visible transition rules and optimizer share the same scoring.
    {
        using namespace wavecue::planner;
        CHECK(harmonic_quality({2,L'A'},{1,L'A'})==2);
        CHECK(harmonic_quality({1,L'A'},{7,L'A'})==0);
        CHECK(tempo_quality(2,{1,L'A'},86,{2,L'A'},172)==1);
        CHECK(tempo_quality(2,{1,L'A'},120,{8,L'A'},165)==2);
        // Every unlocked song is isolated between fixed slots. Solving
        // this requires exchanging songs across locks, not sorting runs.
        std::vector<Song> songs={
            {{8,L'A'},120},{{1,L'A'},120},{{2,L'A'},120},
            {{8,L'A'},120},{{9,L'A'},120}};
        std::vector<unsigned char> movable={1,0,1,0,1};
        const auto protect=protected_breaks(songs);
        const auto original=score_order(songs,identity(songs.size()),protect,false);
        CHECK(original.red==2);
        const auto result=refine_order(songs,movable,protect,false,5000);
        CHECK(result.score.red==0);
        CHECK(result.order[1]==1 && result.order[3]==3);
        auto sorted=result.order;
        std::sort(sorted.begin(),sorted.end());
        CHECK(sorted==identity(songs.size()));

        // Explicit break and reserve stay fixed. A previously satisfied
        // break must remain satisfied; unselected slots stay unchanged.
        songs={{{8,L'A'},120},{{1,L'A'},120},{{2,L'A'},120},
               {{8,L'A'},120},{{9,L'A'},120},{{},-1,1,2},
               {{11,L'A'},120},{{2,L'A'},120},{{10,L'A'},120},
               {{},-1,2,0},{{3,L'A'},120}};
        movable={1,0,1,0,1,0,1,1,0,0,1};
        const auto p=protected_breaks(songs);
        CHECK(p[5]==1);
        const auto r=refine_order(songs,movable,p,false,5000);
        CHECK(r.score.protectedBroken==0);
        CHECK(r.order[1]==1 && r.order[3]==3 && r.order[5]==5);
        CHECK(r.order[8]==8 && r.order[9]==9 && r.order[10]==10);
        for(int i=0;i<5;++i) CHECK(r.order[i]<5);
        for(int i=6;i<9;++i) CHECK(r.order[i]>=6 && r.order[i]<9);
        CHECK(!(score_order(songs,identity(songs.size()),p,false)<r.score));
        // Incompatible consecutive locked songs cannot be repaired.
        const auto fixed=refine_order(songs,std::vector<unsigned char>(songs.size(),0),p,true,5000);
        CHECK(fixed.order==identity(songs.size()));
    }
    std::cout << "Tests du noyau reussis.\n";
}
