// Winamp WaveCue — a lightweight general-purpose Winamp 5.x (32-bit) plugin.
// Windows 7 SP1 or later; decoder: Windows Media Foundation (no audio engine replacement).
// Copyright 2026. Distributed under the GPLv3 (see LICENSE and THIRD_PARTY_NOTICES.md).
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <shlobj.h>
#include <windowsx.h>
#include <commctrl.h>
#include <limits>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <shellapi.h>
#include <memory>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <chrono>
#include <cstring>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#undef INITGUID
#include <wrl/client.h>
#include "wavecue_version.h"
#include "navigation.hpp"
#include "early_diagnostics.hpp"
#include "control_v1.hpp"
#include "preview_audio.hpp"
#include "mp3_reader.hpp"
#include "core.hpp"
#include "metadata_db.hpp"
#include "energy_stream.hpp"
#include "energy_lamps.hpp"
#include "planner_search.hpp"
#include "planner_sort.hpp"
#include "planner_duplicates.hpp"
#include "live_plan.hpp"
#include "harmonic_probe.hpp"
#include "BTrack.h"
// Share the planner mutex already used by libKeyFinder.
namespace KeyFinder { extern std::mutex fftwPlanMutex; }
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"
// Ogg Vorbis, decoded in the background without changing Winamp playback.
#include "stb_vorbis.c"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

// Small, self-contained definitions from the Winamp 5 general-purpose plugin SDK.
// Read the full reference: https://github.com/hugovk/winamp/blob/master/wa_ipc.h
#define WM_WA_IPC (WM_USER)
#define IPC_ISPLAYING 104
#define IPC_GETOUTPUTTIME 105
#define IPC_JUMPTOTIME 106
#define IPC_GETLISTPOS 125
#define IPC_GETLISTLENGTH 124
#define IPC_SETPLAYLISTPOS 121
#define WINAMP_BUTTON2 40045
#define IPC_GETPLAYLISTFILE 211
#define IPC_GETPLAYLISTFILEW 214
#define IPC_PLAYLIST_GET_NEXT_SELECTED 3029
#define WINAMP_BUTTON4 40047
#define WINAMP_BUTTON5 40048
#define WM_WAVE_RESULT (WM_APP + 24)
#define TIMER_POLL 11
#define IPC_CB_MISC 603
#define IPC_CB_MISC_STATUS 2
#define IPC_GETOUTPUTPLUGIN 625
#define IPC_GETINIFILE 334
#define IPC_GETINIFILEW 1334
#define IPC_GET_EXTENDED_FILE_INFO 290
#define IPC_GET_EXTENDED_FILE_INFOW 3026
#define TIMER_PLAYLIST_TOTAL 12

struct winampGeneralPurposePlugin {
    int version;
    char* description;
    int (*init)();
    void (*config)();
    void (*quit)();
    HWND hwndParent;
    HINSTANCE hDllInstance;
};

static int PluginInit();
static void PluginConfig();
static void PluginQuit();
static char kDescription[] = "WaveCue - Waveform et Cue Editor 1.0";
static winampGeneralPurposePlugin g_plugin = {
    0x10, kDescription, PluginInit, PluginConfig, PluginQuit, nullptr, nullptr
};
extern "C" __declspec(dllexport) winampGeneralPurposePlugin* __cdecl
winampGetGeneralPurposePlugin() { return &g_plugin; }

namespace {
using wavecue::Cues;

// Plugin state on the Winamp/UI thread.
HWND g_hwnd = nullptr;
HWND g_propertiesHwnd = nullptr;
HWND tuWindow = nullptr;
constexpr UINT ID_PROPERTIES_MENU = 0x1F10;
constexpr int ID_PROPERTIES_CLOSE = 1101;
constexpr int ID_PREF_ENERGY=1299;
std::atomic<uint64_t> g_energyRevision{0};
std::atomic<bool> g_energyEnabled{false};
constexpr int ID_PREF_GENERAL = 1201, ID_PREF_ANALYSIS = 1202, ID_PREF_ABOUT = 1203, ID_PREF_PLANNER = 1204, ID_PREF_PLANNER_OPEN = 1220, ID_PREF_LIBRARY = 1205, ID_PREF_LIBRARY_OPEN = 1221;
constexpr int ID_PREF_BATCH = 1211, ID_PREF_BATCH_CANCEL = 1212, ID_PREF_AUTO = 1213;
constexpr int ID_PREF_SHOW_BPM = 1214, ID_PREF_SHOW_KEY = 1215, ID_PREF_RMS_GAIN = 1216;
constexpr int ID_PREF_EARLY_IN = 1217;
constexpr int ID_PREF_INDEX_BROWSE=1231, ID_PREF_INDEX_START=1232, ID_PREF_INDEX_CANCEL=1233;
constexpr int ID_PREF_INDEX_PATH=1234, ID_PREF_INDEX_MENU=1235,
              ID_PREF_INDEX_CLEAR=1236;
int g_propertiesPage = 0;
bool g_autoAnalyzeSelection = false;
bool g_showBpm = true, g_showKey = true, g_normalizeRms = true;
std::atomic<bool> g_analyzeBpm{true}, g_analyzeKey{true};
std::wstring g_lastAnalysisMetrics = L"Aucune analyse mesuree pendant cette session.";
std::wstring g_analysisFooter = L"No analysis yet this session.";
std::vector<HWND> g_propertyPageControls;
HBRUSH g_propertiesBrush = nullptr;
constexpr int BATCH_LIMIT = 30;
std::atomic<HWND> g_noticeHwnd{nullptr};
HWND g_winamp = nullptr;
bool g_winampSubclassInstalled = false;
HFONT g_font = nullptr;
HFONT g_loopFont = nullptr;
HFONT g_bigFont = nullptr;
HBRUSH g_lcdDotBrush = nullptr; // cached Winamp-style LCD background texture
std::wstring g_dataDir;
std::wstring g_cacheDir;
wavecue::cache::Database g_metadataDb;
bool g_legacyCache=false;
std::wstring g_selectedPath;
wavecue::lamps::Variant g_selectedV4,g_playingV4;
unsigned char g_selectedK1=0,g_playingK1=0;
std::optional<double> g_selectedEnergy,g_playingEnergy;
int g_selectedMetaKey=-2,g_selectedMetaBpm=-2;
int g_playingMetaKey=-2,g_playingMetaBpm=-2;
int g_selectedIndex = -1;
int g_playingIndex = -1;
std::wstring g_playingPath;
int64_t g_playheadMs = -1;
Cues g_cues;
Cues g_playbackCues;
wavecue::LoopRun loopRun;
wavecue::SessionHolds holds;
constexpr UINT_PTR loopTimer=14;
bool loopSeeking=false, loopModule=false;
int footerStatusRight=0;
bool g_skipSent = false;
bool g_masterAuto = true; // Global safety override, independent of track cues.
bool g_earlyInEnabled = true; // Independent, persistent early decoder cue-in option.
HWND g_earlyInDiagnosticLabel = nullptr;
bool g_streamDelayEnabled = false;
int g_streamDelaySeconds = 10;
bool g_delayDragging = false;
RECT g_delaySlider = {327, 19, 700, 37};
// Store only positions/timestamps, never audio. Covers at least 60 seconds.
struct PlaybackSample {
    ULONGLONG tick;
    std::wstring path;
    int64_t position;
};
std::deque<PlaybackSample> g_recentPlayback;
int64_t g_delayedPlayhead = -1;
bool g_delayedOnPreviousTrack = false;
bool g_startPending = false; // Wait until Winamp actually starts the new file.
std::wstring g_switchPendingPath;
int64_t g_switchPendingMs = -1;
ULONGLONG g_switchPendingUntil = 0;
ULONGLONG g_manualReadyTick = 0;
bool g_manualStarting = false;
bool g_wasStopped = true;
wavecue::WaveQueue g_selectedLoad = wavecue::WaveQueue::None; // UI thread only
bool SelectedLoading() { return g_selectedLoad != wavecue::WaveQueue::None; }
std::wstring g_status = L"Selectionnez un morceau dans la playlist de Winamp.";

struct WaveData {
    bool energyDone=false;
    wavecue::lamps::Variant variant;
    unsigned char k1=0;
    std::optional<double> energyScore;
    uint64_t duration_ms = 0;
    std::vector<uint16_t> peaks;
    std::vector<uint16_t> rms; // 50ms loudness envelope
    double rmsDisplayGain = 1.0; // visual scaling only; never affects audio
    int harmonicKey = -2; // -2 unknown; -1 uncertain; 0..23 pitch class + mode
    int bpm = -2; // -2 skipped; -1 uncertain; 80..160 detected
    bool bpmDouble = false; // persisted alternative tempo view (x2 or /2), per track
    bool fromCache = false;
    uint64_t decodeMs = 0; // includes streaming KeyFinder
    uint64_t keyMs = 0;    // processing subset of decodeMs
    uint64_t bpmMs = 0;
};
std::shared_ptr<WaveData> g_wave;
std::shared_ptr<WaveData> g_playingWave;
bool g_playingLoading = false;
RECT g_playingPlot = {28, 83, 1000, 218};

// Decoding runs exclusively in a background MTA thread.
struct FileStamp { uint64_t size = 0; uint64_t modified = 0; };
struct Task { std::wstring path; FileStamp stamp; uint64_t generation = 0; bool playing = false; bool batch = false; bool doBpm = true; bool doKey = true; bool index = false; bool doEnergy=false; bool turbo=false; };
struct Result {
    Task task;
    std::shared_ptr<WaveData> wave;
    std::wstring error;
};
std::mutex g_taskMutex;
std::condition_variable g_taskWake;
std::unique_ptr<Task> g_pendingTask;
std::unique_ptr<Task> g_pendingPlayingTask;
std::deque<Task> g_batchTasks;
std::deque<Task> g_indexTasks;
std::atomic<uint64_t> g_indexGeneration{0};
std::atomic<int> g_indexCompleted{0}, g_indexTotal{0};
std::atomic<bool> g_indexRunning{false};
std::atomic<bool> g_turboActive{false};
std::atomic<bool> g_turboStop{false};
// UI thread only. Never interrupt playback or show a modal dialog on Play.
bool g_turboStoppedForPlayback=false;
void RequestTurboStop(bool forPlayback=false) {
    if(!g_turboStop.exchange(true)) {
        g_turboStoppedForPlayback=forPlayback;
        ++g_indexGeneration;
    }
}
std::atomic<int> g_turboTotal{0},g_turboCompleted{0};
void TurboDescribe(int slot,const std::wstring& path,const wchar_t* operation);
HWND g_indexProgressLabel=nullptr;
std::atomic<uint64_t> g_batchGeneration{0};
std::atomic<bool> g_backgroundPreempt{false};
std::atomic<int> g_batchCompleted{0};
std::atomic<int> g_batchTotal{0};
std::unique_ptr<Result> g_completedPlaying;
std::atomic<uint64_t> g_playGeneration{0};
std::unique_ptr<Result> g_completed;
std::atomic<uint64_t> g_generation{0};
std::atomic<int> g_progress{0};
std::thread g_worker;
bool g_workerStop = false;

// Winamp classic skin: graphite/violet panels with LCD green accents.
constexpr COLORREF BG = RGB(25, 25, 37);
constexpr COLORREF PANEL = RGB(37, 37, 53);
constexpr COLORREF BORDER = RGB(83, 79, 102);
constexpr COLORREF TEXT = RGB(221, 224, 229);
constexpr COLORREF MUTED = RGB(155, 156, 174);
constexpr COLORREF LCD = RGB(124, 225, 66);
constexpr COLORREF LCD_WAVE = RGB(111, 199, 186); // original cyan
constexpr COLORREF LCD_DOT = RGB(27, 29, 33); // faint neutral dotted grid
constexpr COLORREF LCD_BG = RGB(0, 0, 0); // pure black
constexpr COLORREF LCD_FRAME = RGB(139, 142, 155); // light gray steel
constexpr COLORREF SECTION_YELLOW = RGB(239, 216, 105);
constexpr int LCD_DOT_PITCH = 7; // easy to retune; one tiny cached tile
constexpr COLORREF ACCENT = RGB(111, 199, 186);
constexpr COLORREF CUE = RGB(220, 182, 103);
constexpr COLORREF START = RGB(127, 220, 105);
constexpr COLORREF END = RGB(234, 112, 126);
constexpr COLORREF ENERGY_LOW_BLUE = RGB(0, 64, 255); // Low lamp and locked planner rows

RECT g_plot = {34, 130, 1040, 435};
enum Mode { ModeNone, ModeSeek, ModeStart, ModeEnd, ModeDelete, ModeSwitch, ModePreview, ModeLoopIn, ModeLoopOut };
Mode g_mode = ModeNone;
// A one-shot edit can coexist with headphone playback.
Mode previewEdit=ModeNone;
bool DeletingMarker() {
    return g_mode==ModeDelete || (g_mode==ModePreview && previewEdit==ModeDelete);
}
enum Marker { MarkerNone, MarkerCue, MarkerStart, MarkerEnd, MarkerLoopIn, MarkerLoopOut };
Marker g_marker = MarkerNone;
int g_markerIndex = -1;
bool g_dragging = false;
bool g_moved = false;
POINT g_down = {0,0};

struct Button { int id; RECT bounds; const wchar_t* text; bool enabled; };
std::vector<Button> g_buttons;
int g_hover = 0;
constexpr int BUTTON_LOAD = 1, BUTTON_SEEK = 2, BUTTON_START = 3,
              BUTTON_END = 4, BUTTON_DELETE = 5, BUTTON_AUTO = 6,
              BUTTON_PLAYING_AUTO = 7, BUTTON_PLAYING_LOAD = 8, BUTTON_MASTER_AUTO = 9,
              BUTTON_STREAM_DELAY = 10, BUTTON_SWITCH = 11, BUTTON_PLAYLIST_TOTAL = 12, BUTTON_PREVIEW = 13,
              BUTTON_LOOP_IN=14, BUTTON_LOOP_OUT=15, BUTTON_HOLD=16, BUTTON_AUTO_LOOP=17, BUTTON_LOOP_MODULE=18;

// All playlist-clock state is on the UI thread; no permanent scan or audio hook.
struct PlaylistClockJob {
    std::vector<std::wstring> paths;
    std::vector<wavecue::PlaylistTiming> timings;
    size_t next = 0;
    size_t known = 0, missing = 0, unknown = 0;
    bool masterAuto = true, loops=false, fadeKnown = false;
    int64_t naturalFade = 0, stopFade = 0;
};
std::unique_ptr<PlaylistClockJob> g_playlistClock;
int64_t g_playlistTotal = -1;
bool g_playlistPartial = false, g_playlistClockInTick = false;
RECT g_playlistClockLabel{}, g_playlistClockValue{};
bool g_playlistClockCompact = false;

std::wstring FileLabel(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring TimeLabel(int64_t ms) {
    return wavecue::display_time(ms);
}

void SetRmsDisplayGain(WaveData& wave);
#include "storage.inc"

void UpdateDelayedPlayhead() {
    g_delayedPlayhead = -1;
    g_delayedOnPreviousTrack = false;
    if (!g_streamDelayEnabled || g_playingPath.empty() || g_playheadMs < 0)
        return;
    if (!g_streamDelaySeconds) {
        g_delayedPlayhead = g_playheadMs;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG target = now > static_cast<ULONGLONG>(g_streamDelaySeconds) * 1000
        ? now - static_cast<ULONGLONG>(g_streamDelaySeconds) * 1000 : 0;
    for (auto it = g_recentPlayback.rbegin(); it != g_recentPlayback.rend(); ++it) {
        if (it->tick > target) continue;
        if (_wcsicmp(it->path.c_str(), g_playingPath.c_str()) == 0)
            g_delayedPlayhead = it->position;
        else
            g_delayedOnPreviousTrack = true;
        break;
    }
}

void CommitCues() {
    if(!g_cues.has_link()) holds.clear(g_selectedPath);
    wavecue::tidy(g_cues);
    SaveCues(g_selectedPath, g_cues);
    if (!g_selectedPath.empty() && !_wcsicmp(g_selectedPath.c_str(),g_playingPath.c_str())) {
        if(g_playbackCues.link_in!=g_cues.link_in || g_playbackCues.link_out!=g_cues.link_out ||
           g_playbackCues.auto_loop!=g_cues.auto_loop) {
            loopRun={};
        }
        g_playbackCues = g_cues;
    }
}

bool AnalysisComplete(const WaveData& wave, const Task& task) {
    return (!task.doEnergy || wave.energyDone) && (!task.doBpm || wave.bpm != -2) &&
           (!task.doKey || wave.harmonicKey != -2);
}
void ApplyAnalysisChoices(Task& task) {
    task.doBpm = g_analyzeBpm.load();
    task.doKey = g_analyzeKey.load();
    task.doEnergy=g_energyEnabled.load();
}

bool TaskCurrent(const Task& task) {
    if (task.index) return task.generation == g_indexGeneration.load() &&
        (task.turbo ? !g_turboStop.load() : !g_backgroundPreempt.load());
    if (task.batch)
        return task.generation == g_batchGeneration.load() && !g_backgroundPreempt.load();
    return task.generation == (task.playing ? g_playGeneration.load() : g_generation.load());
}

// Compute just once when the waveform is loaded/decoded, not every paint.
// Preserve the RMS dynamics while making quiet masters easier to inspect.
// Cap gain so almost-silent files and residual noise stay quiet.
void SetRmsDisplayGain(WaveData& wave) {
    if (wave.rms.empty()) { wave.rmsDisplayGain = 1.0; return; }
    // The upper percentile represents the actual body of the track rather
    // than a single loud transient. Once per load; no extra work on repaint.
    std::vector<uint16_t> levels = wave.rms;
    const size_t position = (levels.size() - 1) * 90 / 100;
    std::nth_element(levels.begin(), levels.begin() + position, levels.end());
    const uint16_t reference = levels[position];
    // Allow up to 8x for quieter masters. Cap displayed heights at the panel
    // boundary; silence stays silent and the audio itself is untouched.
    wave.rmsDisplayGain = reference
        ? std::max(1.0, std::min(8.0, (32767.0 * 0.92) / reference))
        : 1.0;
}

// Experimental BTrack BPM analysis using the existing 50ms RMS envelope.
// BTrack's internal tempo mathematics assumes 44.1kHz: hop 2205 = 50ms.
// Analyze a maximum of 90 seconds starting at 1:00, avoiding intros.
// The result is limited to BTrack's conventional 80-160 BPM range.
int EstimateBpmFromRms(const WaveData& wave, const Task& task) {
    constexpr size_t startBin = 60 * 20;
    constexpr size_t durationBins = 60 * 20;
    // RMS is sampled each 50ms; BTrack itself expects a 512-sample hop at
    // 44.1kHz (~11.6ms), so interpolate the low-resolution envelope.
    if (wave.rms.size() < startBin + 20 * 15) return -1;
    // BTrack and KeyFinder share FFTW. Plan construction/destruction must
    // be serialized, while their independent FFT executions can overlap.
    const auto destroy=[](BTrack* tracker){
        std::lock_guard<std::mutex> lock(KeyFinder::fftwPlanMutex);delete tracker;
    };
    std::unique_ptr<BTrack,decltype(destroy)> tracker(nullptr,destroy);
    {
        std::lock_guard<std::mutex> lock(KeyFinder::fftwPlanMutex);
        tracker.reset(new BTrack(512,1024));
    }
    const size_t stop = std::min(wave.rms.size(), startBin + durationBins);
    constexpr double stepsPerBucket = 2205.0 / 512.0;
    const size_t steps = static_cast<size_t>((stop - startBin) * stepsPerBucket);
    double previous = static_cast<double>(wave.rms[startBin - 1]) / 32768.0;
    double smooth = previous;
    std::vector<double> tempos;
    tempos.reserve(60);
    for (size_t step = 0; step < steps && TaskCurrent(task); ++step) {
        const double position = static_cast<double>(step) / stepsPerBucket;
        const size_t offset = static_cast<size_t>(position);
        const double fraction = position - static_cast<double>(offset);
        const size_t index = startBin + offset;
        if (index >= stop) break;
        const size_t next = std::min(index + 1, stop - 1);
        const double left = static_cast<double>(wave.rms[index]) / 32768.0;
        const double right = static_cast<double>(wave.rms[next]) / 32768.0;
        const double energy = left + (right - left) * fraction;
        smooth += 0.025 * (energy - smooth);
        const double onset = std::max(0.0, energy - previous) +
                             0.25 * std::max(0.0, energy - smooth);
        tracker->processOnsetDetectionFunctionSample(onset);
        previous = energy;
        // Give BTrack 15 seconds to settle, then sample its estimates.
        if (step > 15 * 44100 / 512 && step % 86 == 0) {
            const double tempo = tracker->getCurrentTempoEstimate();
            if (std::isfinite(tempo) && tempo >= 80 && tempo <= 160)
                tempos.push_back(tempo);
        }
    }
    if (!TaskCurrent(task) || tempos.size() < 5) return -1;
    const auto median = tempos.begin() + tempos.size() / 2;
    std::nth_element(tempos.begin(), median, tempos.end());
    const int bpm = static_cast<int>(std::lround(*median));
    return bpm >= 80 && bpm <= 160 ? bpm : -1;
}

#include "audio_decode.inc"
#include "preview_engine.inc"

constexpr int ID_PREVIEW_PAGE=1240, ID_PREVIEW_DEVICE=1241, ID_PREVIEW_VOLUME=1242, ID_WHEEL_STEP=1243, ID_WHEEL_INVERT=1244;
constexpr int ID_ACCEL=1245, ID_CONTROL=1246, ID_PROTECT_VOLUME=1247, ID_BLOCK_DOUBLE_CLICK=1248;
constexpr int ID_BLOCK_ARROW_SEEK=1249;
constexpr int ID_NAV_OUTSIDE_WAVE=1263;
constexpr int ID_ABOUT_SOURCE=1270,ID_ABOUT_SUBTITLE=1271,ID_ABOUT_BUILD=1272,
    ID_ABOUT_MOTTO=1273,ID_ABOUT_CONCEPT=1274,ID_ABOUT_DEVELOPMENT=1275,
    ID_ABOUT_ENERGY=1276,ID_ABOUT_LICENSE=1277,ID_ABOUT_COPYRIGHT=1278;
constexpr int ID_EARLY_PAGE=1259;
constexpr int ID_PREF_OPEN_CACHE=1260,ID_PREF_TURBO_INDEX=1261,ID_ENERGY_PROFILE=1262;
constexpr int ID_TECH_PAGE=1250, ID_TIMING_FIRST=1251, ID_TIMING_APPLY=1257, ID_TIMING_RESET=1258;
wavecue::WheelTiming wheelTiming;
struct TimingField {
    const wchar_t *key, *label;
    int wavecue::WheelTiming::*member;
};
constexpr TimingField timingFields[]={
    {L"MouseFastMs", L"Fast up to", &wavecue::WheelTiming::fast},
    {L"MouseMidStartMs", L"Medium from", &wavecue::WheelTiming::midStart},
    {L"MouseMidEndMs", L"Medium to", &wavecue::WheelTiming::midEnd},
    {L"MouseSlowMs", L"Fine from", &wavecue::WheelTiming::slow},
    {L"MouseLaunchMs", L"Launch pause", &wavecue::WheelTiming::launch},
    {L"PreviewSeekMs", L"Seek delay", &wavecue::WheelTiming::seek}
};
bool blockPlaylistDoubleClick=false;
bool blockArrowSeek=false;
bool navigateOutsideWaveCue=false;
HWND playlistWindow=nullptr;
bool InPlaylist(HWND h) {
    return h && playlistWindow && (h==playlistWindow || IsChild(playlistWindow,h));
}
bool protectWheelVolume=false;
HHOOK wheelHook=nullptr;
bool threadMiddleDown=false; // paired releases only
constexpr UINT WM_WAVE_HOVER_WHEEL=WM_APP+85;
int mouseRapidStep=5950, mouseRampMs=220;
bool accelerateWheel=true, controlEnabled=false, lastJog=false;
int minStep=250, maxStep=15000, rampMs=400;
DWORD cursorTimeout=5000;
wavecue::Navigation navigation;
constexpr UINT WM_WAVE_TOGGLE_PREVIEW=WM_APP+86;
bool invertPreviewWheel=false;
constexpr int legacyWheelSteps[]={250,500,1000,2000,5000,10000,15000,30000};
constexpr int wheelSteps[]={250,500,1000,1500,2000,2500,3000,3500,4000,4500,5000,10000,15000,30000};
constexpr int wheelLast=int(sizeof(wheelSteps)/sizeof(wheelSteps[0]))-1;
int wheelIndex=4, wheelRemainder=0;
int64_t wheelTarget=-1;
bool previewFromNav=false;
// Session anchor survives wheel seeks and waveform clicks.
int64_t previewOriginMs=-1;
DWORD lastWheelTick=0, pendingSeekDelay=0;
constexpr UINT_PTR wheelTimer=13, previewDisplayTimer=15;
bool previewDisplayActive=false;
void ResetWheel() {
    previewFromNav=false;
    if(g_hwnd && wheelTarget>=0) KillTimer(g_hwnd,wheelTimer);
    navigation={};
    wheelTarget=-1;
    wheelRemainder=0;
}
audition::Player previewPlayer;
// Only one preview stream exists. Catalogue ownership stays on the UI thread.
std::wstring cataloguePreviewPath;
void WlPreviewChanged();
void StopCataloguePreview() {
    if(cataloguePreviewPath.empty())return;
    cataloguePreviewPath.clear();
    previewPlayer.stop();
    WlPreviewChanged();
}
wavecue::CursorState CurrentCursor() {
    return wavecue::cursorState(g_mode==ModePreview,
        navigation.active(GetTickCount(),cursorTimeout)?navigation.position:-1,
        previewPlayer.positionMs.load(),wheelTarget,
        previewPlayer.status.load()==audition::Result::Playing?previewPlayer.requestedMs:-1);
}
std::wstring previewEndpoint;
std::vector<audition::Endpoint> previewDevices;
void ShowPropertiesWindow();
void ShowPropertiesPage(int page);
int64_t PlotDuration();
void StopPreview(bool restoreOrigin=false) {
    const auto origin=previewOriginMs;
    previewOriginMs=-1;
    previewEdit=ModeNone;
    ResetWheel();
    if(previewDisplayActive && g_hwnd) KillTimer(g_hwnd,previewDisplayTimer);
    previewDisplayActive=false;
    // Playlist selection changes stop waveform audition only.
    if(cataloguePreviewPath.empty())previewPlayer.stop();
    if(g_mode==ModePreview) g_mode=ModeNone;
    if(restoreOrigin && origin>=0 && g_wave)
        navigation=wavecue::previewStoppedCursor({origin,-1},PlotDuration(),GetTickCount());
}
void SavePreview() {
    const auto file=g_dataDir+L"\\preview.ini";
    if(!WritePrivateProfileStringW(L"Navigation",L"BlockPlaylistDoubleClick",blockPlaylistDoubleClick?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Navigation",L"BlockArrowSeek",blockArrowSeek?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Navigation",L"ProtectWheelVolume",protectWheelVolume?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Navigation",L"NavigateOutsideWaveCue",navigateOutsideWaveCue?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Navigation",L"Acceleration",accelerateWheel?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Navigation",L"ControlAPI",controlEnabled?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Preview",L"InvertWheel",invertPreviewWheel?L"1":L"0",file.c_str()) ||
       !WritePrivateProfileStringW(L"Preview",L"WheelStepMs",std::to_wstring(wheelSteps[wheelIndex]).c_str(),file.c_str()) ||
       !WritePrivateProfileStringW(L"Preview",L"Endpoint",previewEndpoint.c_str(),file.c_str()) ||
       !WritePrivateProfileStringW(L"Preview",L"Volume",std::to_wstring(previewPlayer.volume.load()).c_str(),file.c_str()))
        g_status=L"PREVIEW : sauvegarde des preferences impossible.";
}
void LoadPreview() {
    const auto file=g_dataDir+L"\\preview.ini";
    wchar_t id[1024]{};
    GetPrivateProfileStringW(L"Preview",L"Endpoint",L"",id,1024,file.c_str());
    previewEndpoint=id;
    auto setting=[&](const wchar_t* name,int fallback,int low,int high) {
        return std::clamp<int>(GetPrivateProfileIntW(L"Navigation",name,fallback,file.c_str()),low,high);
    };
    const int mode=GetPrivateProfileIntW(L"Energy",L"Profile",1,file.c_str());
    g_energyMode=mode==0?EnergyMode::V3:mode==2?EnergyMode::V4:EnergyMode::K1;
    loopModule=setting(L"LoopModule",0,0,1)!=0;
    accelerateWheel=setting(L"Acceleration",1,0,1)!=0;
    controlEnabled=setting(L"ControlAPI",0,0,1)!=0;
    cursorTimeout=setting(L"TimeoutMs",5000,1000,60000);
    minStep=setting(L"MinStepMs",250,1,30000);
    maxStep=setting(L"MaxStepMs",15000,minStep,30000);
    blockPlaylistDoubleClick=setting(L"BlockPlaylistDoubleClick",0,0,1)!=0;
    blockArrowSeek=setting(L"BlockArrowSeek",0,0,1)!=0;
    protectWheelVolume=setting(L"ProtectWheelVolume",0,0,1)!=0;
    navigateOutsideWaveCue=setting(L"NavigateOutsideWaveCue",0,0,1)!=0;
    mouseRapidStep=setting(L"MouseRapidStepMs",5950,1,30000);
    mouseRampMs=setting(L"MouseRampMs",220,100,1000);
    wheelTiming={};
    for(const auto& field:timingFields) {
        int& value=wheelTiming.*field.member;
        value=setting(field.key,value,0,9999);
    }
    if(!wheelTiming.valid(mouseRampMs)) {
        wheelTiming.deriveMiddle();
        if(!wheelTiming.valid(mouseRampMs)) wheelTiming={};
    } else if(GetPrivateProfileIntW(L"Navigation",L"MouseMidStartMs",0,file.c_str())==0) {
        wheelTiming.deriveMiddle(); // legacy overrides only had the outer thresholds
    }
    rampMs=setting(L"RampMs",400,100,1000);
    invertPreviewWheel=GetPrivateProfileIntW(L"Preview",L"InvertWheel",0,file.c_str())!=0;
    const int legacyIndex=std::clamp<int>(GetPrivateProfileIntW(L"Preview",L"WheelIndex",3,file.c_str()),0,7);
    const int savedStep=GetPrivateProfileIntW(L"Preview",L"WheelStepMs",legacyWheelSteps[legacyIndex],file.c_str());
    for(int i=0;i<=wheelLast;++i) if(wheelSteps[i]==savedStep) {wheelIndex=i;break;}
    previewPlayer.volume=std::clamp<int>(GetPrivateProfileIntW(L"Preview",L"Volume",25,file.c_str()),0,100);
}
void PollPreview(HWND hwnd) {
    if(g_mode!=ModePreview) return;
    const auto state=previewPlayer.status.load();
    if(state==audition::Result::Idle || (state==audition::Result::Finished && wheelTarget>=0)) return;
    if(state==audition::Result::Playing) {
        if(!previewDisplayActive)
            previewDisplayActive=SetTimer(hwnd,previewDisplayTimer,100,nullptr)!=0;
        InvalidateRect(hwnd,&g_plot,FALSE);
        RECT band{};
        GetClientRect(hwnd,&band);
        band.top=band.bottom-54;
        InvalidateRect(hwnd,&band,FALSE);
        return;
    }
    StopPreview(true);
    g_status=state==audition::Result::Finished?L"PREVIEW : fin du titre.":
        state==audition::Result::OutputError?L"PREVIEW : sortie indisponible. Verifiez Audio Preview.":
        L"PREVIEW : lecture impossible. Verifiez le fichier ou le format.";
    InvalidateRect(hwnd,nullptr,FALSE);
}

// Caller must hold g_taskMutex. Retry preempted work only within its original job.
bool RetryInterruptedTaskLocked(const Task& task) {
    if (TaskCurrent(task)) return false;
    if (g_backgroundPreempt.load()) {
        if (task.index && task.generation == g_indexGeneration.load())
            g_indexTasks.push_front(task);
        else if (task.batch && task.generation == g_batchGeneration.load())
            g_batchTasks.push_front(task);
    }
    return true;
}

// Shared analysis path for the ordinary decoder and Turbo Index.
std::unique_ptr<Result> ProcessAnalysisTask(Task task,bool mfReady,int slot=-1) {
    auto result = std::make_unique<Result>();
    result->task = task;
    const auto hasExt = [&](const wchar_t* ext) {
        const size_t n = wcslen(ext);
        return task.path.size() >= n &&
            _wcsicmp(task.path.c_str() + task.path.size() - n, ext) == 0;
    };
    // If metadata was indexed earlier, avoid repeating the key probe
    // and preserve BPM when the full waveform has yet to be generated.
    int indexedKey=-2,indexedBpm=-2;
    if(task.index) {
        ReadTrackMetadata(task,indexedKey,indexedBpm);
        task.doKey=indexedKey==-2;
        task.doBpm=indexedBpm==-2;
    } else {
        // A full waveform requested after indexing must not repeat
        // the expensive musical-key analysis from the metadata sidecar.
        if(ReadKeyCache(task)!=-2) task.doKey=false;
    }
    // Missing BPM can be estimated from an existing cached RMS envelope.
    task.doEnergy=task.doEnergy && g_energyEnabled.load();
    std::optional<double> previousEnergy;
    unsigned char previousK1=0;
    EnergyVariant previousV4;
    bool energyCached=ReadEnergy(task,previousEnergy,&previousK1,task.doEnergy,&previousV4);
    if(energyCached)task.doEnergy=false;
    auto cachedWave = LoadCache(task);
    TurboDescribe(slot,task.path,L"Decoding / Key / Energy");
    const uint64_t decodeStart = GetTickCount64();
    if (cachedWave && !task.doEnergy && (!task.doKey || cachedWave->harmonicKey != -2))
        result->wave = std::move(cachedWave);
    else if (hasExt(L".flac")) result->wave = DecodeFlac(task, result->error);
    else if (hasExt(L".ogg") || hasExt(L".oga"))
        result->wave = DecodeOgg(task, result->error);
    else if (hasExt(L".aif") || hasExt(L".aiff") || hasExt(L".aifc"))
        result->wave = DecodeAiff(task, result->error);
    else if (mfReady) result->wave = DecodeWithMF(task, result->error);
    else result->error = L"Windows Media Foundation n'est pas disponible.";
    if (result->wave && !result->wave->fromCache)
        result->wave->decodeMs = GetTickCount64() - decodeStart;
    if (!TaskCurrent(task)) return result;
    if (result->wave) {
        if(task.index) {
            if(!task.doKey) result->wave->harmonicKey=indexedKey;
            if(!task.doBpm) result->wave->bpm=indexedBpm;
        } else if(result->wave->bpm == -2) {
            // Reuse a previously indexed tempo when the full waveform
            // is requested later; never run BTrack a second time.
            int key=-2,bpm=-2;
            ReadTrackMetadata(task,key,bpm);
            result->wave->bpm=bpm;
        }
        // BTrack class ABI is consistent across the plugin and static library.
        // Run the experimental BPM estimator after decoding on the worker thread.
        if (task.doBpm && result->wave->bpm == -2) {
            TurboDescribe(slot,task.path,L"BPM");
            const uint64_t bpmStart = GetTickCount64();
            result->wave->bpm = EstimateBpmFromRms(*result->wave, task);
            result->wave->bpmMs = GetTickCount64() - bpmStart;
        }
        if(energyCached){
            result->wave->energyDone=true;
            result->wave->energyScore=previousEnergy;
            result->wave->k1=previousK1;
            result->wave->variant=previousV4;
        }
        TurboDescribe(slot,task.path,L"Saving cache");
        if(task.doEnergy && result->wave->energyDone && TaskCurrent(task) && result->error.empty())
            SaveEnergy(task,result->wave->energyScore,result->wave->k1,result->wave->variant);
        result->wave->bpmDouble = ReadBpmChoice(task.path);
        if (TaskCurrent(task)) {
            if(task.index) {
                WriteTrackMetadata(task,result->wave->harmonicKey,
                                   result->wave->bpm);
                // No waveform is created during metadata-only indexing.
            } else if (result->wave->fromCache) {
                WriteTrackMetadata(task,result->wave->harmonicKey,result->wave->bpm);
            } else SaveCache(task, *result->wave);
        }
    }
    return result;
}

void WorkerMain() {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comReady = SUCCEEDED(comHr);
    const HRESULT mfHr = comReady ? MFStartup(MF_VERSION, MFSTARTUP_LITE) : E_FAIL;
    const bool mfReady = SUCCEEDED(mfHr);
    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lk(g_taskMutex);
            g_taskWake.wait(lk, [] { return g_workerStop || g_pendingTask != nullptr ||
                g_pendingPlayingTask != nullptr || !g_batchTasks.empty() || !g_indexTasks.empty(); });
            if (g_workerStop) break;
            const auto foreground = wavecue::next_wave_queue(
                !!g_pendingTask, !!g_pendingPlayingTask);
            if (foreground == wavecue::WaveQueue::Playing) {
                task = *g_pendingPlayingTask; g_pendingPlayingTask.reset();
            } else if (foreground == wavecue::WaveQueue::Selected) {
                task = *g_pendingTask; g_pendingTask.reset();
            } else if (!g_batchTasks.empty()) {
                task = g_batchTasks.front(); g_batchTasks.pop_front();
            } else {
                task = g_indexTasks.front(); g_indexTasks.pop_front();
            }
            g_backgroundPreempt.store(false);
        }
        auto result=ProcessAnalysisTask(task,mfReady);
        {
            std::lock_guard<std::mutex> lk(g_taskMutex);
            if (RetryInterruptedTaskLocked(task)) continue;
            if (task.index) {
                ++g_indexCompleted;
                if(g_indexCompleted.load() >= g_indexTotal.load()) g_indexRunning=false;
            } else if (task.batch) {
                ++g_batchCompleted;
            } else if (task.playing) g_completedPlaying = std::move(result);
            else g_completed = std::move(result);
        }
        if (HWND target = g_noticeHwnd.load()) PostMessageW(target, WM_WAVE_RESULT, 0, 0);
    }
    if (mfReady) MFShutdown();
    if (comReady) CoUninitialize();
}

std::wstring PlaylistPath(int index) {
    if (index < 0 || !g_winamp || !IsWindow(g_winamp)) return L"";
    auto p = SendMessageW(g_winamp, WM_WA_IPC, static_cast<WPARAM>(index), IPC_GETPLAYLISTFILEW);
    if (p > 1) return reinterpret_cast<const wchar_t*>(p);
    auto narrow = SendMessageW(g_winamp, WM_WA_IPC, static_cast<WPARAM>(index), IPC_GETPLAYLISTFILE);
    if (narrow <= 1) return L"";
    auto s = reinterpret_cast<const char*>(narrow);
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring wide(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s, -1, &wide[0], n);
    wide.pop_back();
    return wide;
}



// Winamp SDK IPC_GET_EXTENDED_FILE_INFO[W], length is in milliseconds.
struct PlaylistLengthInfoW {
    const wchar_t* filename;
    const wchar_t* metadata;
    wchar_t* ret;
    size_t retlen;
};
struct PlaylistLengthInfoA {
    const char* filename;
    const char* metadata;
    char* ret;
    size_t retlen;
};
constexpr int64_t kMaxClockTrackMs = 31LL * 24 * 60 * 60 * 1000;

int64_t ParseClockNumber(const wchar_t* text, int64_t maximum) {
    wchar_t* end = nullptr;
    const int64_t n = std::wcstoll(text, &end, 10);
    if (end == text) return -1;
    while (*end && std::iswspace(*end)) ++end;
    return *end || n < 0 || n > maximum ? -1 : n;
}

std::wstring ClockIniPath() {
    const auto wide = SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETINIFILEW);
    if (wide > 1) return reinterpret_cast<const wchar_t*>(wide);
    const auto narrow = SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETINIFILE);
    if (narrow <= 1) return {};
    const auto* path = reinterpret_cast<const char*>(narrow);
    const int count = MultiByteToWideChar(CP_ACP, 0, path, -1, nullptr, 0);
    if (count <= 1) return {};
    std::wstring result(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_ACP, 0, path, -1, &result[0], count);
    result.pop_back();
    return result;
}

int64_t ClockDsOption(const std::wstring& ini, const std::wstring& key) {
    wchar_t buf[32]{};
    GetPrivateProfileStringW(L"out_ds", key.c_str(), L"", buf, 32, ini.c_str());
    return ParseClockNumber(buf, 600000);
}

int64_t ClockDsFade(const std::wstring& ini, const std::wstring& key) {
    const auto on = ClockDsOption(ini, key + L".on");
    if (on == 0) return 0;
    if (on != 1) return -1;
    const auto useDefault = ClockDsOption(ini, key + L".usedef");
    if (useDefault == 1) return ClockDsOption(ini, L"cfg_def_fade");
    if (useDefault == 0) return ClockDsOption(ini, key + L".time");
    return -1;
}

void ReadClockFades(PlaylistClockJob& job) {
    const auto selected = SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETOUTPUTPLUGIN);
    if (selected <= 1) return;
    const char* name = reinterpret_cast<const char*>(selected);
    const char* base = name;
    for (const char* p = name; *p; ++p)
        if (*p == '\\' || *p == '/') base = p + 1;
    if (_stricmp(base, "out_ds.dll") != 0) return;
    const auto ini = ClockIniPath();
    if (ini.empty()) return;
    const auto buffer = ClockDsOption(ini, L"cfg_buf_ms");
    const auto natural = ClockDsFade(ini, L"cfg_fade_stop");
    const auto stop = ClockDsFade(ini, L"cfg_fade_pause");
    if (buffer < 0 || natural < 0 || stop < 0) return;
    const auto fades = wavecue::playlist_fades(natural, stop, buffer);
    job.fadeKnown = true;
    job.naturalFade = fades.natural_ms;
    job.stopFade = fades.stop_ms;
}

int64_t ClockTrackDuration(const std::wstring& path, const FileStamp& stamp) {
    const int64_t cached = ReadCachedDuration(path, stamp);
    if (cached > 0) return cached;
    wchar_t value[64]{};
    PlaylistLengthInfoW info{path.c_str(), L"length", value, 64};
    if (SendMessageW(g_winamp, WM_WA_IPC, reinterpret_cast<WPARAM>(&info),
                     IPC_GET_EXTENDED_FILE_INFOW) == 1) {
        value[63] = 0;
        const auto n = ParseClockNumber(value, kMaxClockTrackMs);
        if (n > 0) return n;
    }
    // Old Winamp 5 builds/decoders may only implement the ANSI query.
    BOOL lossy = FALSE;
    const int len = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, path.c_str(),
        -1, nullptr, 0, nullptr, &lossy);
    if (len <= 1 || lossy) return -1;
    std::string narrow(static_cast<size_t>(len), '\0');
    if (!WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, path.c_str(),
        -1, &narrow[0], len, nullptr, &lossy) || lossy) return -1;
    char result[64]{};
    PlaylistLengthInfoA oldInfo{narrow.c_str(), "length", result, 64};
    if (SendMessageW(g_winamp, WM_WA_IPC, reinterpret_cast<WPARAM>(&oldInfo),
                     IPC_GET_EXTENDED_FILE_INFO) != 1) return -1;
    result[63] = 0;
    wchar_t converted[64]{};
    if (!MultiByteToWideChar(CP_ACP, 0, result, -1, converted, 64)) return -1;
    const auto n = ParseClockNumber(converted, kMaxClockTrackMs);
    return n > 0 ? n : -1;
}

std::wstring PlaylistClockText() {
    if (g_playlistClock) return L"CALCULATING...";
    return wavecue::display_time(g_playlistTotal,true);
}

void FinishPlaylistClock(HWND hwnd) {
    KillTimer(hwnd, TIMER_PLAYLIST_TOTAL);
    auto job = std::move(g_playlistClock);
    if (!job) return;
    g_playlistPartial = job->unknown > 0 || job->missing > 0 || !job->fadeKnown;
    g_playlistTotal = (job->known || job->paths.empty()) ?
        wavecue::playlist_total_ms(job->timings, job->naturalFade, job->stopFade) : -1;
    g_status = L"Playlist estimee : " + std::to_wstring(job->known) + L" titre(s)";
    if (job->missing) g_status += L", " + std::to_wstring(job->missing) + L" introuvable(s)";
    if (job->unknown) g_status += L", " + std::to_wstring(job->unknown) + L" duree(s) inconnue(s)";
    if (!job->fadeKnown) g_status += L" | transitions non determinees";
    else g_status += L" | fondu fin / stop : " + TimeLabel(job->naturalFade) + L" / " +
        TimeLabel(job->stopFade);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void TickPlaylistClock(HWND hwnd) {
    if (!g_playlistClock || g_playlistClockInTick) return;
    g_playlistClockInTick = true;
    auto& job = *g_playlistClock;
    const ULONGLONG start = GetTickCount64();
    // Yield between batches so the existing Winamp/Cue polling remains live.
    for (int count = 0; count < 4 && job.next < job.paths.size(); ++count) {
        const auto& path = job.paths[job.next++];
        FileStamp stamp{};
        if (path.find(L"://") != std::wstring::npos ||
            (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\')) {
            // Avoid internet/UNC queries during a simple local playlist scan.
            ++job.unknown;
            job.timings.push_back({});
        } else if (path.empty() || !ReadFileStamp(path, stamp)) {
            ++job.missing;
        } else {
            const auto duration = ClockTrackDuration(path, stamp);
            if (duration > 0) {
                job.timings.push_back(wavecue::playlist_timing(duration, LoadCues(path), job.masterAuto, job.loops));
                ++job.known;
            } else {
                job.timings.push_back({});
                ++job.unknown;
            }
        }
        if (GetTickCount64() - start >= 12) break;
    }
    g_playlistClockInTick = false;
    if (job.next == job.paths.size()) FinishPlaylistClock(hwnd);
}

void StartPlaylistClock(HWND hwnd) {
    if (!g_winamp || !IsWindow(g_winamp) || g_playlistClockInTick) return;
    KillTimer(hwnd, TIMER_PLAYLIST_TOTAL);
    auto job = std::make_unique<PlaylistClockJob>();
    job->masterAuto = g_masterAuto;
    job->loops=loopModule;
    ReadClockFades(*job);
    const int count = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETLISTLENGTH));
    if (count < 0) {
        g_playlistClock.reset();
        g_playlistTotal = -1;
        g_status = L"Playlist indisponible.";
        return;
    }
    // Snapshot the order, including repeated titles. The result stays static
    // until the next click, even if Winamp's playlist is later edited.
    job->paths.reserve(static_cast<size_t>(count));
    job->timings.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) job->paths.push_back(PlaylistPath(i));
    g_playlistClock = std::move(job);
    g_playlistTotal = -1;
    g_playlistPartial = false;
    if (count == 0) {
        FinishPlaylistClock(hwnd);
    } else if (!SetTimer(hwnd, TIMER_PLAYLIST_TOTAL, 20, nullptr)) {
        g_playlistClock.reset();
        g_status = L"Calcul du temps indisponible.";
    } else {
        g_status = L"Calcul de la playlist (durees et reperes uniquement)...";
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Maintenance, SDK sources and regression checklist: docs/EARLY_CUE_IN.md
// Early Cue-In: DirectSound output callbacks. SDK Out_Module v0x10 and v0x11
// share the same 32-bit layout; v0x11 only changes description encoding.
// Reference: https://github.com/alexfreud/winamp/blob/community/Src/Winamp/OUT.H
// No executable code or files patched.
struct CueOutputModule {
    int version;
    char* description;
    intptr_t id;
    HWND mainWindow;
    HINSTANCE dllInstance;
    void (__cdecl *config)(HWND);
    void (__cdecl *about)(HWND);
    void (__cdecl *init)();
    void (__cdecl *quit)();
    int (__cdecl *open)(int,int,int,int,int);
    void (__cdecl *close)();
    int (__cdecl *write)(char*,int);
    int (__cdecl *canWrite)();
    int (__cdecl *isPlaying)();
    int (__cdecl *pause)(int);
    void (__cdecl *setVolume)(int);
    void (__cdecl *setPan)(int);
    void (__cdecl *flush)(int);
};
static_assert(sizeof(void*) == 4 && offsetof(CueOutputModule, open) == 36 &&
              offsetof(CueOutputModule, flush) == 68, "Unexpected Winamp output ABI");

CueOutputModule* g_cueOut = nullptr;
int g_attachedOutputAbi = 0;
decltype(CueOutputModule::open) g_originalOpen = nullptr;
decltype(CueOutputModule::close) g_originalClose = nullptr;
decltype(CueOutputModule::write) g_originalWrite = nullptr;
decltype(CueOutputModule::flush) g_originalFlush = nullptr;
DWORD g_cueUiThread = 0;
// Read the actual filename from each native decoder's Play callback.
// The SDK IN2.H ANSI and Unicode variants share these Win32 offsets.
struct CueInputModule {
    uint32_t version;
    char* description;
    HWND mainWindow;
    HINSTANCE dllInstance;
    char* extensions;
    int seekable;
    int outputFlags;
    void* beforePlay[7];
    int (__cdecl *play)(const void*);
    void* beforeSeek[6];
    void (__cdecl *seek)(int);
};
static_assert(offsetof(CueInputModule, play) == 56 &&
              offsetof(CueInputModule, seek) == 84, "Unexpected input ABI");
struct CueDecoder {
    const wchar_t* label;
    const wchar_t* dll;
    const wchar_t* ext1;
    const wchar_t* ext2;
    CueInputModule* input = nullptr;
    decltype(CueInputModule::play) play = nullptr;
    decltype(CueInputModule::seek) seek = nullptr;
};
CueDecoder g_cueDecoders[] = {
    {L"FLAC", L"in_flac.dll", L".flac", nullptr},
    {L"MP3", L"in_mp3.dll", L".mp3", nullptr},
    {L"OGG", L"in_vorbis.dll", L".ogg", L".oga"},
    {L"M4A", L"in_mp4.dll", L".m4a", nullptr},
    {L"AIFF", L"in_wave.dll", L".aiff", L".aif"}
};
constexpr size_t kCueDecoderCount = sizeof(g_cueDecoders) / sizeof(g_cueDecoders[0]);
// Pack decoder index + 1 and target milliseconds into one atomic request.
// The audio thread consumes the whole request at Open, never a stale pair.
std::atomic<uint64_t> g_earlyRequest{0};
std::atomic<int> g_earlyExpectedFlush{-1}, g_earlyConfirmed{-1};
std::wstring g_earlyCuePath; // UI thread only

std::atomic<bool> g_cueHookLive{false};
std::atomic<bool> g_cueHookAuto{false};
// Upper 32 bits: generation; lower 31 bits: remaining byte budget;
// bit 31: unsigned 8-bit PCM. CAS prevents stale writes consuming a new gate.
std::atomic<uint64_t> g_gateState{0};
constexpr uint32_t kGateUnsigned = 0x80000000u;
constexpr uint32_t kGateBudget = 0x7fffffffu;

void SetCueGate(uint32_t budget = 0, bool unsignedPcm = false) {
    uint64_t old = g_gateState.load();
    uint64_t next;
    do {
        next = ((old + (uint64_t(1) << 32)) & 0xffffffff00000000ULL) |
               budget | (unsignedPcm && budget ? kGateUnsigned : 0u);
    } while (!g_gateState.compare_exchange_weak(old, next));
}

int __cdecl CueOutputOpen(int rate, int channels, int bits, int buffer, int prebuffer) {
    SetCueGate();
    const uint64_t request = g_earlyRequest.exchange(0);
    const uint32_t decoder = static_cast<uint32_t>(request >> 32);
    const int target = static_cast<int>(request & 0xffffffffu);
    const auto seek = decoder > 0 && decoder <= kCueDecoderCount
        ? g_cueDecoders[decoder - 1].seek : nullptr;
    const int result = g_originalOpen(rate, channels, bits, buffer, prebuffer);
    if (result >= 0 && target > 0 && seek &&
        g_cueHookLive.load() && g_cueHookAuto.load() &&
        rate > 0 && rate <= 384000 && channels > 0 && channels <= 8 &&
        (bits == 8 || bits == 16 || bits == 24 || bits == 32)) {
        // Each verified native decoder schedules its own seek (flag, event,
        // or APC). Request before returning from Open. The bounded PCM
        // guard also covers codecs that produce a block before seeking.
        const uint32_t budget = static_cast<uint32_t>(rate * channels * (bits / 8) * 5);
        SetCueGate(budget, bits == 8);
        g_earlyExpectedFlush.store(target);
        seek(target);
    }
    return result;
}

int __cdecl CueOutputWrite(char* data, int len) {
    if (!g_cueHookLive.load() || !g_cueHookAuto.load() ||
        !data || len <= 0 || len > 8192)
        return g_originalWrite(data, len);
    uint64_t old = g_gateState.load();
    const uint32_t remaining = static_cast<uint32_t>(old) & kGateBudget;
    if (!remaining) return g_originalWrite(data, len);
    const auto muted = std::min(remaining, static_cast<uint32_t>(len));
    // Output SDK accepts <=8192 bytes synchronously. Keep decoder buffers,
    // DSP/visualization data and byte count untouched.
    char copy[8192];
    std::memcpy(copy, data, static_cast<size_t>(len));
    std::memset(copy, (old & kGateUnsigned) ? 0x80 : 0, muted);
    const int result = g_originalWrite(copy, len);
    if (result == 0)
        g_gateState.compare_exchange_strong(old, old - muted);
    return result;
}

void __cdecl CueOutputFlush(int ms) {
    // A seek creates a new output position. Preserve the actual cue audio.
    g_originalFlush(ms);
    const int expected = g_earlyExpectedFlush.exchange(-1);
    if (expected > 0 && ms == expected)
        g_earlyConfirmed.store(expected);
    SetCueGate();
}

void __cdecl CueOutputClose() {
    g_earlyRequest.store(0);
    g_earlyExpectedFlush.store(-1);
    g_earlyConfirmed.store(-1);
    SetCueGate();
    g_originalClose();
}

template<class F>
bool SwapOutputCallback(F& slot, F expected, F replacement) {
    return InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(&slot), reinterpret_cast<PVOID>(replacement),
        reinterpret_cast<PVOID>(expected)) == reinterpret_cast<PVOID>(expected);
}

template<size_t I>
int __cdecl CueDecoderPlay(const void* file) {
    auto& decoder = g_cueDecoders[I];
    g_earlyRequest.store(0);
    g_earlyExpectedFlush.store(-1);
    g_earlyConfirmed.store(-1);
    if (GetCurrentThreadId() == g_cueUiThread) {
        g_earlyCuePath.clear();
        if (file && g_cueHookLive.load() && g_cueHookAuto.load()) {
            std::wstring path;
            if ((decoder.input->version & 0x0f000000u) == 0x0f000000u) {
                path = static_cast<const wchar_t*>(file);
            } else {
                const auto* ansi = static_cast<const char*>(file);
                const int n = MultiByteToWideChar(CP_ACP, 0, ansi, -1, nullptr, 0);
                if (n > 1) {
                    path.resize(static_cast<size_t>(n));
                    MultiByteToWideChar(CP_ACP, 0, ansi, -1, &path[0], n);
                    path.pop_back();
                }
            }
            auto matches = [&path](const wchar_t* ext) {
                if (!ext) return false;
                const size_t n = wcslen(ext);
                return path.size() > n &&
                    _wcsicmp(path.c_str() + path.size() - n, ext) == 0;
            };
            const bool supported = matches(decoder.ext1) || matches(decoder.ext2) ||
                (I == 4 && matches(L".aifc"));
            const bool switching = g_switchPendingMs >= 0 && GetTickCount64()<=g_switchPendingUntil &&
                _wcsicmp(path.c_str(), g_switchPendingPath.c_str()) == 0;
            if (supported && path.find(L"://") == std::wstring::npos) {
                const DWORD attr = GetFileAttributesW(path.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    // A manual start overrides the saved IN, including a click at zero.
                    int64_t target=g_switchPendingMs;
                    if(!switching) {
                        const Cues cues=LoadCues(path);
                        target=cues.auto_apply?cues.start_ms:-1;
                    }
                    if (target > 0 && target <= INT32_MAX) {
                        g_earlyCuePath = path;
                        g_earlyRequest.store((uint64_t(I + 1) << 32) |
                                             static_cast<uint32_t>(target));
                    }
                }
            }
        }
    }
    const int result = decoder.play(file);
    if (result != 0) {
        g_earlyRequest.store(0);
        g_earlyExpectedFlush.store(-1);
        g_earlyConfirmed.store(-1);
        SetCueGate();
    }
    return result;
}

template<size_t I>
bool InstallDecoderCueHook() {
    auto& decoder = g_cueDecoders[I];
    if (decoder.input) return true;
    HMODULE module = GetModuleHandleW(decoder.dll);
    if (!module) return false;
    using Getter = CueInputModule* (__cdecl*)();
    auto getter = reinterpret_cast<Getter>(GetProcAddress(module, "winampGetInModule2"));
    if (!getter) return false;
    auto* in = getter();
    MEMORY_BASIC_INFORMATION mem{};
    if (!in || !VirtualQuery(in, &mem, sizeof(mem)) || mem.State != MEM_COMMIT ||
        mem.AllocationBase != module ||
        (mem.Protect != PAGE_READWRITE && mem.Protect != PAGE_EXECUTE_READWRITE) ||
        reinterpret_cast<uintptr_t>(in) + sizeof(*in) >
            reinterpret_cast<uintptr_t>(mem.BaseAddress) + mem.RegionSize) return false;
    const uint32_t low = in->version & 0x00ffffffu;
    const uint32_t flags = in->version & 0xff000000u;
    if ((low != 0x100 && low != 0x101) ||
        (flags != 0 && flags != 0x0f000000u &&
         flags != 0xf0000000u && flags != 0xff000000u) ||
        in->mainWindow != g_winamp || in->dllInstance != module ||
        !(in->outputFlags & 1)) return false;
    auto valid = [module](auto fn) {
        MEMORY_BASIC_INFORMATION m{};
        if (!fn || !VirtualQuery(reinterpret_cast<LPCVOID>(fn), &m, sizeof(m)) ||
            m.State != MEM_COMMIT || m.AllocationBase != module) return false;
        return m.Protect == PAGE_EXECUTE || m.Protect == PAGE_EXECUTE_READ ||
               m.Protect == PAGE_EXECUTE_READWRITE || m.Protect == PAGE_EXECUTE_WRITECOPY;
    };
    if (!valid(in->play) || !valid(in->seek)) return false;
    HMODULE held = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, decoder.dll, &held)) return false;
    decoder.play = in->play;
    decoder.seek = in->seek;
    decoder.input = in;
    if (!SwapOutputCallback(in->play, decoder.play, &CueDecoderPlay<I>)) {
        decoder.input = nullptr;
        return false;
    }
    return true;
}

template<size_t I>
void RemoveDecoderCueHook() {
    auto& decoder = g_cueDecoders[I];
    if (decoder.input)
        SwapOutputCallback(decoder.input->play, &CueDecoderPlay<I>, decoder.play);
}

void RemoveCueOutputGate() {
    g_cueHookLive.store(false);
    RemoveDecoderCueHook<0>();
    RemoveDecoderCueHook<1>();
    RemoveDecoderCueHook<2>();
    RemoveDecoderCueHook<3>();
    RemoveDecoderCueHook<4>();
    g_earlyRequest.store(0);
    g_earlyExpectedFlush.store(-1);
    SetCueGate();
    if (!g_cueOut) return;
    SwapOutputCallback(g_cueOut->open, &CueOutputOpen, g_originalOpen);
    SwapOutputCallback(g_cueOut->write, &CueOutputWrite, g_originalWrite);
    SwapOutputCallback(g_cueOut->flush, &CueOutputFlush, g_originalFlush);
    SwapOutputCallback(g_cueOut->close, &CueOutputClose, g_originalClose);
    g_cueOut = nullptr;
    g_attachedOutputAbi = 0;
}

// UI-thread installation state; unsupported output selection is retried
// in case the user switches back to DirectSound.
enum class CueGateStatus { Waiting, Unavailable, Hook };
CueGateStatus g_cueGateStatus = CueGateStatus::Waiting;
bool g_cueGateRetry = true;
ULONGLONG g_cueGateNextTry = 0;

bool CueGateRejected(CueGateStatus status = CueGateStatus::Unavailable, bool retry = false) {
    g_cueGateStatus = status;
    g_cueGateRetry = retry;
    return false;
}

bool InstallCueOutputGate() {
    if (g_cueHookLive.load()) return true;
    const auto selected = reinterpret_cast<const char*>(
        SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETOUTPUTPLUGIN));
    if (!selected || reinterpret_cast<uintptr_t>(selected) <= 1 || !*selected)
        return CueGateRejected(CueGateStatus::Waiting, true);
    const char* name = selected;
    for (const char* p = selected; *p; ++p)
        if (*p == '\\' || *p == '/') name = p + 1;
    if (_stricmp(name, "out_ds.dll") != 0)
        return CueGateRejected(CueGateStatus::Unavailable, true);
    HMODULE ds = GetModuleHandleW(L"out_ds.dll");
    if (!ds) return CueGateRejected(CueGateStatus::Waiting, true);
    using Getter = CueOutputModule* (__cdecl*)();
    auto getter = reinterpret_cast<Getter>(GetProcAddress(ds, "winampGetOutModule"));
    if (!getter) return CueGateRejected();
    auto* out = getter();
    if (!out) return CueGateRejected(CueGateStatus::Waiting, true);
    MEMORY_BASIC_INFORMATION mem{};
    if (!VirtualQuery(out, &mem, sizeof(mem)) || mem.State != MEM_COMMIT ||
        (mem.Protect != PAGE_READWRITE && mem.Protect != PAGE_EXECUTE_READWRITE) ||
        reinterpret_cast<uintptr_t>(out) + sizeof(*out) >
            reinterpret_cast<uintptr_t>(mem.BaseAddress) + mem.RegionSize)
        return CueGateRejected();
    if (out->version != 0x10 && out->version != 0x11)
        return CueGateRejected();
    // The SDK explicitly deprecates historic numeric module IDs. Validate
    // provenance instead: out_ds may delegate its module to in_wm.dll.
    HMODULE owner = reinterpret_cast<HMODULE>(mem.AllocationBase);
    HMODULE wm = GetModuleHandleW(L"in_wm.dll");
    if (owner != ds && (!wm || owner != wm))
        return CueGateRejected();
    if (out->mainWindow != g_winamp || out->dllInstance != ds)
        return CueGateRejected(CueGateStatus::Waiting, true);
    auto validCallback = [ds, wm](auto fn) {
        MEMORY_BASIC_INFORMATION code{};
        if (!fn || !VirtualQuery(reinterpret_cast<LPCVOID>(fn), &code, sizeof(code)) ||
            code.State != MEM_COMMIT) return false;
        const DWORD protect = code.Protect;
        return (code.AllocationBase == ds || (wm && code.AllocationBase == wm)) &&
               (protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
                protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY);
    };
    if (!validCallback(out->open) || !validCallback(out->close) ||
        !validCallback(out->write) || !validCallback(out->flush))
        return CueGateRejected();
    // Keep callbacks resident even if Winamp tries to unload a plugin while
    // a decoder has a callback in flight. Restart Winamp to remove this build.
    HMODULE held = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"out_ds.dll", &held) ||
        (wm && !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"in_wm.dll", &held)) ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&g_plugin), &held))
        return CueGateRejected();
    g_cueUiThread = GetCurrentThreadId();
    g_originalOpen = out->open;
    g_originalClose = out->close;
    g_originalWrite = out->write;
    g_originalFlush = out->flush;
    g_cueOut = out;
    if (!SwapOutputCallback(out->open, g_originalOpen, &CueOutputOpen) ||
        !SwapOutputCallback(out->close, g_originalClose, &CueOutputClose) ||
        !SwapOutputCallback(out->write, g_originalWrite, &CueOutputWrite) ||
        !SwapOutputCallback(out->flush, g_originalFlush, &CueOutputFlush)) {
        RemoveCueOutputGate();
        return CueGateRejected();
    }
    g_cueHookAuto.store(g_masterAuto && g_earlyInEnabled);
    g_attachedOutputAbi = out->version;
    g_cueHookLive.store(true);
    g_cueGateRetry = false;
    g_cueGateStatus = CueGateStatus::Hook;
    return true;
}

constexpr int ID_CUE_DECODER_FIRST = 5900;

wavecue::CueOutputSelection CurrentCueOutput() {
    using Selection=wavecue::CueOutputSelection;
    const auto value=SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETOUTPUTPLUGIN);
    if(static_cast<uintptr_t>(value)<=1) return Selection::Unknown;
    const char* name=reinterpret_cast<const char*>(value);
    if(!*name) return Selection::Unknown;
    for(const char* p=name; *p; ++p)
        if(*p=='\\' || *p=='/') name=p+1;
    return _stricmp(name,"out_ds.dll")==0 ? Selection::DirectSound : Selection::Other;
}

void SetCueDiagnosticText(HWND label,const wchar_t* text) {
    if(!label) return;
    wchar_t current[96]{};
    GetWindowTextW(label,current,96);
    if(wcscmp(current,text)!=0) SetWindowTextW(label,text);
}

// Run on the UI thread only. Query selection even after installation because
// Winamp can switch outputs while the original DirectSound module stays pinned.
void UpdateEarlyInDiagnostic(bool force=false) {
    if(!g_earlyInDiagnosticLabel || !IsWindow(g_earlyInDiagnosticLabel)) return;
    static ULONGLONG nextRefresh=0;
    const auto now=GetTickCount64();
    if(!force && now<nextRefresh) return;
    nextRefresh=now+1000;
    unsigned attached=0;
    for(const auto& decoder:g_cueDecoders) if(decoder.input) ++attached;
    const wavecue::CueDiagnostic state{g_earlyInEnabled,g_masterAuto,
        g_earlyInEnabled ? CurrentCueOutput() : wavecue::CueOutputSelection::Unknown,
        g_attachedOutputAbi,g_cueGateStatus==CueGateStatus::Waiting,attached,kCueDecoderCount};
    SetCueDiagnosticText(g_earlyInDiagnosticLabel,state.summary().c_str());
    for(size_t i=0;i<kCueDecoderCount;++i) {
        const auto& decoder=g_cueDecoders[i];
        HWND label=GetDlgItem(g_propertiesHwnd,ID_CUE_DECODER_FIRST+static_cast<int>(i));
        SetCueDiagnosticText(label,state.decoder(decoder.input!=nullptr,
            decoder.input || GetModuleHandleW(decoder.dll)!=nullptr));
    }
}

void UpdateCueGateStatus() {
    if (!g_hwnd) return;
    const ULONGLONG now = GetTickCount64();
    if (g_earlyInEnabled && g_cueGateRetry && now >= g_cueGateNextTry) {
        g_cueGateNextTry = now + 1000;
        InstallCueOutputGate();
    }
    static ULONGLONG nextDecoderTry = 0;
    if (g_earlyInEnabled && g_cueHookLive.load() && now >= nextDecoderTry) {
        nextDecoderTry = now + 1000;
        InstallDecoderCueHook<0>();
        InstallDecoderCueHook<1>();
        InstallDecoderCueHook<2>();
        InstallDecoderCueHook<3>();
        InstallDecoderCueHook<4>();
    }
    UpdateEarlyInDiagnostic();
}

void CancelAnalysis() {
    ++g_generation;
    std::lock_guard<std::mutex> lk(g_taskMutex);
    g_pendingTask.reset();
    g_completed.reset();
    g_selectedLoad = wavecue::WaveQueue::None;
    g_progress = 0;
}

void Layout(int width, int height);
void RequestLoad();
void UpdatePropertiesProgress();
std::wstring AnalysisMetrics(const WaveData& wave, const Task& task);
void UpdateAnalysisMetricsLabel();

void RefreshButtonLayout() {
    if (!g_hwnd || !IsWindow(g_hwnd)) return;
    RECT client{};
    if (GetClientRect(g_hwnd, &client))
        Layout(client.right - client.left, client.bottom - client.top);
}

// The upper waveform is usable even when Winamp has no playhead yet.
bool SeekReady() {
    return g_playingIndex>=0 && !g_playingPath.empty() &&
           g_playingWave && g_playingWave->duration_ms>0;
}

void PlayingWaveReady() {
    if(!g_hwnd) return;
    RECT area=g_playingPlot; area.right+=27;
    InvalidateRect(g_hwnd,&area,FALSE);
    for(auto& button:g_buttons) {
        if(button.id!=BUTTON_SEEK) continue;
        button.enabled=SeekReady();
        InvalidateRect(g_hwnd,&button.bounds,FALSE);
        break;
    }
}

// Share one decoded waveform whenever the selected file is also playing.
// This is a UI-thread pointer handoff, not a second analysis or a seek.
void SyncSelectedWaveToPlaying() {
    if (!g_wave || g_selectedPath.empty() || g_playingPath.empty() ||
        _wcsicmp(g_selectedPath.c_str(), g_playingPath.c_str()) != 0) return;
    g_playingWave = g_wave;
    g_playingMetaKey = g_wave->harmonicKey;
    g_playingMetaBpm = g_wave->bpm;
    PlayingWaveReady();
}

void ChangeSelected(int index, const std::wstring& path) {
    if (g_selectedIndex == index && g_selectedPath == path) return;
    StopPreview();
    CancelAnalysis();
    g_selectedIndex = index;
    g_selectedPath = path;
    g_selectedMetaKey=-2; g_selectedMetaBpm=-2; g_selectedEnergy.reset();
    g_cues = LoadCues(path);
    g_wave.reset();
    g_mode = ModeNone;
    g_marker = MarkerNone;
    g_markerIndex = -1;
    g_dragging = false;
    if (path.empty()) {
        g_status = L"Selectionnez un titre dans le Playlist Editor.";
    } else {
        // Playlist browsing is read-only: show previously analysed waveform
        // and Camelot key immediately, without starting a new decoder task.
        FileStamp stamp{};
        if (ReadFileStamp(path, stamp)) {
            Task cacheTask{path, stamp, g_generation.load(), false};
            ApplyAnalysisChoices(cacheTask);
            ReadTrackMetadata(cacheTask,g_selectedMetaKey,g_selectedMetaBpm);
            g_wave = LoadCache(cacheTask);
            if(!g_wave)ReadEnergy(cacheTask,g_selectedEnergy,&g_selectedK1,false,&g_selectedV4);
        }
        if (g_wave) {
            Task probe{};
            ApplyAnalysisChoices(probe);
            g_lastAnalysisMetrics = AnalysisMetrics(*g_wave, probe);
            UpdateAnalysisMetricsLabel();
            SyncSelectedWaveToPlaying();
            g_status = g_wave->harmonicKey >= -1
                ? L"Waveform et tonalite lues depuis le cache."
                : L"Waveform en cache. Cliquez sur Load pour calculer la tonalite.";
        } else {
            g_status = (g_selectedMetaKey!=-2 || g_selectedMetaBpm!=-2)
                ? L"Key/BPM en cache. Cliquez sur Load pour la waveform."
                : L"Waveform vide. Cliquez sur Show/Load Waveform.";
        }
    }
    RefreshButtonLayout();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    if (g_autoAnalyzeSelection && !g_selectedPath.empty()) {
        FileStamp stamp{};
        if (ReadFileStamp(g_selectedPath, stamp)) {
            Task probe{g_selectedPath, stamp};
            ApplyAnalysisChoices(probe);
            if (!g_wave || !AnalysisComplete(*g_wave, probe)) RequestLoad();
        }
    }
}

void RequestLoad() {
    if (g_selectedPath.empty()) return;
    // Drop only old selection work. A playing-owned decode is independent.
    CancelAnalysis();
    FileStamp stamp{};
    if (!ReadFileStamp(g_selectedPath, stamp)) {
        g_status = L"Fichier local introuvable (les streams ne sont pas pris en charge).";
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    Task task{g_selectedPath, stamp, g_generation.load()};
    ApplyAnalysisChoices(task);
    ReadTrackMetadata(task,g_selectedMetaKey,g_selectedMetaBpm);
    if (auto cached = LoadCache(task)) {
        const bool ready = AnalysisComplete(*cached, task);
        g_wave = std::move(cached);
        SyncSelectedWaveToPlaying();
        if (ready) {
            g_lastAnalysisMetrics = AnalysisMetrics(*g_wave, task);
            UpdateAnalysisMetricsLabel();
            g_selectedLoad = wavecue::WaveQueue::None;
            g_status = L"Waveform et tonalite lues depuis le cache.";
            RefreshButtonLayout();
            InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
        // Existing waveform remains visible while user-requested analysis runs.
        g_status = L"Waveform en cache. Analyse complementaire...";
    } else g_wave.reset();
    g_progress = 0;
    // Share a playing-owned job, without giving the selection permission to
    // cancel it. Otherwise submit a normal, cancellable selection request.
    g_selectedLoad = wavecue::selected_wave_owner(
        _wcsicmp(g_playingPath.c_str(), g_selectedPath.c_str()) == 0, g_playingLoading);
    if (g_selectedLoad == wavecue::WaveQueue::Playing) {
        g_status=L"Waveform en cours de chargement (Actually Playing)...";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if (!g_wave) g_status = L"Analyse audio et detection harmonique en cours...";
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        g_pendingTask = std::make_unique<Task>(std::move(task));
        g_backgroundPreempt.store(true);
    }
    g_taskWake.notify_one();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

void AcceptWorkerResult() {
    UpdatePropertiesProgress();
    std::unique_ptr<Result> playingDone;
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        playingDone = std::move(g_completedPlaying);
    }
    if (playingDone && playingDone->task.generation == g_playGeneration.load() &&
        _wcsicmp(playingDone->task.path.c_str(), g_playingPath.c_str()) == 0) {
        g_playingLoading = false;
        const bool success = !!playingDone->wave;
        if (success) {
            g_playingWave = std::move(playingDone->wave);
            g_playingMetaKey = g_playingWave->harmonicKey;
            g_playingMetaBpm = g_playingWave->bpm;
            g_lastAnalysisMetrics = AnalysisMetrics(*g_playingWave, playingDone->task);
            UpdateAnalysisMetricsLabel();
        }
        // Finish a shared selection on success OR failure, but never touch a
        // different selection that has since queued its own analysis.
        if (g_selectedLoad == wavecue::WaveQueue::Playing &&
            _wcsicmp(g_playingPath.c_str(), g_selectedPath.c_str()) == 0) {
            g_selectedLoad = wavecue::WaveQueue::None;
            if (g_playingWave) {
                g_wave = g_playingWave;
                g_selectedMetaKey = g_wave->harmonicKey;
                g_selectedMetaBpm = g_wave->bpm;
            }
            g_status = success ? L"Waveform prete (partagee avec Actually Playing)." :
                (playingDone->error.empty() ? L"Impossible d'analyser ce fichier." : playingDone->error);
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        RefreshButtonLayout();
        PlayingWaveReady();
    }
    std::unique_ptr<Result> done;
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        done = std::move(g_completed);
    }
    if (!done || !TaskCurrent(done->task) || done->task.path != g_selectedPath) return;
    g_selectedLoad = wavecue::WaveQueue::None;
    g_wave = std::move(done->wave);
    if (g_wave) {
        g_selectedMetaKey=g_wave->harmonicKey;
        g_selectedMetaBpm=g_wave->bpm;
        g_lastAnalysisMetrics = AnalysisMetrics(*g_wave, done->task);
        UpdateAnalysisMetricsLabel();
    }
    SyncSelectedWaveToPlaying();
    RefreshButtonLayout();
    g_status = g_wave ? L"Waveform prete. " + g_lastAnalysisMetrics
                      : (done->error.empty() ? L"Impossible d'analyser ce fichier." : done->error);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

int64_t PlotDuration() {
    return g_wave ? static_cast<int64_t>(g_wave->duration_ms) : 0;
}

int XAt(int64_t ms) {
    const int w = std::max(1L, g_plot.right - g_plot.left - 20L);
    int64_t len = std::max<int64_t>(1, PlotDuration());
    return g_plot.left + 10 + static_cast<int>((wavecue::clamp_ms(ms, len) * w) / len);
}

int64_t MsAt(int x) {
    const int w = std::max(1L, g_plot.right - g_plot.left - 20L);
    int px = std::clamp<int>(x - g_plot.left - 10, 0, w);
    return static_cast<int64_t>(px) * PlotDuration() / w;
}

bool IsInPlot(POINT pt) {
    return PtInRect(&g_plot, pt) != 0;
}

void ResetPlayingWave() {
    const bool resumeSelection = g_selectedLoad == wavecue::WaveQueue::Playing;
    ++g_playGeneration;
    g_playingWave.reset();
    g_playingLoading = false;
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        g_pendingPlayingTask.reset();
        g_completedPlaying.reset();
    }
    // Playback moved away before the shared waveform finished. The selected
    // file is still wanted; give it its own independent job instead.
    if (resumeSelection) {
        g_selectedLoad = wavecue::WaveQueue::None;
        if (!g_selectedPath.empty()) RequestLoad();
    }
}

void RequestPlayingLoad() {
    if (g_playingPath.empty() || g_playingIndex < 0 || g_playingLoading) return;
    const std::wstring path = g_playingPath;
    FileStamp stamp{};
    if (!ReadFileStamp(path, stamp)) return;
    Task task{path, stamp, g_playGeneration.load(), true};
    ApplyAnalysisChoices(task);
    ReadTrackMetadata(task,g_playingMetaKey,g_playingMetaBpm);
    // Share the selection waveform when it already satisfies the settings.
    if (_wcsicmp(path.c_str(), g_selectedPath.c_str()) == 0 && g_wave) {
        g_playingWave = g_wave;
        PlayingWaveReady();
        if (AnalysisComplete(*g_playingWave, task)) return;
        // An old cached waveform can still need harmonic analysis.
    }
    if (auto cached = LoadCache(task)) {
        g_playingWave = std::move(cached);
        PlayingWaveReady();
        if (AnalysisComplete(*g_playingWave, task)) return;
    }
    // If this playing file is currently owned by Selected Track, transfer
    // the request to Playing. Browsing then cancels only the selection's
    // interest, not the actual playing waveform job.
    if (SelectedLoading() && _wcsicmp(path.c_str(), g_selectedPath.c_str()) == 0) {
        CancelAnalysis();
        g_selectedLoad = wavecue::WaveQueue::Playing;
        g_status = L"Waveform en cours de chargement (Actually Playing)...";
        InvalidateRect(g_hwnd, &g_plot, FALSE);
    }
    g_playingLoading = true;
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        g_pendingPlayingTask = std::make_unique<Task>(std::move(task));
        g_backgroundPreempt.store(true);
    }
    g_taskWake.notify_one();
    PlayingWaveReady();
}

#include "cue_engine.inc"

#include "playback.inc"

#include "mouse_routing.inc"

LRESULT CALLBACK WinampEventProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                  UINT_PTR subclassId, DWORD_PTR refData) {
    if(message==WM_WA_IPC && lp==IPC_JUMPTOTIME && !loopSeeking) {
        loopRun.previous=-1;
        loopRun.seekDeadline=0;
    }
    if(!g_manualStarting && g_switchPendingMs>=0 &&
       ((message==WM_COMMAND && LOWORD(wp)==WINAMP_BUTTON4) ||
        (message==WM_WA_IPC && lp==IPC_JUMPTOTIME))) {
        g_switchPendingMs=-1;
        g_switchPendingPath.clear();
    }
    // Also handle synchronous messages forwarded by Winamp or the skin.
    if(message==WM_MOUSEWHEEL) {
        const POINT screen{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(NavigationMouseAt(screen)) return SendMessageW(g_hwnd,message,wp,lp);
        if(protectWheelVolume && !InPlaylist(WindowFromPoint(screen))) return 0;
    }
    // Sample STOP after Winamp handles it, even if Play follows before the next tick.
    const bool playbackEvent = (message == WM_WA_IPC &&
        lp == IPC_CB_MISC && wp == IPC_CB_MISC_STATUS) ||
        (message == WM_COMMAND && LOWORD(wp)==WINAMP_BUTTON4);
    LRESULT result = DefSubclassProc(hwnd, message, wp, lp);
    if (playbackEvent && g_hwnd && IsWindow(g_hwnd)) PollWinamp();
    return result;
}

void SelectPlaylistItem() {
    if (!g_winamp || !IsWindow(g_winamp)) return;
    int idx = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC,
                                            static_cast<WPARAM>(-1), IPC_PLAYLIST_GET_NEXT_SELECTED));
    if (idx < 0) ChangeSelected(-1, L"");
    else ChangeSelected(idx, PlaylistPath(idx));
}

} // anonymous namespace

namespace {

bool EqualPaths(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

#include "wave_render.inc"

#include "wave_commands.inc"

std::wstring AnalysisMetrics(const WaveData& wave, const Task& task) {
    const std::wstring origin = wave.fromCache ? L"Cache RMS" : L"Nouveau decodage";
    const std::wstring decode = wave.fromCache ? L"en cache" :
        std::to_wstring(wave.decodeMs) + L" ms";
    const std::wstring key = !task.doKey ? L"desactive" :
        wave.fromCache && wave.keyMs == 0 ? L"en cache" :
        std::to_wstring(wave.keyMs) + L" ms";
    const std::wstring bpm = !task.doBpm ? L"desactive" :
        wave.fromCache && wave.bpmMs == 0 ? L"en cache" :
        std::to_wstring(wave.bpmMs) + L" ms";
    // Keep the full two-line diagnostic for the waveform status area.
    auto shortTime=[](bool enabled, bool cached, auto ms) -> std::wstring {
        if(!enabled) return L"off";
        if(cached) return L"cache";
        return std::to_wstring(ms)+L"ms";
    };
    g_analysisFooter=L"RMS "+shortTime(true,wave.fromCache,wave.decodeMs)
        +L" | Key "+shortTime(task.doKey,wave.fromCache && wave.keyMs==0,wave.keyMs)
        +L" | BPM "+shortTime(task.doBpm,wave.fromCache && wave.bpmMs==0,wave.bpmMs)
        +(task.doEnergy ? (wave.energyScore ? L" | E OK" : L" | E --") : L" | E off");
    return origin + L" | Decode : " + decode +
        L"\r\nKeyFinder : " + key + L" | BTrack : " + bpm +
        (task.doEnergy ? (wave.energyScore ? L" | E: OK" : L" | E: --") : L"");
}

void UpdateAnalysisMetricsLabel() {
    if (g_analysisMetricsLabel && IsWindow(g_analysisMetricsLabel))
        SetWindowTextW(g_analysisMetricsLabel, g_analysisFooter.c_str());
}

void SaveAutoAnalyzePreference() {
    const std::wstring file = g_dataDir + L"\\auto_analyze.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"wb") == 0 && f) {
        fputc(g_autoAnalyzeSelection ? '1' : '0', f);
        fclose(f);
    }
}

void LoadAutoAnalyzePreference() {
    const std::wstring file = g_dataDir + L"\\auto_analyze.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"rb") == 0 && f) {
        g_autoAnalyzeSelection = fgetc(f) == '1';
        fclose(f);
    }
}

void LoadEarlyInPreference() {
    const std::wstring file = g_dataDir + L"\\early_cue_in.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"rb") == 0 && f) {
        const int value = fgetc(f);
        if (value == '0' || value == '1') g_earlyInEnabled = value == '1';
        fclose(f);
    }
}

void SaveEarlyInPreference() {
    const std::wstring file = g_dataDir + L"\\early_cue_in.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"wb") == 0 && f) {
        fputc(g_earlyInEnabled ? '1' : '0', f);
        fclose(f);
    }
}

// BPM and Key settings control both future analysis tasks and badge visibility.
// Cached RMS data is preserved when analysis is disabled.
void LoadAnalysisPreferences() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\analysis_display.txt").c_str(), L"rb") != 0 || !f) return;
    int bpm = 1, key = 1, gain = 1;
    if (fscanf_s(f, "%d %d %d", &bpm, &key, &gain) == 3) {
        g_showBpm = bpm != 0;
        g_showKey = key != 0;
        g_analyzeBpm = g_showBpm;
        g_analyzeKey = g_showKey;
        g_normalizeRms = gain != 0;
        int energy=0;g_energyEnabled=(fscanf_s(f,"%d",&energy)==1 && energy==1);
    }
    fclose(f);
}
void SaveAnalysisPreferences() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_dataDir + L"\\analysis_display.txt").c_str(), L"wb") != 0 || !f) return;
    fprintf(f, "%d %d %d %d\n", g_showBpm ? 1 : 0, g_showKey ? 1 : 0, g_normalizeRms ? 1 : 0,g_energyEnabled.load()?1:0);
    fclose(f);
}

#include "set_planner.inc"
#include "wave_library.inc"

bool IsNavigationTool(HWND window) {
    // Check owners too, so popups of an excluded tool keep normal scrolling.
    for(HWND w=window; w; w=GetWindow(w,GW_OWNER)) {
        if(w==spWindow || w==wlWindow || w==g_propertiesHwnd || w==tuWindow) return true;
        if(w==g_hwnd || w==g_winamp || w==playlistWindow) break;
        if(GetClassLongPtrW(w,GCW_ATOM)==32770) return true; // standard dialog
    }
    return false;
}

HWND ToolWindow(int id) {
    return id==ID_PREF_PLANNER_OPEN ? spWindow : wlWindow;
}
bool ToolVisible(int id) {
    HWND tool=ToolWindow(id);
    return tool && IsWindowVisible(tool) && !IsIconic(tool);
}
void RefreshToolButtons() {
    static int previous=-1;
    const int state=(ToolVisible(ID_PREF_PLANNER_OPEN)?1:0) |
                    (ToolVisible(ID_PREF_LIBRARY_OPEN)?2:0);
    if(previous==state) return;
    previous=state;
    for(const auto& button:g_buttons)
        if(button.id==ID_PREF_PLANNER_OPEN || button.id==ID_PREF_LIBRARY_OPEN)
            InvalidateRect(g_hwnd,&button.bounds,FALSE);
}
void ToggleTool(int id) {
    if(ToolVisible(id)) SendMessageW(ToolWindow(id),WM_CLOSE,0,0);
    else if(id==ID_PREF_PLANNER_OPEN) ShowSetPlanner();
    else ShowWaveLibrary();
    RefreshToolButtons();
}

void CancelBatch() {
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        ++g_batchGeneration;
        g_batchTasks.clear();
        g_batchTotal = 0;
        g_batchCompleted = 0;
    }
    UpdatePropertiesProgress();
}

void StartBatch() {
    if (!g_winamp || !IsWindow(g_winamp)) return;
    std::vector<Task> pending;
    std::vector<std::wstring> seen;
    int playlistLength = static_cast<int>(
        SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETLISTLENGTH));
    const uint64_t generation = ++g_batchGeneration;
    // Only scan a bounded number of playlist entries, and only enqueue
    // non-cached local files. Never keep 30 decoded waveforms in RAM.
    const int scanCount = std::min(playlistLength, 2000);
    for (int i = 0; i < scanCount && static_cast<int>(pending.size()) < BATCH_LIMIT; ++i) {
        const std::wstring path = PlaylistPath(i);
        if (path.empty()) continue;
        bool duplicated = false;
        for (const auto& prior : seen) {
            if (_wcsicmp(prior.c_str(), path.c_str()) == 0) { duplicated = true; break; }
        }
        if (duplicated) continue;
        seen.push_back(path);
        FileStamp stamp{};
        if (!ReadFileStamp(path, stamp)) continue;
        Task task{path, stamp, generation, false, true};
        ApplyAnalysisChoices(task);
        if (auto cached = LoadCache(task))
            if (AnalysisComplete(*cached, task)) continue;
        pending.push_back(task);
    }
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        g_batchTasks.clear();
        for (const auto& task : pending) g_batchTasks.push_back(task);
        g_batchCompleted = 0;
        g_batchTotal = static_cast<int>(pending.size());
    }
    g_taskWake.notify_one();
    UpdatePropertiesProgress();
}

HWND AddPrefControl(DWORD style, const wchar_t* cls, const wchar_t* label,
                    int x, int y, int w, int h, int id = 0) {
    HWND control = CreateWindowExW(0, cls, label, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, g_propertiesHwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_plugin.hDllInstance, nullptr);
    if (control) {
        if (g_font)
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
        g_propertyPageControls.push_back(control);
    }
    return control;
}

void UpdatePropertiesProgress() {
    if (!g_batchProgressLabel || !IsWindow(g_batchProgressLabel)) return;
    const int total = g_batchTotal.load(), done = g_batchCompleted.load();
    const std::wstring line = total == 0
        ? L"Aucun titre en attente."
        : (std::to_wstring(done) + L" / " + std::to_wstring(total) +
           (done >= total ? L" - termine" : L" - analyse en cours"));
    SetWindowTextW(g_batchProgressLabel, line.c_str());
}

// Wave Catalogue indexing controls are in Preferences, not in the narrow browser.
// Work is scheduled on WaveCue's existing background decoder and cache.
#include "catalogue_index.inc"

#include "preferences.inc"

#include "wave_events.inc"

LRESULT CALLBACK WaveWndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    static const UINT controlMessage=RegisterWindowMessageW(wavecue::control::message);
    if(controlMessage && message==controlMessage) return ControlRequest(wparam,lparam);
    switch (message) {
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        info->ptMinTrackSize.x = 760;
        info->ptMinTrackSize.y = 560;
        return 0;
    }
    case WM_CREATE:
        SetTimer(hwnd, TIMER_POLL, 170, nullptr);
        return 0;
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) == ID_PROPERTIES_MENU) {
            ShowPropertiesWindow();
            return 0;
        }
        break;
    case WM_CONTEXTMENU: {
        // Right-click on the title/toolbar only; waveform and cues stay untouched.
        if (reinterpret_cast<HWND>(wparam) != hwnd) break;
        POINT screen{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        if (screen.x == -1 && screen.y == -1) {
            RECT bounds{};
            GetWindowRect(hwnd, &bounds);
            screen = {bounds.left + 35, bounds.top + 28};
        } else {
            POINT client = screen;
            ScreenToClient(hwnd, &client);
            if (client.y < 0 || client.y >= 41 || client.x < 0 || client.x > 140)
                break;
        }
        ShowPropertiesMenu(hwnd, screen);
        return 0;
    }
    case WM_SIZE:
        Layout(LOWORD(lparam), HIWORD(lparam));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ACTIVATEAPP:
        if(!wparam) threadMiddleDown=false;
        break;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONDBLCLK:
    case WM_WAVE_TOGGLE_PREVIEW:
        return OnWaveTogglePreview(hwnd, message, lparam);
    case WM_MBUTTONUP:
        return 0; // press only; no capture or modifier state
    case WM_WAVE_HOVER_WHEEL:
    case WM_MOUSEWHEEL:
        return OnWaveMouseWheel(hwnd, message, wparam, lparam);
    case WM_TIMER:
        return OnWaveTimer(hwnd, message, wparam, lparam);
    case WM_WAVE_RESULT:
        AcceptWorkerResult();
        WlIndexStatus();
        return 0;
    case WM_LBUTTONDOWN:
        return OnWaveLeftDown(hwnd, wparam, lparam);
    case WM_LBUTTONUP:
        return OnWaveLeftUp(hwnd, lparam);
    case WM_MOUSEMOVE:
        return OnWaveMouseMove(hwnd, wparam, lparam);
    case WM_KEYDOWN:
        return OnWaveKeyDown(hwnd, wparam, lparam);
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        threadMiddleDown=false;
        holds.leave(g_playingPath);
        loopRun.hold=false;
        StopCataloguePreview();
        StopPreview();
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_DESTROY:
        threadMiddleDown=false;
        StopCataloguePreview();
        StopPreview();
        KillTimer(hwnd,loopTimer);
        KillTimer(hwnd, TIMER_POLL);
        KillTimer(hwnd, TIMER_PLAYLIST_TOTAL);
        g_playlistClock.reset();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool MakeStorage() {
    wchar_t appdata[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr,
                                SHGFP_TYPE_CURRENT, appdata))) return false;
    g_dataDir = std::wstring(appdata) + L"\\Winamp_WaveCue";
    g_cacheDir = g_dataDir + L"\\cache";
    CreateDirectoryW(g_dataDir.c_str(), nullptr);
    CreateDirectoryW(g_cacheDir.c_str(), nullptr);
    if(GetFileAttributesW(g_cacheDir.c_str())==INVALID_FILE_ATTRIBUTES)return false;
    // Legacy records are imported only as needed and left intact for rollback.
    for(const wchar_t* suffix:{L"*.wfc.meta",L"*.wfc.energy",L"*.wfc.fast"}){
        WIN32_FIND_DATAW entry{};
        HANDLE h=FindFirstFileW((g_cacheDir+L"\\"+suffix).c_str(),&entry);
        if(h!=INVALID_HANDLE_VALUE){FindClose(h);g_legacyCache=true;break;}
    }
    g_metadataDb.openUtf16((g_cacheDir+L"\\metadata.sqlite3").c_str());
    return true;
}

} // anonymous namespace

static int PluginInit() {
    g_winamp = g_plugin.hwndParent;
    if (!g_winamp || !MakeStorage()) return 1;
    LoadMasterAuto();
    LoadStreamDelay();
    LoadAutoAnalyzePreference();
    LoadEarlyInPreference();
    LoadAnalysisPreferences();
    LoadPreview();
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = WaveWndProc;
    cls.hInstance = g_plugin.hDllInstance;
    cls.lpszClassName = L"WinampWaveCueWindow1";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = nullptr;
    if (!RegisterClassExW(&cls)) return 1;
    g_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_loopFont = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bigFont = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, cls.lpszClassName, L"WaveCue - Winamp",
                              WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                              1030, 670, nullptr, nullptr, g_plugin.hDllInstance, nullptr);
    if (!g_hwnd) {
        DeleteObject(g_font);
        DeleteObject(g_loopFont);
        DeleteObject(g_bigFont);
        g_font = g_loopFont = g_bigFont = nullptr;
        UnregisterClassW(cls.lpszClassName, g_plugin.hDllInstance);
        return 1;
    }
    if (HMENU systemMenu = GetSystemMenu(g_hwnd, FALSE)) {
        AppendMenuW(systemMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(systemMenu, MF_STRING, ID_PROPERTIES_MENU, L"Proprietes...");
    }
    g_noticeHwnd.store(g_hwnd);
    try { g_worker = std::thread(WorkerMain); }
    catch (...) {
        g_noticeHwnd.store(nullptr);
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
        DeleteObject(g_font);
        DeleteObject(g_loopFont);
        DeleteObject(g_bigFont);
        g_font = g_loopFont = g_bigFont = nullptr;
        UnregisterClassW(cls.lpszClassName, g_plugin.hDllInstance);
        return 1;
    }
    // Hook the official 5.x playback-status notification on the same UI thread.
    // This removes up to 170 ms of polling latency at the beginning of a song.
    g_winampSubclassInstalled = SetWindowSubclass(g_winamp, WinampEventProc, 1, 0) != FALSE;
    // Winamp SDK IPC_GETWND_PE = 1, IPC_GETWND = 260.
    playlistWindow=reinterpret_cast<HWND>(SendMessageW(g_winamp,WM_WA_IPC,1,260));
    if(!IsWindow(playlistWindow)) playlistWindow=nullptr;
    wheelHook=SetWindowsHookExW(WH_GETMESSAGE,WaveWheelProc,nullptr,GetCurrentThreadId());
    // The general-purpose plugin can initialize before the output module.
    SelectPlaylistItem();
    PollWinamp();
    UpdateCueGateStatus();
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    return 0;
}

static void PluginConfig() {
    if (!g_hwnd || !IsWindow(g_hwnd)) return;
    ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

static void PluginQuit() {
    holds={};
    threadMiddleDown=false;
    if(wheelHook) { UnhookWindowsHookEx(wheelHook); wheelHook=nullptr; }
    StopCataloguePreview();
    previewPlayer.shutdown();
    RemoveCueOutputGate();
    if (g_winampSubclassInstalled && g_winamp && IsWindow(g_winamp)) {
        RemoveWindowSubclass(g_winamp, WinampEventProc, 1);
        g_winampSubclassInstalled = false;
    }
    g_noticeHwnd.store(nullptr);
    ++g_generation;
    ++g_playGeneration;
    {
        std::lock_guard<std::mutex> lk(g_taskMutex);
        g_workerStop = true;
        g_pendingTask.reset();
        g_pendingPlayingTask.reset();
        g_batchTasks.clear();
        ++g_batchGeneration;
        g_indexTasks.clear();
        ++g_indexGeneration;
        g_indexRunning=false;
    }
    g_taskWake.notify_one();
    if (g_worker.joinable()) g_worker.join();
    TurboShutdown();
    if (spWindow && IsWindow(spWindow))
        DestroyWindow(spWindow);
    if (wlWindow && IsWindow(wlWindow))
        DestroyWindow(wlWindow);
    if (g_propertiesHwnd && IsWindow(g_propertiesHwnd))
        DestroyWindow(g_propertiesHwnd);
    g_metadataDb.close();
    g_propertiesHwnd = nullptr;
    if (g_propertiesBrush) DeleteObject(g_propertiesBrush);
    g_propertiesBrush = nullptr;
    if (g_hwnd) DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    if (g_font) DeleteObject(g_font);
    if (g_loopFont) DeleteObject(g_loopFont);
    if (g_bigFont) DeleteObject(g_bigFont);
    if (g_lcdDotBrush) DeleteObject(g_lcdDotBrush);
    g_lcdDotBrush = nullptr;
    g_font = g_loopFont = g_bigFont = nullptr;
    UnregisterClassW(L"WinampWaveCueWindow1", g_plugin.hDllInstance);
}
