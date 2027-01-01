#include "../src/early_diagnostics.hpp"
#include "../src/navigation.hpp"
#include "../src/control_v1.hpp"
#include "../src/preview_audio.hpp"
#include "../src/core.hpp"
#include "../src/planner_search.hpp"
#include <cstdlib>
#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed: " #expr << " at line " << __LINE__ << '\n'; return EXIT_FAILURE; } } while (false)
#include <iostream>
int main() {
    using namespace wavecue;
    {
        CueDiagnostic d{true,true,CueOutputSelection::DirectSound,16,false,1,5};
        CHECK(d.summary()==L"DirectSound v16   |   1/5 decoders attached");
        CHECK(std::wstring(d.decoder(true,true))==L"Attached");
        CHECK(std::wstring(d.decoder(false,true))==L"Not attached");
        CHECK(std::wstring(d.decoder(false,false))==L"Not loaded");
        d.outputAbi=17;
        d.attached=0;
        CHECK(d.output()==L"v17 / No decoder attached");
        d.attached=5;
        CHECK(d.output()==L"v17 / Active");
        d.master=false;
        CHECK(!d.ready() && d.output()==L"v17 / WaveCue Auto off");
        CHECK(std::wstring(d.decoder(true,true))==L"Inactive");
        d.master=true;
        d.selection=CueOutputSelection::Other;
        CHECK(!d.ready() && d.output()==L"Not selected");
        d.selection=CueOutputSelection::Unknown;
        CHECK(d.output()==L"Waiting for Winamp");
        d.selection=CueOutputSelection::DirectSound;
        d.outputAbi=0;
        CHECK(d.output()==L"Unavailable");
        d.waiting=true;
        CHECK(d.output()==L"Waiting for output");
        d.enabled=false;
        CHECK(d.output()==L"Disabled");
        CHECK(std::wstring(d.decoder(true,true))==L"Disabled");
    }
    CHECK(manualStartAction(0,true,1234,false,0)==StartAction::Ready);
    CHECK(manualStartAction(42000,true,42000,false,380)==StartAction::Ready);
    CHECK(manualStartAction(42000,false,42000,false,0)==StartAction::Seek);
    CHECK(manualStartAction(42000,true,-1,true,0)==StartAction::AwaitDecoder);
    CHECK(manualStartAction(42000,true,-1,true,350)==StartAction::Seek);
    CHECK(manualStartAction(42000,true,12000,false,0)==StartAction::Seek);
    CHECK(manualStartAction(42000,false,-1,false,0)==StartAction::Seek);
    CHECK(display_time(0)==L"0:00.0");
    CHECK(display_time(99)==L"0:00.0");
    CHECK(display_time(100)==L"0:00.1");
    CHECK(display_time(59999)==L"0:59.9");
    CHECK(display_time(60000)==L"1:00.0");
    CHECK(display_time(251872)==L"4:11.8");
    CHECK(display_time(3600123,true)==L"~01:00:00.1");
    CHECK(display_time(-1,true)==L"--:--:--.-");
    // A Winamp skin may own a different top-level window in the same process.
    CHECK(navigationForeground(42,42,false,false));
    CHECK(!navigationForeground(0,42,false,false));
    CHECK(!navigationForeground(17,42,false,false)); // Explorer
    CHECK(!navigationForeground(42,42,true,false));  // Planner, Catalogue, dialogs
    CHECK(!navigationForeground(42,42,false,true));  // menu or move/resize
    CHECK(!navigationForeground(42,42,true,true));
    // Exhaustive scope matrix: OFF is WaveCue-focused and hovered only;
    // ON retains foreground-wide routing, never routing an excluded tool.
    for (bool foreground : {false,true})
        for (bool outside : {false,true})
            for (bool focused : {false,true})
                for (bool hovered : {false,true}) {
                    const bool expected=foreground && (outside || (focused && hovered));
                    CHECK(navigationMouse(foreground,outside,focused,hovered)==expected);
                }
    const auto silent=cursorState(false,1200,2300,3400,-1);
    CHECK(silent.cue==1200 && silent.pending==-1);
    CHECK(cursorState(false,-1,-1,-1,-1).cue==-1);
    const auto seek=cursorState(true,8000,3100,8000,0);
    CHECK(seek.cue==3100 && seek.pending==8000);
    const auto loading=cursorState(true,8000,-1,-1,8000);
    CHECK(loading.cue==-1 && loading.pending==8000);
    const auto heard=cursorState(true,8000,8300,-1,8000);
    CHECK(heard.cue==8300 && heard.pending==-1);
    CHECK(cursorState(true,-1,15100,-1,8000).cue==15100);
    using Toggle=PreviewToggleAction;
    CHECK(previewToggleAction(false,true,true,true,false)==Toggle::Start);
    CHECK(previewToggleAction(false,true,true,false,false)==Toggle::Ignore);
    CHECK(previewToggleAction(false,true,false,true,false)==Toggle::Ignore);
    CHECK(previewToggleAction(false,false,true,true,false)==Toggle::Ignore);
    CHECK(previewToggleAction(false,true,true,true,true)==Toggle::Ignore);
    CHECK(previewToggleAction(true,false,true,true,false)==Toggle::Stop);
    CHECK(previewToggleAction(true,false,false,false,false)==Toggle::Stop);
    CHECK(previewToggleAction(true,false,true,true,true)==Toggle::Ignore);
    auto returned=previewStoppedCursor({65432,78000},120000,14002,12345);
    CHECK(returned.position==12345 && returned.active(19001,5000));
    CHECK(!returned.active(19002,5000) && returned.direction==0);
    CHECK(previewStoppedCursor({-1,78000},120000,14002,0).position==0);
    CHECK(previewStoppedCursor({-1,-1},120000,14002,12345).position==12345);
    CHECK(previewStoppedCursor({100,200},500,14002,800).position==499);
    auto point=previewStoppedCursor({65432,78000},120000,14002);
    CHECK(point.position==65432 && point.direction==0 && point.active(19001,5000));
    CHECK(!point.active(19002,5000));
    CHECK(previewStoppedCursor({-1,78000},120000,14002).position==78000);
    CHECK(previewStoppedCursor({120001,-1},120000,14002).position==119999);
    CHECK(previewStoppedCursor({-1,-1},120000,14002).position==-1);
    CHECK(previewStoppedCursor({1200,0},0,14002).position==-1);
    CHECK(previewStoppedCursor({0,-1},120000,14002).position==0);
    WheelTiming timing;
    CHECK(timing.valid(220) && timing.seek==300 && timing.launch==80);
    timing={20,30,50,60,45,120};
    CHECK(timing.valid(220));
    for(unsigned gap : {20u,30u,50u,55u,60u}) {
        Navigation n;
        n.move(1,0,1000,120000,0,250,15000,220,5000,true,timing);
        n.move(1,gap,1000,120000,0,250,15000,220,5000,true,timing);
        CHECK(n.position==1250+(gap==20?5950:gap<=50?1900:gap==55?1075:250));
    }
    Navigation customLaunch;
    for(unsigned t : {0u,44u,89u})
        customLaunch.move(1,t,0,120000,0,250,15000,220,5000,true,timing);
    CHECK(customLaunch.position==21900 && !customLaunch.launching);
    timing.midEnd=timing.slow;
    CHECK(!timing.valid(220));
    timing.deriveMiddle();
    CHECK(timing.valid(220) && timing.midEnd==50 && timing.midStart==30);
    timing.seek=9;
    CHECK(!timing.valid(220));
    timing.seek=2001;
    CHECK(!timing.valid(220));
    timing={};
    timing.midStart=timing.fast;
    CHECK(!timing.valid(220));
    timing={};
    timing.midEnd=timing.midStart-1;
    CHECK(!timing.valid(220));
    timing={};
    timing.launch=221;
    CHECK(!timing.valid(220));
    Navigation launch;
    auto wheel=[&](int steps,uint32_t t) {
        launch.move(steps,t,0,120000,0,250,15000,220,5000,true);
    };
    for(unsigned t : {0u,25u,75u,154u,189u,239u}) wheel(1,t);
    CHECK(launch.position==60000);
    wheel(1,319); CHECK(launch.position==60250); // exactly 80 ms
    wheel(1,359); CHECK(launch.position==62150); // adaptive mode resumes
    launch={};
    wheel(2,0); wheel(-1,10); CHECK(launch.position==19750);
    wheel(1,20); CHECK(launch.position==20000);
    wheel(-100,30); CHECK(launch.position==0);
    wheel(1,40); CHECK(launch.position==10000);
    launch={};
    wheel(-1,0); CHECK(launch.position==0);
    wheel(6,20); CHECK(launch.position==60000);
    wheel(9,40); CHECK(launch.position==119999);
    launch={};
    wheel(1,UINT32_MAX-20); wheel(1,15); CHECK(launch.position==20000);
    launch={};
    launch.move(1,0,0,120000,1500,250,15000,220,5000,true);
    CHECK(launch.position==1500);
    launch={};
    launch.move(1,0,0,120000,0,250,5000,220,5000,true);
    CHECK(launch.position==5000);

    // Test ordinary acceleration starting one second into the track.
    Navigation mouse;
    auto travel=[&]() { return mouse.position-1000; };
    auto roll=[&](int n,uint32_t t) {
        mouse.move(n,t,1000,120000,0,250,15000,220,5000,true);
    };
    int64_t previous=30000;
    for(unsigned gap=1;gap<=100;++gap) {
        mouse={};
        roll(1,0);
        CHECK(travel()==250);
        roll(1,gap);
        const auto step=travel()-250;
        for(unsigned i=2;i<6;++i) {
            const auto before=travel();
            roll(1,i*gap);
            CHECK(travel()-before==step);
        }
        CHECK(travel()<=previous && travel()>=1500);
        if(gap<=25) CHECK(travel()==30000);
        if(gap>=35 && gap<=55) CHECK(travel()==9750);
        if(gap==60) CHECK(step==1075);
        if(gap==64) CHECK(step==415);
        if(gap>=65) CHECK(travel()==1500);
        previous=travel();
    }
    mouse={};
    for(unsigned t : {0u,35u,90u,125u,180u,216u}) roll(1,t);
    CHECK(travel()==9750);
    roll(-1,235); CHECK(travel()==9500);
    roll(-1,455); CHECK(travel()==9250);
    mouse={};
    roll(6,10); CHECK(travel()==1500);
    roll(2,90); CHECK(travel()==5300);
    roll(1,90); CHECK(travel()==7200);
    mouse={};
    for(unsigned i=0;i<6;++i) roll(1,UINT32_MAX-25+i*10);
    CHECK(travel()==30000);
    roll(1,125); CHECK(travel()==30250);
    mouse.move(2,130,0,120000,1500,250,15000,220,5000,true);
    CHECK(travel()==33250);
    Navigation limited;
    for(unsigned i=0;i<10;i++) limited.move(1,i*10,1000,120000,0,500,2000,220,5000,true);
    CHECK(limited.position==19500);
    Navigation nav;
    auto turn=[&](int delta,uint32_t t,int fixed=0) {
        nav.move(delta,t,0,60000,fixed,250,15000,400,5000);
    };
    turn(1,0); CHECK(nav.position==250);
    turn(1,40); CHECK(nav.position==15250);
    turn(-1,50); CHECK(nav.position==15000);
    turn(-1,500); CHECK(nav.position==14750);
    turn(-1,720); CHECK(nav.position==12814);
    turn(-127,730); CHECK(nav.position==0);
    turn(127,740,1500); CHECK(nav.position==59999);
    CHECK(nav.active(5739,5000) && !nav.active(5740,5000));
    turn(1,5740); CHECK(nav.position==250);
    turn(2,5750,1500); CHECK(nav.position==3250);
    turn(1,UINT32_MAX-19); turn(1,20); CHECK(nav.position==15250);
    CHECK(control::Next-control::Previous==4);
    CHECK(!preview::can_open(L"song.flac",L""));
    CHECK(!preview::can_open(L"https://example.com/song",L"headset"));
    CHECK(preview::can_open(L"song.flac",L"headset"));
    CHECK(preview::catalogue_offset(420000)==180000);
    CHECK(preview::catalogue_offset(1000)==428);
    CHECK(preview::catalogue_offset(0)==0);
    CHECK(preview::catalogue_offset(UINT64_MAX)==(UINT64_MAX/7)*3+(UINT64_MAX%7)*3/7);
    CHECK(preview::scale(-32768,25)==-8192);
    CHECK(preview::scale(32767,120)==32767);
    CHECK(preview::scale(2000,0)==0);
    CHECK(preview::position(5000,48000,4800,48000)==5900);
    CHECK(preview::skip_frames(2000,15000000,44100)==22050);
    CHECK(preview::skip_frames(2000,21000000,44100)==0);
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
    Cues song;
    CHECK(!set_link(song,true,-1,100000));
    CHECK(set_link(song,false,10000,100000));
    CHECK(!set_link(song,true,10000,100000));
    CHECK(!set_link(song,true,100001,100000));
    CHECK(set_link(song,true,20000,100000) && song.auto_loop);
    CHECK(song.has_loop() && !song.jumps());
    Cues jump=song;
    CHECK(set_link(jump,false,50000,100000) && jump.jumps());
    CHECK(!jump.has_loop() && jump.auto_loop);
    CHECK(playlist_timing(100000,jump,true).played_ms==70000);
    CHECK(playlist_timing(100000,jump,true,false).played_ms==100000);
    LoopRun forward;
    CHECK(!forward.observe(jump,true,19500));
    CHECK(forward.observe(jump,true,20003));
    CHECK(!forward.observe(jump,true,50001));
    // AUTO alone is one-shot. HOLD can be armed after that first jump.
    CHECK(!forward.observe(jump,true,19000) && !forward.observe(jump,true,20000));
    SessionHolds jumpHolds;
    CHECK(!jumpHolds.toggle(L"J",Cues{}));
    CHECK(jumpHolds.toggle(L"J",jump));
    CHECK(!jumpHolds.transportChanged(L"J",false,true)); // not fired under HOLD yet
    forward.hold=jumpHolds.armed(L"J");
    for(int pass=0;pass<3;++pass) {
        jump.auto_loop=pass==0;
        forward.previous=-1; // manual SEEK
        CHECK(!forward.observe(jump,true,19000));
        CHECK(forward.observe(jump,true,20000));
        jumpHolds.fired(L"J");
        CHECK(!forward.observe(jump,true,20001));
        CHECK(!forward.observe(jump,true,50000));
    }
    CHECK(jumpHolds.transportChanged(L"J",false,true));
    forward.hold=jumpHolds.armed(L"J");
    jump.auto_loop=true;
    CHECK(!forward.hold && !forward.observe(jump,true,19000) && !forward.observe(jump,true,20000));
    jump.auto_apply=true;
    jump.end_ms=40000;
    CHECK(playlist_timing(100000,jump,true).played_ms==40000);
    CHECK(!LoopRun{}.enabled(jump,true));
    SessionHolds prepared;

    CHECK(prepared.toggle(L"A",song) && prepared.toggle(L"B",song));
    CHECK(!prepared.transportChanged(L"a",false,true)); // Stop before first repeat
    CHECK(!prepared.transportChanged(L"a",true,false)); // skip before first repeat
    CHECK(prepared.armed(L"A") && prepared.armed(L"b"));
    prepared.fired(L"B");
    CHECK(prepared.armed(L"B"));
    CHECK(!prepared.transportChanged(L"B",false,false)); // Pause / resume
    CHECK(prepared.armed(L"B"));
    CHECK(prepared.transportChanged(L"B",false,true)); // Stop on the same file
    CHECK(!prepared.transportChanged(L"B",false,false)); // restart
    CHECK(!prepared.armed(L"B") && prepared.armed(L"A"));
    CHECK(prepared.toggle(L"B",song));
    prepared.fired(L"B");
    CHECK(prepared.transportChanged(L"B",true,false));
    CHECK(prepared.armed(L"A") && !prepared.armed(L"B"));
    CHECK(prepared.toggle(L"A",song) && !prepared.armed(L"A"));
    CHECK(prepared.toggle(L"A",song));
    prepared={};
    CHECK(!prepared.armed(L"A"));
    Cues zero;
    CHECK(set_link(zero,true,20000,100000) && set_link(zero,false,0,100000));
    CHECK(zero.has_loop());
    LoopRun run;
    CHECK(!run.observe(song,true,21000)); // armed behind playback
    CHECK(!run.observe(song,true,19999));
    CHECK(run.observe(song,true,20000));
    run.seekDeadline=1500;
    CHECK(run.awaitingSeek(song,20005,501));
    CHECK(!run.awaitingSeek(song,10000,502));
    CHECK(!run.awaitingSeek(song,20005,503));
    run.seekDeadline=1500;
    CHECK(!run.awaitingSeek(song,20005,1500));
    CHECK(!run.observe(song,true,20005)); // stale notification
    CHECK(!run.observe(song,true,10000) && !run.observe(song,true,20010));
    run.hold=true;
    for(int i=0;i<3;++i) {
        CHECK(!run.observe(song,true,10000));
        CHECK(run.observe(song,true,20001));
    }
    run.hold=false;
    CHECK(!run.observe(song,true,10000) && !run.observe(song,true,20000));
    run={};
    CHECK(!run.observe(song,true,15000) && !run.observe(song,false,20000));
    CHECK(!run.observe(song,true,20100));
    CHECK(playlist_timing(100000,song,true).played_ms==110000);
    CHECK(playlist_timing(100000,song,false).played_ms==100000);
    song.auto_apply=true;
    song.end_ms=19000;
    CHECK(!run.observe(song,true,10000) && !run.observe(song,true,20000));
    CHECK(playlist_timing(100000,song,true).played_ms==19000);
    song.end_ms=20000;
    CHECK(!run.observe(song,true,10000) && run.observe(song,true,20000));
    CHECK(playlist_timing(100000,song,true).played_ms==30000);
    CHECK(playlist_timing(100000,song,true,false).played_ms==20000);
    CHECK(song.has_loop() && song.auto_loop);
    CHECK(playlist_timing(100000,song,true,true).played_ms==30000);
    song.auto_loop=false;
    run={};
    CHECK(!run.observe(song,true,10000) && !run.observe(song,true,20000));
    run.hold=true;
    CHECK(!run.observe(song,true,10000) && run.observe(song,true,20000));
    song.link_out=-1;
    CHECK(!run.enabled(song,true));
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
        CHECK(!(score_order(songs,identity(songs.size()),p,false)<r.score));
        // Incompatible consecutive locked songs cannot be repaired.
        const auto fixed=refine_order(songs,std::vector<unsigned char>(songs.size(),0),p,true,5000);
        CHECK(fixed.order==identity(songs.size()));

        // The exact required song is on the other side of each marker.
        // With the old section walls, the marker could never be satisfied.
        for(int jump:{2,-2,7,-7}) {
            const int target=advance(1,jump);
            songs={{{target,L'A'},120},{{1,L'A'},120},{{},-1,1,jump},
                   {{4,L'A'},120},{{4,L'A'},120},{{},-1,2,0},
                   {{target,L'A'},120}};
            movable={1,0,0,1,0,0,1};
            const auto markerProtection=protected_breaks(songs);
            CHECK(markerProtection[2]==0);
            const auto solved=refine_order(songs,movable,markerProtection,false,5000);
            CHECK(satisfied_break(songs,solved.order,2));
            CHECK(solved.score.broken==0);
            CHECK(solved.order[0]==3 && solved.order[3]==0);
            CHECK(solved.order[1]==1 && solved.order[2]==2);
            CHECK(solved.order[4]==4 && solved.order[5]==5 && solved.order[6]==6);
            // Sort Selection may not borrow from unselected positions.
            movable[0]=0;
            const auto selected=refine_order(songs,movable,markerProtection,false,5000);
            CHECK(selected.order==identity(songs.size()));
        }

        // A valid +7 with two movable endpoints. Replacing either endpoint
        // alone breaks it; both must migrate together to improve the mix.
        songs={{{7,L'A'},120},{{4,L'A'},120},{{4,L'A'},120},
               {{7,L'A'},120},{{},-1,1,7},{{2,L'A'},120},
               {{7,L'A'},120},{{11,L'A'},120},{{2,L'A'},120}};
        movable={0,1,0,1,0,1,0,1,0};
        const auto pairProtection=protected_breaks(songs);
        CHECK(pairProtection[4]==1);
        CHECK(score_order(songs,identity(songs.size()),pairProtection,false).red==5);
        const auto paired=refine_order(songs,movable,pairProtection,false,5000);
        CHECK(paired.score.protectedBroken==0 && paired.score.red==1);
        CHECK(satisfied_break(songs,paired.order,4));
        CHECK(paired.order[0]==0 && paired.order[2]==2 && paired.order[4]==4);
        CHECK(paired.order[6]==6 && paired.order[8]==8);
    }
    std::cout << "Tests du noyau reussis.\n";
}
