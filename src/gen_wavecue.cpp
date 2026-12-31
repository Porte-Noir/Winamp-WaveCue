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
HHOOK wheelHook=nullptr, foregroundMouseHook=nullptr;
bool routedMiddleDown=false;
constexpr UINT WM_WAVE_INPUT_UPDATE=WM_APP+87, WM_WAVE_PROBE_END=WM_APP+88;
constexpr UINT WM_WAVE_HOVER_WHEEL=WM_APP+85;
int mouseRapidStep=5950, mouseRampMs=220;
bool accelerateWheel=true, controlEnabled=false, lastJog=false;
int minStep=250, maxStep=15000, rampMs=400;
DWORD cursorTimeout=5000;
wavecue::Navigation navigation;
wavecue::MomentaryPreview probePreview;
constexpr UINT WM_WAVE_PROBE=WM_APP+86;
bool invertPreviewWheel=false;
constexpr int legacyWheelSteps[]={250,500,1000,2000,5000,10000,15000,30000};
constexpr int wheelSteps[]={250,500,1000,1500,2000,2500,3000,3500,4000,4500,5000,10000,15000,30000};
constexpr int wheelLast=int(sizeof(wheelSteps)/sizeof(wheelSteps[0]))-1;
int wheelIndex=4, wheelRemainder=0;
int64_t wheelTarget=-1;
bool previewFromNav=false;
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
void StopPreview(bool restoreProbe=false) {
    const bool captured=probePreview.active() && g_hwnd && GetCapture()==g_hwnd;
    previewEdit=ModeNone;
    ResetWheel();
    if(previewDisplayActive && g_hwnd) KillTimer(g_hwnd,previewDisplayTimer);
    previewDisplayActive=false;
    previewPlayer.stop();
    if(g_mode==ModePreview) g_mode=ModeNone;
    probePreview.finish(navigation,GetTickCount(),restoreProbe);
    if(captured) ReleaseCapture();
}
// Detach the return point without stopping or seeking the headphone stream.
void KeepProbePlaying() {
    if(!probePreview.active()) return;
    probePreview.finish(navigation,GetTickCount(),false);
    previewFromNav=true;
    if(GetCapture()==g_hwnd) ReleaseCapture();
    InvalidateRect(g_hwnd,nullptr,FALSE);
}

void EndProbe() {
    if(!probePreview.active()) return;
    StopPreview(true);
    g_status=L"";
    InvalidateRect(g_hwnd,nullptr,FALSE);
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
    if(probePreview.active() && !routedMiddleDown && !(GetAsyncKeyState(VK_MBUTTON)&0x8000)) {
        EndProbe();
        return;
    }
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

void PollWinamp() {
    if (loopSeeking || g_manualStarting || !g_winamp || !IsWindow(g_winamp)) return;
    const int playing = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETLISTPOS));
    const std::wstring playPath = playing >= 0 ? PlaylistPath(playing) : L"";
    const int state = static_cast<int>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_ISPLAYING));
    const bool active = state == 1 || state == 3;
    // The playlist position can change when items are reordered while the SAME
    // audio file continues playing. A new index is not a new playback event.
    const bool fileChanged = _wcsicmp(g_playingPath.c_str(), playPath.c_str()) != 0;
    const int64_t observedMs = active
        ? static_cast<int64_t>(SendMessageW(g_winamp, WM_WA_IPC, 0, IPC_GETOUTPUTTIME)) : -1;
    if(fileChanged || !active || (g_wasStopped && state==1)) {
        // Stop ends a pass even when Winamp keeps the same playlist row.
        if(holds.transportChanged(g_playingPath,fileChanged,state==0) && g_hwnd)
            InvalidateRect(g_hwnd,nullptr,FALSE);
        loopRun={};
    }
    bool positioning=false;
    g_playingIndex = playing; // Always keep the current index for Seek.
    if (fileChanged) {
        if(g_mode==ModeSeek) g_mode=ModeNone;
        g_playingPath = playPath;
        g_playbackCues = LoadCues(playPath);
        ResetPlayingWave();
        g_playingMetaKey=-2; g_playingMetaBpm=-2; g_playingEnergy.reset();
        // Reuse cache first, then optionally decode the playing track when
        // Auto Load is enabled. Playback and IN/OUT are unaffected.
        if (!playPath.empty()) {
            if (_wcsicmp(playPath.c_str(), g_selectedPath.c_str()) == 0 && g_wave) {
                g_playingWave = g_wave;
                g_playingMetaKey=g_wave->harmonicKey;
                g_playingMetaBpm=g_wave->bpm;
            } else {
                FileStamp stamp{};
                if (ReadFileStamp(playPath, stamp)) {
                    Task cacheTask{playPath, stamp, g_playGeneration.load(), true};
                    ReadTrackMetadata(cacheTask,g_playingMetaKey,g_playingMetaBpm);
                    g_playingWave = LoadCache(cacheTask);
                    if(!g_playingWave)ReadEnergy(cacheTask,g_playingEnergy,&g_playingK1,false,&g_playingV4);
                }
            }
        }
        if (g_hwnd) {
            RefreshButtonLayout();
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        if (g_autoAnalyzeSelection && !playPath.empty()) {
            FileStamp stamp{};
            if (ReadFileStamp(playPath, stamp)) {
                Task probe{playPath, stamp};
                ApplyAnalysisChoices(probe);
                if (!g_playingWave || !AnalysisComplete(*g_playingWave, probe))
                    RequestPlayingLoad();
            }
        }
        g_skipSent = false;
        // The first notification may arrive before the decoder is ready or while
        // playback is still stopped/paused. Keep IN pending until it can be applied.
        g_startPending = !playPath.empty();
    } else if (g_wasStopped && state == 1 && !playPath.empty()) {
        // Restarting the same track after Stop is a fresh playback event.
        g_startPending = true;
        g_skipSent = false;
    }
    // One-time SWITCH or stopped SEEK position takes precedence over automatic IN.
    if (g_switchPendingMs >= 0) {
        if (GetTickCount64() > g_switchPendingUntil) {
            g_switchPendingMs = -1;
            g_switchPendingPath.clear();
        } else if (state == 1 && observedMs >= 0 &&
                   _wcsicmp(playPath.c_str(), g_switchPendingPath.c_str()) == 0) {
            positioning=true;
            const int64_t targetMs = g_switchPendingMs;
            const auto now=GetTickCount64();
            if(!g_manualReadyTick) g_manualReadyTick=now;
            const bool same=g_cueHookLive.load() && g_cueHookAuto.load() &&
                _wcsicmp(playPath.c_str(),g_earlyCuePath.c_str())==0;
            const bool pending=g_earlyRequest.load()!=0 || g_earlyExpectedFlush.load()==targetMs;
            const auto action=wavecue::manualStartAction(targetMs,same,g_earlyConfirmed.load(),
                                                         pending,now-g_manualReadyTick);
            g_startPending=false;
            if(action==wavecue::StartAction::AwaitDecoder) {
                g_wasStopped=false;
                loopRun.previous=-1;
                return;
            }
            g_switchPendingMs=-1;
            g_switchPendingPath.clear();
            if(action==wavecue::StartAction::Seek) {
                if(same) g_earlyRequest.store(0);
                SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(targetMs),IPC_JUMPTOTIME);
            }
            // Prevent an immediate OUT skip when entering beyond an OUT cue.
            g_skipSent = g_playbackCues.end_ms >= 0 &&
                         targetMs >= g_playbackCues.end_ms;
        }
    }
    if (g_startPending && state == 1 && observedMs >= 0) {
        g_startPending = false;
        // Never jump backwards if the plug-in was opened mid-track, or if the
        // current playlist entry merely moved to another position.
        if (g_masterAuto && observedMs <= 2000 && g_playbackCues.auto_apply &&
            g_playbackCues.start_ms > 0) {
            const bool alreadyConfirmed = g_earlyInEnabled &&
                g_earlyConfirmed.load() == g_playbackCues.start_ms &&
                _wcsicmp(playPath.c_str(), g_earlyCuePath.c_str()) == 0;
            positioning=true;
            if (!alreadyConfirmed)
                SendMessageW(g_winamp, WM_WA_IPC,
                             static_cast<WPARAM>(g_playbackCues.start_ms), IPC_JUMPTOTIME);
        }
    }
    g_wasStopped = (state == 0);
    g_playheadMs = observedMs;
    // Bounded wall-clock history; supports live delay changes, pauses, seeks
    // and boundaries between different playlist tracks.
    const ULONGLONG stamp = GetTickCount64();
    if (active && observedMs >= 0 && !playPath.empty() &&
        (g_recentPlayback.empty() || stamp - g_recentPlayback.back().tick >= 70))
        g_recentPlayback.push_back({stamp, playPath, observedMs});
    while (!g_recentPlayback.empty() && stamp - g_recentPlayback.front().tick > 65000)
        g_recentPlayback.pop_front();
    UpdateDelayedPlayhead();
    if(positioning) { loopRun.previous=-1; return; }
    if(loopModule && state==1 && observedMs>=0 && !g_skipSent) {
        loopRun.hold=holds.armed(playPath);
        if(loopRun.awaitingSeek(g_playbackCues,observedMs,stamp)) return;
        if(loopRun.observe(g_playbackCues,g_masterAuto,observedMs)) {
            loopSeeking=true;
            const auto result=SendMessageW(g_winamp,WM_WA_IPC,
                static_cast<WPARAM>(g_playbackCues.link_out),IPC_JUMPTOTIME);
            loopSeeking=false;
            if(result==0) {
                if(loopRun.hold) holds.fired(playPath);
                // Only a backward seek must wait for a timestamp below LINK IN.
                if(g_playbackCues.has_loop()) loopRun.seekDeadline=GetTickCount64()+1000;
                if(g_hwnd) SetTimer(g_hwnd,loopTimer,15,nullptr);
                return;
            }
            loopRun.hold=false;
            g_status=L"LINK : Winamp a refuse le saut.";
            if(g_hwnd) InvalidateRect(g_hwnd,nullptr,FALSE);
        }
        // Wake near LINK IN without permanently increasing the 170 ms polling rate.
        const auto left=g_playbackCues.link_in-observedMs;
        if(g_hwnd && left>0 && left<=220 && loopRun.enabled(g_playbackCues,g_masterAuto))
            SetTimer(g_hwnd,loopTimer,static_cast<UINT>(left),nullptr);
    }
    if (g_masterAuto && g_playbackCues.auto_apply && state == 1 && g_playbackCues.end_ms >= 0 && !g_skipSent &&
        g_playheadMs >= g_playbackCues.end_ms) {
        g_skipSent = true;
        PostMessageW(g_winamp, WM_COMMAND, WINAMP_BUTTON5, 0);
    }
    if (!active) g_skipSent = false;
}

// Skins can put the player and playlist in separate top-level hosts.
bool IsNavigationTool(HWND window);

bool NavigationForeground() {
    const HWND fg=GetForegroundWindow();
    if(!g_hwnd || !fg || !IsWindowVisible(g_hwnd) || IsIconic(fg)) return false;
    DWORD pid=0;
    const DWORD thread=GetWindowThreadProcessId(fg,&pid);
    const DWORD winampPid=GetCurrentProcessId();
    if(!thread || pid!=winampPid) return false;
    GUITHREADINFO info{};
    info.cbSize=sizeof(info);
    const bool menu=GetGUIThreadInfo(thread,&info) &&
        (info.flags & (GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE|GUI_INMOVESIZE));
    return wavecue::navigationForeground(pid,winampPid,IsNavigationTool(fg),menu);
}

bool NavigationMouseAt(POINT screen) {
    const bool foregroundAllowed=NavigationForeground();
    if(!foregroundAllowed) return false;
    if(navigateOutsideWaveCue) return true;
    const HWND target=WindowFromPoint(screen);
    return wavecue::navigationMouse(foregroundAllowed,navigateOutsideWaveCue,
        GetForegroundWindow()==g_hwnd,target && (target==g_hwnd || IsChild(g_hwnd,target)));
}

bool CanProbe() {
    return g_mode==ModeNone && g_wave && !g_dragging && !g_delayDragging &&
           navigation.active(GetTickCount(),cursorTimeout) && !GetCapture();
}

// Windows can deliver wheel and middle clicks to the window under the pointer,
// even in another process. Only post to the UI thread here, never open audio.
LRESULT CALLBACK ForegroundMouseProc(int code, WPARAM event, LPARAM data) {
    if(code==HC_ACTION && data && g_hwnd) {
        if(event==WM_MBUTTONUP && routedMiddleDown) {
            routedMiddleDown=false;
            const bool keep=(GetAsyncKeyState(VK_SHIFT)&0x8000) && NavigationForeground();
            PostMessageW(g_hwnd,WM_WAVE_PROBE_END,keep?MK_SHIFT:0,0);
            return 1;
        }
        if(event==WM_MOUSEWHEEL || event==WM_MBUTTONDOWN) {
            const auto& mouse=*reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
            if(!NavigationMouseAt(mouse.pt)) return CallNextHookEx(foregroundMouseHook,code,event,data);
            const WPARAM keys=(GetAsyncKeyState(VK_SHIFT)&0x8000)?MK_SHIFT:0;
            if(event==WM_MOUSEWHEEL) {
                if(PostMessageW(g_hwnd,WM_WAVE_HOVER_WHEEL,
                                MAKEWPARAM(keys,HIWORD(mouse.mouseData)),mouse.time)) return 1;
            } else if(CanProbe() && PostMessageW(g_hwnd,WM_WAVE_PROBE,keys,1)) {
                routedMiddleDown=true;
                return 1;
            }
        }
    }
    return CallNextHookEx(foregroundMouseHook,code,event,data);
}

void UpdateMouseRouting(bool enabled) {
    if(enabled) {
        if(!foregroundMouseHook)
            foregroundMouseHook=SetWindowsHookExW(WH_MOUSE_LL,ForegroundMouseProc,g_plugin.hDllInstance,0);
    } else {
        if(foregroundMouseHook) UnhookWindowsHookEx(foregroundMouseHook);
        foregroundMouseHook=nullptr;
        routedMiddleDown=false;
        if(probePreview.active()) EndProbe();
    }
}

// Consume plain seek keys before Winamp translates accelerators. Leave
// child controls (edits, sliders), menus and other tools in charge of arrows.
bool BlockSeekKey(const MSG& msg) {
    if(!blockArrowSeek || msg.message!=WM_KEYDOWN ||
       (msg.wParam!=VK_LEFT && msg.wParam!=VK_RIGHT)) return false;
    if(!msg.hwnd || (msg.hwnd!=g_winamp && msg.hwnd!=playlistWindow && msg.hwnd!=g_hwnd))
        return false;
    if((GetKeyState(VK_CONTROL)|GetKeyState(VK_SHIFT)|GetKeyState(VK_MENU)) & 0x8000)
        return false;
    GUITHREADINFO info{};
    info.cbSize=sizeof(info);
    return GetGUIThreadInfo(GetCurrentThreadId(),&info) &&
        !(info.flags & (GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE|GUI_INMOVESIZE));
}

// Keep the thread-local fallback for Winamp messages and playlist protection.
LRESULT CALLBACK WaveWheelProc(int code, WPARAM action, LPARAM data) {
    const auto result=CallNextHookEx(wheelHook,code,action,data);
    if(code!=HC_ACTION || action!=PM_REMOVE || !data || !g_hwnd) return result;
    auto& msg=*reinterpret_cast<MSG*>(data);
    if(BlockSeekKey(msg)) {
        msg.message=WM_NULL;
        return result;
    }
    // Keep the ordinary down/up pair so selection and dragging still work.
    if(msg.message==WM_LBUTTONDBLCLK && blockPlaylistDoubleClick && InPlaylist(msg.hwnd)) {
        msg.message=WM_LBUTTONDOWN;
        return result;
    }
    if(msg.message==WM_KEYDOWN && msg.wParam==VK_SHIFT && probePreview.active() &&
       NavigationForeground()) KeepProbePlaying();
    if(msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && g_mode==ModePreview &&
       NavigationForeground()) msg.hwnd=g_hwnd;
    if((msg.message==WM_MBUTTONDOWN || msg.message==WM_MBUTTONDBLCLK) &&
       NavigationMouseAt(msg.pt) && CanProbe()) {
        msg.hwnd=g_hwnd;
        msg.message=WM_WAVE_PROBE;
        msg.wParam&=MK_SHIFT;
        msg.lParam=0;
    }
    if(msg.message==WM_MOUSEWHEEL && msg.hwnd) {
        const POINT screen{GET_X_LPARAM(msg.lParam),GET_Y_LPARAM(msg.lParam)};
        if(NavigationMouseAt(screen)) {
            msg.hwnd=g_hwnd;
            msg.message=WM_WAVE_HOVER_WHEEL;
            msg.lParam=msg.time;
        } else if(protectWheelVolume && GetAncestor(msg.hwnd,GA_ROOT)==g_winamp &&
                  !InPlaylist(msg.hwnd) && !InPlaylist(WindowFromPoint(screen))) {
            msg.message=WM_NULL;
        }
    }
    return result;
}

// Winamp sends playback-status notifications immediately rather than waiting
// for our 170 ms display timer. Keep timer polling as a fallback.
LRESULT CALLBACK WinampEventProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                  UINT_PTR subclassId, DWORD_PTR refData) {
    if(message==WM_ACTIVATE && g_hwnd)
        PostMessageW(g_hwnd,WM_WAVE_INPUT_UPDATE,0,0);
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

void RectFill(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void RectOutline(HDC dc, RECT rect, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(dc, rect.left, rect.top, rect.right, rect.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

void Line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color, int thickness = 1) {
    HPEN pen = CreatePen(PS_SOLID, thickness, color);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, old);
    DeleteObject(pen);
}

void Text(HDC dc, const std::wstring& value, RECT rect, COLORREF color, UINT flags,
          HFONT font = nullptr) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    HGDIOBJ prev = SelectObject(dc, font ? font : g_font);
    DrawTextW(dc, value.c_str(), -1, &rect, flags | DT_NOPREFIX);
    SelectObject(dc, prev);
}

int ButtonUnder(POINT pt) {
    for (const auto& b : g_buttons)
        if (b.enabled && PtInRect(&b.bounds, pt)) return b.id;
    return 0;
}

void Layout(int width, int height) {
    // One compact row for LOAD, SEEK, IN and OUT, even at minimum window width.
    const int left = 22, right = std::max(left + 280, width - left);
    g_playingPlot = {left, 80, right-5, 203};
    g_buttons.clear();
    const int masterLeft = std::max(left + 445, right - 153);
    const int delayLeft = left + 143;
    g_delaySlider = {delayLeft + 124, 13,
        std::max(delayLeft + 155, masterLeft - 84), 31};
    g_buttons.push_back({BUTTON_STREAM_DELAY,
        {delayLeft, 9, delayLeft + 117, 36},
        g_streamDelayEnabled ? L"DELAY ON" : L"DELAY OFF", true});
    g_buttons.push_back({BUTTON_MASTER_AUTO,
        {masterLeft, 9, masterLeft + 153, 36},
        g_masterAuto ? L"WAVECUE AUTO ON" : L"WAVECUE AUTO OFF", true});
    const int autoLeft = right - 121, seekLeft = autoLeft - 79, loadLeft = seekLeft - 160;
    g_buttons.push_back({BUTTON_PLAYING_LOAD, {loadLeft, 45, loadLeft + 153, 73},
        L"LOAD WAVEFORM", !g_playingPath.empty() && g_playingIndex >= 0});
    g_buttons.push_back({BUTTON_SEEK, {seekLeft, 45, seekLeft + 72, 73},
        L"SEEK", SeekReady()});
    g_buttons.push_back({BUTTON_PLAYING_AUTO, {autoLeft, 45, autoLeft + 121, 73},
        L"AUTO IN/OUT", !g_playingPath.empty() && g_playingIndex >= 0});
    const struct { int id, w; const wchar_t* label; } specs[] = {
        {BUTTON_LOAD, 163, L"LOAD WAVEFORM"}, {BUTTON_SWITCH, 72, L"SWITCH"},
        {BUTTON_START, 82, L"SET IN"}, {BUTTON_END, 82, L"SET OUT"},
        {BUTTON_DELETE, 80, L"DELETE"},
        {BUTTON_AUTO, 125, L"AUTO IN/OUT"},
    };
    const bool compactButtons = width < 858;
    // Reserve the end of the AUTO IN/OUT column for the loop switch.
    const int loopTop=height-40, loopBottom=loopTop+22;
    constexpr int iconWidth=28;
    const int iconGap=compactButtons?7:8;
    const int loopOffset=compactButtons?14:24;
    int x = left;
    for (const auto& b : specs) {
        const int bw=b.w-(compactButtons?(b.id==BUTTON_LOAD?(width<758?58:55):b.id==BUTTON_AUTO?21:7):0);
        g_buttons.push_back({b.id, {x, 281, x + bw, 309},
            (compactButtons && b.id==BUTTON_LOAD)?L"LOAD WAVE":b.label, (b.id == BUTTON_LOAD || b.id == BUTTON_AUTO)
                ? !g_selectedPath.empty() : !g_selectedPath.empty() && !!g_wave});
        if(b.id==BUTTON_START || b.id==BUTTON_END || b.id==BUTTON_DELETE || b.id==BUTTON_AUTO) {
            const int id=b.id==BUTTON_START?BUTTON_LOOP_IN:b.id==BUTTON_END?BUTTON_LOOP_OUT:
                b.id==BUTTON_DELETE?BUTTON_HOLD:BUTTON_AUTO_LOOP;
            const auto label=id==BUTTON_LOOP_IN?L"LINK IN":id==BUTTON_LOOP_OUT?L"LINK OUT":
                id==BUTTON_HOLD?L"HOLD":L"AUTO";
            const int loopLeft=x+loopOffset;
            const int loopRight=id==BUTTON_AUTO_LOOP?x+bw-iconWidth-iconGap:loopLeft+bw;
            if(id==BUTTON_LOOP_IN) footerStatusRight=loopLeft-18;
            g_buttons.push_back({id,{loopLeft,loopTop,loopRight,loopBottom},label,
                !g_selectedPath.empty() && !!g_wave});
        }
        x += bw + (width<758 && b.id!=BUTTON_AUTO ? 4 : 7);
    }

    const int iconRight=x-7; // Exclude the trailing gap after AUTO IN/OUT.
    const int available=right-iconRight-7;
    const bool shortTools=available<260;
    const bool narrow=available<153;
    const int toolsWidth=narrow?131:shortTools?153:260;
    const int libraryWidth=narrow?70:shortTools?85:138;
    // Align PREVIEW with the planner. When the footer abbreviates its
    // buttons, leave room for the stopwatch and put the total above it.
    const int plannerLeft=right-toolsWidth;
    const int clockLeft=right-28;
    constexpr int previewWidth=107;
    const int previewLeft=std::min(plannerLeft,clockLeft-7-previewWidth);
    const int previewRight=previewLeft+previewWidth;
    const int readoutLeft=previewRight+8;
    const int readoutRight=clockLeft-7;
    g_playlistClockCompact=shortTools;
    g_buttons.push_back({BUTTON_PREVIEW, {previewLeft, 281, previewRight, 309},
        L"PREVIEW", !g_selectedPath.empty() && !!g_wave});
    g_buttons.push_back({BUTTON_PLAYLIST_TOTAL, {clockLeft, 281, right, 309}, L"", true});
    if (g_playlistClockCompact) {
        g_playlistClockLabel = {right - 215, 249, right, 278};
        g_playlistClockValue = g_playlistClockLabel;
    } else {
        g_playlistClockLabel = {readoutLeft, 249, readoutRight, 278};
        g_playlistClockValue = {readoutLeft, 281, readoutRight, 309};
    }
    g_buttons.push_back({BUTTON_LOOP_MODULE,{iconRight-iconWidth,loopTop,iconRight,loopBottom},L"",true});
    g_buttons.push_back({ID_PREF_PLANNER_OPEN,{plannerLeft,height-39,right-libraryWidth-7,height-11},
        narrow?L"PLAN":shortTools?L"PLANNER":L"SET PLANNER",true});
    g_buttons.push_back({ID_PREF_LIBRARY_OPEN,{right-libraryWidth,height-39,right,height-11},
        narrow?L"LIBRARY":shortTools?L"CATALOGUE":L"WAVE CATALOGUE",true});
    g_plot = {left,322,right-5,std::max(365,height-50)};
}

bool ToolVisible(int id);
bool ButtonActive(const Button& b) {
    if(b.id==ID_PREF_PLANNER_OPEN || b.id==ID_PREF_LIBRARY_OPEN) return ToolVisible(b.id);
    const Mode edit=g_mode==ModePreview?previewEdit:g_mode;
    return (b.id == BUTTON_PLAYLIST_TOTAL && g_playlistClock) ||
        (b.id == BUTTON_MASTER_AUTO && g_masterAuto) ||
        (b.id == BUTTON_STREAM_DELAY && g_streamDelayEnabled) ||
        (b.id == BUTTON_SEEK && g_mode == ModeSeek) ||
        (b.id == BUTTON_SWITCH && g_mode == ModeSwitch) ||
        (b.id == BUTTON_START && edit==ModeStart) ||
        (b.id == BUTTON_END && edit==ModeEnd) ||
        (b.id == BUTTON_PREVIEW && g_mode == ModePreview) ||
        (b.id == BUTTON_DELETE && DeletingMarker()) ||
        (b.id == BUTTON_LOOP_MODULE && loopModule) ||
        (b.id == BUTTON_LOOP_IN && edit==ModeLoopIn) ||
        (b.id == BUTTON_LOOP_OUT && edit==ModeLoopOut) ||
        (b.id == BUTTON_HOLD && holds.armed(g_selectedPath)) ||
        (b.id == BUTTON_AUTO_LOOP && g_cues.auto_loop) ||
        (b.id == BUTTON_AUTO && g_cues.auto_apply) ||
        (b.id == BUTTON_PLAYING_AUTO && g_playbackCues.auto_apply);
}
constexpr COLORREF PREVIEW_ORANGE = RGB(255,163,48);
COLORREF ButtonColor(const Button& b) {
    if (!b.enabled) return RGB(29, 29, 40);
    if (b.id == BUTTON_PREVIEW && ButtonActive(b)) return PREVIEW_ORANGE;
    if (b.id>=BUTTON_LOOP_IN && b.id<=BUTTON_LOOP_MODULE && ButtonActive(b)) return RGB(110,53,165);
    if (ButtonActive(b)) return RGB(53, 76, 53);
    return b.id == g_hover ? RGB(75, 70, 90) : RGB(53, 51, 68);
}

void DrawDelaySlider(HDC dc) {
    // Compact 0–60 second slider, adjustable without stopping the stream.
    RECT rail{g_delaySlider.left, 26, g_delaySlider.right, 30};
    RectFill(dc, rail, BORDER);
    const int width = std::max<int>(1, rail.right - rail.left);
    const int x = rail.left + g_streamDelaySeconds * width / 60;
    RECT used{rail.left, rail.top, x, rail.bottom};
    RectFill(dc, used, g_streamDelayEnabled ? LCD : MUTED);
    RECT thumb{x - 4, 19, x + 5, 37};
    RectFill(dc, thumb, g_streamDelayEnabled ? LCD : TEXT);
    RECT readout{g_delaySlider.right + 9, 13, g_delaySlider.right + 78, 44};
    Text(dc, std::to_wstring(g_streamDelaySeconds) + L" s", readout,
         g_streamDelayEnabled ? LCD : MUTED,
         DT_SINGLELINE | DT_VCENTER);
}

bool InDelaySlider(POINT pt) {
    RECT rect = g_delaySlider;
    rect.top = 10;
    rect.bottom = 46;
    return PtInRect(&rect, pt) != 0;
}

void SetDelayFromX(int x) {
    const int width = std::max<int>(1, g_delaySlider.right - g_delaySlider.left);
    const int distance = std::clamp<int>(x - g_delaySlider.left, 0, width);
    g_streamDelaySeconds = std::clamp((distance * 60 + width / 2) / width, 0, 60);
    UpdateDelayedPlayhead();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

void DrawButtons(HDC dc) {
    // Restrained raised/sunken beveled buttons from the classic Winamp era.
    for (const auto& b : g_buttons) {
        RectFill(dc, b.bounds, ButtonColor(b));
        const bool pressed = b.enabled && ButtonActive(b);
        COLORREF light = pressed ? RGB(20, 22, 30) : RGB(123, 119, 142);
        COLORREF dark = pressed ? RGB(122, 129, 112) : RGB(16, 17, 25);
        Line(dc, b.bounds.left, b.bounds.bottom - 1, b.bounds.left, b.bounds.top, light);
        Line(dc, b.bounds.left, b.bounds.top, b.bounds.right - 1, b.bounds.top, light);
        Line(dc, b.bounds.right - 1, b.bounds.top, b.bounds.right - 1, b.bounds.bottom - 1, dark);
        Line(dc, b.bounds.right - 1, b.bounds.bottom - 1, b.bounds.left, b.bounds.bottom - 1, dark);
        RECT label = b.bounds;
        if (pressed) OffsetRect(&label, 1, 1);
        if(b.id==BUTTON_LOOP_MODULE) {
            const LONG x=(label.left+label.right)/2, y=(label.top+label.bottom)/2;
            HPEN pen=CreatePen(PS_SOLID,1,pressed?RGB(255,235,255):TEXT);
            HGDIOBJ old=SelectObject(dc,pen);
            for(LONG d : {-1L,1L}) {
                const POINT arc[]={{x-8*d,y+d},{x-7*d,y-3*d},{x-4*d,y-6*d},
                    {x-d,y-7*d},{x+2*d,y-7*d},{x+5*d,y-5*d},{x+8*d,y-d}};
                const POINT head[]={{x+4*d,y-2*d},{x+8*d,y-d},{x+9*d,y-5*d}};
                Polyline(dc,arc,7);
                Polyline(dc,head,3);
            }
            SelectObject(dc,old);
            DeleteObject(pen);
        } else if (b.id == BUTTON_PLAYLIST_TOTAL) {
            // GDI stopwatch icon: no external asset, font or new dependency.
            const int cx = (label.left + label.right) / 2;
            const int cy = (label.top + label.bottom) / 2 + 1;
            const COLORREF ink = pressed ? LCD : TEXT;
            HPEN pen = CreatePen(PS_SOLID, 1, ink);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            Ellipse(dc, cx - 7, cy - 7, cx + 8, cy + 8);
            MoveToEx(dc, cx, cy, nullptr); LineTo(dc, cx, cy - 5);
            MoveToEx(dc, cx, cy, nullptr); LineTo(dc, cx + 4, cy + 2);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
            Line(dc, cx - 2, cy - 10, cx + 3, cy - 10, ink);
            Line(dc, cx, cy - 10, cx, cy - 7, ink);
        } else if (b.id == BUTTON_PREVIEW) {
            // Center the caption and GDI headphones together in the same hit target.
            const COLORREF ink = !b.enabled ? RGB(94,93,113) : pressed ? RGB(20,18,24) : TEXT;
            constexpr int iconWidth = 15, gap = 7;
            SIZE size{};
            HGDIOBJ oldFont = SelectObject(dc, g_font);
            GetTextExtentPoint32W(dc, b.text, lstrlenW(b.text), &size);
            SelectObject(dc, oldFont);
            const int left = (label.left + label.right - size.cx - gap - iconWidth) / 2;
            RECT caption{left, label.top, left + size.cx + 1, label.bottom};
            Text(dc, b.text, caption, ink, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
            const int cx = left + size.cx + gap + 7;
            const int cy = (label.top + label.bottom) / 2;
            HPEN pen = CreatePen(PS_SOLID, 1, ink);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            const POINT band[] = {{cx-7,cy+4},{cx-7,cy-1},{cx-6,cy-4},
                {cx-4,cy-6},{cx-2,cy-7},{cx+2,cy-7},{cx+4,cy-6},
                {cx+6,cy-4},{cx+7,cy-1},{cx+7,cy+4}};
            Polyline(dc, band, 10);
            RoundRect(dc, cx-7, cy, cx-2, cy+7, 3, 3);
            RoundRect(dc, cx+3, cy, cx+8, cy+7, 3, 3);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        } else {
            Text(dc, b.text, label, !b.enabled ? RGB(94, 93, 113) :
                 pressed ? LCD : TEXT, DT_SINGLELINE | DT_CENTER | DT_VCENTER,
                 (b.id>=BUTTON_LOOP_IN && b.id<=BUTTON_AUTO_LOOP) ? g_loopFont : g_font);
        }
    }
}

void DrawMarker(HDC dc, int64_t ms, COLORREF color, const wchar_t* label, bool large = true) {
    if (ms < 0 || !g_wave) return;
    int x = XAt(ms);
    Line(dc, x, g_plot.top + 2, x, g_plot.bottom - 2, color, large ? 2 : 1);
    const int tagTop=g_plot.top+(large?4:27);
    RECT tag{x + 3, tagTop, x + 74, tagTop+20};
    if (tag.right > g_plot.right) { tag.left = x - 73; tag.right = x - 2; }
    Text(dc, label, tag, color, DT_LEFT | DT_SINGLELINE);
}

HBRUSH GetLcdDotBrush(HDC dc) {
    if (g_lcdDotBrush) return g_lcdDotBrush;
    // Draw only ONE tile, then let GDI repeat it in hardware-optimized FillRect.
    HDC tileDc = CreateCompatibleDC(dc);
    if (!tileDc) return nullptr;
    HBITMAP tile = CreateCompatibleBitmap(dc, LCD_DOT_PITCH, LCD_DOT_PITCH);
    if (tile) {
        HGDIOBJ old = SelectObject(tileDc, tile);
        RECT tileRect{0, 0, LCD_DOT_PITCH, LCD_DOT_PITCH};
        HBRUSH background = CreateSolidBrush(LCD_BG);
        FillRect(tileDc, &tileRect, background);
        DeleteObject(background);
        SetPixelV(tileDc, 2, 2, LCD_DOT);
        SelectObject(tileDc, old);
        g_lcdDotBrush = CreatePatternBrush(tile);
        DeleteObject(tile);
    }
    DeleteDC(tileDc);
    return g_lcdDotBrush;
}

// Metadata badges remain visible even when only .meta exists and no
// waveform envelope has been decoded yet.
void DrawMetadataOnlyBadges(HDC dc) {
    const bool playing=(g_plot.top==g_playingPlot.top &&
                        g_plot.bottom==g_playingPlot.bottom);
    const int key=playing?g_playingMetaKey:g_selectedMetaKey;
    const int bpm=playing?g_playingMetaBpm:g_selectedMetaBpm;
    const std::wstring& path=playing?g_playingPath:g_selectedPath;
    if(g_showBpm && bpm>=80) {
        RECT bpmRect{g_plot.left+10,g_plot.top+8,
                     g_plot.left+74,g_plot.top+39};
        RectFill(dc,bpmRect,RGB(22,23,29));
        std::wstring label=std::to_wstring(bpm);
        if(ReadBpmChoice(path)) {
            if(bpm>=110) {
                label=std::to_wstring(bpm/2);
                if(bpm%2) label+=L".5";
            } else label=std::to_wstring(bpm*2);
        }
        Text(dc,label,bpmRect,RGB(239,216,105),
             DT_CENTER|DT_VCENTER|DT_SINGLELINE,g_bigFont);
    }
    if(g_showKey && key>=0) {
        RECT keyRect{g_plot.right-85,g_plot.top+8,
                     g_plot.right-10,g_plot.top+39};
        RectFill(dc,keyRect,RGB(22,23,29));
        Text(dc,harmonic::Camelot(key),keyRect,RGB(239,216,105),
             DT_CENTER|DT_VCENTER|DT_SINGLELINE,g_bigFont);
    }
}
// Small, recessed lenses. Rasterize once and blit from memory on repaint.
void DrawEnergyLamps(HDC dc,const RECT& plot,std::optional<double> score,unsigned char promoted,const EnergyVariant& variant){
    wavecue::lamps::project(g_energyMode.load(),score,promoted,variant);
    const int value=wavecue::lamps::level(score,promoted);
    constexpr int side=15;
    static const auto lenses=[](){
        std::array<std::array<DWORD,225>,5> images{};
        const int base[5][3]={{10,11,15},
            {GetRValue(ENERGY_LOW_BLUE),GetGValue(ENERGY_LOW_BLUE),GetBValue(ENERGY_LOW_BLUE)},
            {0,255,0},{254,1,241},{255,255,255}};
        for(int k=0;k<5;++k)for(int y=0;y<15;++y)for(int x=0;x<15;++x){
            const double dx=x-7.,dy=y-7.,r=std::sqrt(dx*dx+dy*dy);
            const double highlight=std::exp(-((dx+1.6)*(dx+1.6)+(dy+2)*(dy+2))/3.);
            DWORD pixel=0;
            for(int c=0;c<3;++c){
                const double bg=(BG>>(8*c))&255;
                const double rim=dy+dx*.45>0 ? 99+7*c : 4;
                double v=base[k][c]*(1.08-.017*r*r)+(k?188:34)*highlight;
                // Keep the core at the exact requested RGB, with a small upper-left reflection.
                if(k && r<=4.6)v=base[k][c]*std::min(1.,1.12-.035*r*r)+175.*std::max(0.,highlight-.18);
                if(r>4.6)v=r<5.7?4:rim;
                if(r>6.5)v+=(bg-v)*std::min(1.,r-6.5);
                pixel=(pixel<<8)|DWORD(std::clamp(v,0.,255.));
            }
            images[k][y*15+x]=pixel;
        }
        return images;
    }();
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof(h);h.biWidth=side;h.biHeight=-side;
    h.biPlanes=1;h.biBitCount=32;h.biCompression=BI_RGB;
    const int pitch=std::min(23,int(plot.bottom-plot.top-15)/2);
    for(int i=0;i<3;++i){
        int y=(plot.top+plot.bottom)/2+(1-i)*pitch-7;
        SetDIBitsToDevice(dc,plot.right+6,y,side,side,0,0,0,side,
            lenses[wavecue::lamps::lens(value,i)].data(),&info,DIB_RGB_COLORS);
    }
}

void DrawWave(HDC dc) {
    // Cached neutral LCD dots over pure black, with original cyan RMS envelope.
    RectFill(dc, g_plot, LCD_BG);
    RectOutline(dc, g_plot, LCD_FRAME);
    RECT inner = g_plot;
    InflateRect(&inner, -10, -9);
    const int cy = (inner.top + inner.bottom) / 2;
    const COLORREF edge = RGB(94, 97, 109);
    // GDI repeats a tiny bitmap across both waveform windows in one call.
    if (HBRUSH dots = GetLcdDotBrush(dc)) FillRect(dc, &inner, dots);
    // Recessed outer edge with short calibrated ticks, like Winamp's EQ.
    Line(dc, g_plot.left + 2, g_plot.top + 2, g_plot.right - 3, g_plot.top + 2,
         RGB(63, 66, 76));
    Line(dc, g_plot.left + 2, g_plot.bottom - 3,
         g_plot.right - 3, g_plot.bottom - 3, RGB(63, 66, 76));
    // Keep only the calibrated frame ticks; the background grid is dotted.
    for (int x = inner.left + 35; x < inner.right; x += 35) {
        Line(dc, x, g_plot.top + 2, x, g_plot.top + 6, edge);
        Line(dc, x, g_plot.bottom - 7, x, g_plot.bottom - 3, edge);
    }
    for (int y = g_plot.top + 12; y < g_plot.bottom - 8; y += 16) {
        Line(dc, g_plot.left + 2, y, g_plot.left + 6, y, edge);
        Line(dc, g_plot.right - 7, y, g_plot.right - 3, y, edge);
    }
    Line(dc, inner.left, cy, inner.right, cy, RGB(35, 38, 45));
    if (!g_wave || g_wave->rms.empty()) {
        std::wstring msg = SelectedLoading()
            ? (g_selectedLoad == wavecue::WaveQueue::Playing
                ? L"ANALYSE DU MORCEAU EN LECTURE..."
                : L"ANALYSE EN COURS : " + std::to_wstring(g_progress.load()) + L" %")
            : (g_status.find(L"Echec") != std::wstring::npos ||
               g_status.find(L"Erreur") != std::wstring::npos ||
               g_status.find(L"indisponible") != std::wstring::npos ||
               g_status.find(L"Impossible") != std::wstring::npos ||
               g_status.find(L"introuvable") != std::wstring::npos ||
               g_status.find(L"Aucune") != std::wstring::npos)
                  ? g_status : L"WAVEFORM NON CHARGEE";
        Text(dc, msg, inner, MUTED, DT_CENTER | DT_WORDBREAK | DT_VCENTER, g_bigFont);
        if (g_selectedLoad == wavecue::WaveQueue::Selected) {
            RECT bar{inner.left + 20, cy + 45, inner.right - 20, cy + 51};
            RectFill(dc, bar, BORDER);
            bar.right = bar.left + (bar.right - bar.left) * g_progress.load() / 100;
            RectFill(dc, bar, ACCENT);
        }
        DrawMetadataOnlyBadges(dc);
        return;
    }
    const int innerW = std::max<int>(1, inner.right - inner.left);
    const int half = std::max<int>(1, (inner.bottom - inner.top) / 2 - 7);
    const size_t n = g_wave->rms.size();
    // RMS-only envelope; no extra audio work during the repaint.
    HPEN pen = CreatePen(PS_SOLID, 1, LCD_WAVE);
    HGDIOBJ previous = SelectObject(dc, pen);
    for (int x = 0; x < innerW; ++x) {
        size_t a = static_cast<size_t>((static_cast<uint64_t>(x) * n) / innerW);
        size_t b = std::min(n, static_cast<size_t>(
            (static_cast<uint64_t>(x + 1) * n) / innerW));
        b = std::max(b, a + 1);
        uint16_t rmsValue = 0;
        for (size_t i = a; i < b; ++i) rmsValue = std::max(rmsValue, g_wave->rms[i]);
        const int amp = std::max(1, std::min(half, static_cast<int>(
            (static_cast<double>(rmsValue) * half * (g_normalizeRms ? g_wave->rmsDisplayGain : 1.0)) / 32768.0)));
        MoveToEx(dc, inner.left + x, cy - amp, nullptr);
        LineTo(dc, inner.left + x, cy + amp + 1);
    }
    SelectObject(dc, previous);
    DeleteObject(pen);

    if (g_showBpm && g_wave->bpm >= 80) {
        RECT bpmRect{g_plot.left + 10, g_plot.top + 8,
                     g_plot.left + 74, g_plot.top + 39};
        RectFill(dc, bpmRect, RGB(22, 23, 29));
        // BTrack estimates 80-160 BPM. On click, show the other musically
        // plausible interpretation: half-time for 110+, double-time below.
        // Represent odd half-tempos exactly (e.g. 135 -> 67.5).
        std::wstring tempoLabel = std::to_wstring(g_wave->bpm);
        if (g_wave->bpmDouble) {
            if (g_wave->bpm >= 110) {
                tempoLabel = std::to_wstring(g_wave->bpm / 2);
                if (g_wave->bpm % 2) tempoLabel += L".5";
            } else {
                tempoLabel = std::to_wstring(g_wave->bpm * 2);
            }
        }
        Text(dc, tempoLabel, bpmRect,
             RGB(239, 216, 105), DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_bigFont);
    }
    if (g_showKey && g_wave->harmonicKey >= 0) {
        RECT keyRect{g_plot.right - 85, g_plot.top + 8, g_plot.right - 10, g_plot.top + 39};
        RectFill(dc, keyRect, RGB(22, 23, 29));
        Text(dc, harmonic::Camelot(g_wave->harmonicKey), keyRect, RGB(239, 216, 105),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_bigFont);
    }
    const auto linkColor=g_cues.jumps()?RGB(255,220,55):RGB(195,128,255);
    DrawMarker(dc,g_cues.link_in,linkColor,g_cues.jumps()?L"JUMP IN":g_cues.has_loop()?L"LOOP IN":L"LINK IN",false);
    DrawMarker(dc,g_cues.link_out,linkColor,g_cues.jumps()?L"JUMP OUT":g_cues.has_loop()?L"LOOP OUT":L"LINK OUT",false);
    if (g_cues.start_ms >= 0)
        DrawMarker(dc, g_cues.start_ms, START, L"IN");
    if (g_cues.end_ms >= 0)
        DrawMarker(dc, g_cues.end_ms, END, L"OUT");
    for (size_t i = 0; i < g_cues.marks.size(); ++i) {
        int x = XAt(g_cues.marks[i]);
        Line(dc, x, inner.top, x, inner.bottom, CUE);
        RECT tag{x + 2, inner.bottom - 22, x + 48, inner.bottom - 2};
        Text(dc, std::to_wstring(i + 1), tag, CUE, DT_SINGLELINE);
    }
    // Only show playback position for the file currently playing in Winamp.
    if (g_playheadMs >= 0 && EqualPaths(g_selectedPath, g_playingPath)) {
        int x = XAt(g_playheadMs);
        Line(dc, x, g_plot.top + 1, x, g_plot.bottom - 1, RGB(246, 246, 248), 2);
    }
    if(g_plot.top!=g_playingPlot.top) return;
    RECT base{inner.left, g_plot.bottom + 10, inner.right, g_plot.bottom + 34};
    Text(dc, TimeLabel(0), base, MUTED, DT_SINGLELINE | DT_LEFT);
    Text(dc, TimeLabel(PlotDuration()), base, MUTED, DT_SINGLELINE | DT_RIGHT);
}

void DrawPlayingWave(HDC dc) {
    // The renderer is shared with the editing panel; restore all UI state
    // before processing any further input, so only the lower panel is editable.
    auto oldPlot = g_plot;
    auto oldWave = g_wave;
    auto oldCues = g_cues;
    auto oldSelectedPath = g_selectedPath;
    const auto oldLoading = g_selectedLoad;
    g_plot = g_playingPlot;
    g_wave = g_playingWave;
    g_cues = g_playbackCues;
    g_selectedPath = g_playingPath;
    g_selectedLoad = wavecue::WaveQueue::None;
    DrawWave(dc);
    if (g_streamDelayEnabled) {
        if (g_delayedPlayhead >= 0 && g_wave && g_wave->duration_ms > 0) {
            const int width = std::max(1L, g_plot.right - g_plot.left - 20L);
            const int x = g_plot.left + 10 + static_cast<int>(
                wavecue::clamp_ms(g_delayedPlayhead,
                    static_cast<int64_t>(g_wave->duration_ms)) * width /
                    static_cast<int64_t>(g_wave->duration_ms));
            Line(dc, x, g_plot.top + 1, x, g_plot.bottom - 1,
                 RGB(242, 79, 91), 2);
            RECT label{x + 5, g_plot.bottom - 26, x + 90, g_plot.bottom - 3};
            Text(dc, L"STREAM", label, RGB(242, 79, 91), DT_SINGLELINE);
        } else if (g_delayedOnPreviousTrack) {
            RECT msg{g_plot.left + 14, g_plot.top + 9,
                     g_plot.right - 10, g_plot.top + 34};
            Text(dc, L"STREAM : morceau precedent", msg, RGB(242, 79, 91),
                 DT_RIGHT | DT_SINGLELINE);
        }
    }
    if (!g_wave && g_playingLoading) {
        RECT msg = g_playingPlot;
        Text(dc, L"ANALYSE DU MORCEAU EN LECTURE...", msg, ACCENT,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    g_plot = oldPlot;
    g_wave = oldWave;
    g_cues = oldCues;
    g_selectedPath = oldSelectedPath;
    g_selectedLoad = oldLoading;
}

void Paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(hwnd, &ps);
    RECT full{};
    GetClientRect(hwnd, &full);
    int w = std::max(1L, full.right - full.left), h = std::max(1L, full.bottom - full.top);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
    HGDIOBJ previousBmp = SelectObject(dc, bitmap);
    RectFill(dc, full, BG);
    RECT toolbar{0, 0, w, 41};
    RectFill(dc, toolbar, PANEL);
    Line(dc, 0, 40, w, 40, BORDER);
    RECT title{22, 8, 170, 36};
    Text(dc, L"WAVECUE", title, LCD, DT_SINGLELINE | DT_LEFT | DT_VCENTER, g_bigFont);
    RECT playingLabel{22, 45, 174, 74};
    Text(dc, L"ACTUALLY PLAYING", playingLabel, SECTION_YELLOW, DT_SINGLELINE | DT_VCENTER);
    RECT playingFile{176, 45, std::max(177, w - 395), 74};
    Text(dc, g_playingPath.empty() ? L"Aucune lecture" : FileLabel(g_playingPath),
         playingFile, LCD, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    DrawPlayingWave(dc);
    DrawEnergyLamps(dc,g_playingPlot,g_playingWave?g_playingWave->energyScore:g_playingEnergy,g_playingWave?g_playingWave->k1:g_playingK1,g_playingWave?g_playingWave->variant:g_playingV4);
    Line(dc, 22, 242, w - 22, 242, BORDER);
    RECT selectedLabel{22, 249, 174, 278};
    Text(dc, L"SELECTED TRACK", selectedLabel, SECTION_YELLOW, DT_SINGLELINE | DT_VCENTER);
    RECT selectedFile{176, 249, std::max(177L, g_playlistClockLabel.left - 8), 278};
    Text(dc, g_selectedPath.empty() ? L"Aucun morceau selectionne" : FileLabel(g_selectedPath),
         selectedFile, LCD, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    DrawButtons(dc);
    const std::wstring clockValue = PlaylistClockText();
    const COLORREF clockColor = g_playlistPartial ? SECTION_YELLOW : LCD;
    const std::wstring clockTitle = g_playlistPartial ? L"PARTIAL TOTAL" : L"PLAYLIST TOTAL";
    if (g_playlistClockCompact) {
        Text(dc, clockTitle + L"  " + clockValue, g_playlistClockLabel, clockColor,
             DT_SINGLELINE | DT_RIGHT | DT_VCENTER | DT_END_ELLIPSIS);
    } else {
        Text(dc, clockTitle, g_playlistClockLabel, MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        Text(dc, clockValue, g_playlistClockValue, clockColor,
             DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS,
             g_playlistClock ? g_font : g_bigFont);
    }
    DrawDelaySlider(dc);
    DrawWave(dc);
    DrawEnergyLamps(dc,g_plot,g_wave?g_wave->energyScore:g_selectedEnergy,g_wave?g_wave->k1:g_selectedK1,g_wave?g_wave->variant:g_selectedV4);
    const auto cursor=CurrentCursor();
    const bool showNav=g_wave && cursor.cue>=0;
    // Starting at NAV is not a seek. Keep this display fallback out of cue placement.
    const bool openingNav=previewFromNav && wheelTarget<0 && cursor.cue<0 && cursor.pending>=0;
    const auto anchorMs=openingNav ? cursor.pending : probePreview.anchor;
    const bool showJump=g_wave && cursor.pending>=0 && anchorMs<0;
    if(g_wave && anchorMs>=0) {
        const int x=XAt(anchorMs);
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,RGB(76,255,126),3);
    }
    if(showJump) {
        const int x=XAt(cursor.pending);
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,RGB(32,118,255),3);
    }
    if(showNav) {
        const int x=XAt(cursor.cue);
        const bool listen=g_mode==ModePreview;
        Line(dc,x,g_plot.top+1,x,g_plot.bottom-1,listen?PREVIEW_ORANGE:RGB(76,255,126),listen?2:3);
    }
    // Draw selected-track times over the waveform, including the moving cursor.
    if(g_wave && !g_wave->rms.empty()) {
        auto stamp=[&](const std::wstring& value,bool right) {
            SIZE size{};
            HGDIOBJ old=SelectObject(dc,g_font);
            GetTextExtentPoint32W(dc,value.c_str(),static_cast<int>(value.size()),&size);
            SelectObject(dc,old);
            const LONG x=right?g_plot.right-10-size.cx-6:g_plot.left+10;
            RECT label{x,g_plot.bottom-size.cy-10,x+size.cx+6,g_plot.bottom-8};
            RectFill(dc,label,RGB(22,23,29));
            Text(dc,value,label,MUTED,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        };
        stamp(TimeLabel(0),false);
        stamp(TimeLabel(PlotDuration()),true);
    }
    RECT status{30,h-44,footerStatusRight,h-6};
    std::wstring hint = DeletingMarker() ? L"DELETE : cliquez sur un repere. Cliquez de nouveau sur DELETE pour annuler."
        : g_mode == ModePreview ? L"PREVIEW : clic pour ecouter, roulette pour naviguer, Echap pour arreter."
        : g_mode == ModeSeek ? L"SEEK : cliquez sur ACTUALLY PLAYING pour deplacer la lecture."
        : g_mode == ModeSwitch ? L"SWITCH : cliquez sur SELECTED TRACK pour lancer ce morceau a cet instant."
        : g_mode == ModeStart ? L"Cliquez sur la waveform pour placer IN."
        : g_mode == ModeEnd ? L"Cliquez sur la waveform pour placer OUT."
        : g_mode==ModeLoopIn ? L"Cliquez pour placer LINK IN."
        : g_mode==ModeLoopOut ? L"Cliquez pour placer LINK OUT."
        : L"";
    constexpr UINT timeFlags=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS;
    // Keep NAV at the green anchor until the first headphone timestamp arrives.
    const auto navMs=showNav ? cursor.cue : anchorMs;
    if(showJump || navMs>=0) {
        // Reserve the same space for either label and anchor the fractional digit.
        RECT label=status, value=status;
        label.right=label.left+55;
        value.left=label.right+3;
        value.right=std::min(value.right,value.left+94);
        Text(dc,showJump?L"JUMP":L"NAV",label,LCD,timeFlags,g_bigFont);
        Text(dc,TimeLabel(showJump?cursor.pending:navMs),value,LCD,timeFlags|DT_RIGHT,g_bigFont);
    } else {
        Text(dc,hint.empty()?g_status:hint,status,MUTED,DT_WORDBREAK|DT_END_ELLIPSIS|DT_EDITCONTROL);
    }
    BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, previousBmp);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

void ClearMarker() { g_marker = MarkerNone; g_markerIndex = -1; }

bool MarkAtX(int x) {
    ClearMarker();
    if (!g_wave) return false;
    int bestDistance = 9;
    auto inspect = [&](int64_t ms, Marker marker, int index) {
        if (ms < 0) return;
        int distance = abs(x - XAt(ms));
        if (distance < bestDistance) {
            bestDistance = distance;
            g_marker = marker;
            g_markerIndex = index;
        }
    };
    inspect(g_cues.link_in, MarkerLoopIn, -1);
    inspect(g_cues.link_out, MarkerLoopOut, -1);
    inspect(g_cues.start_ms, MarkerStart, -1);
    inspect(g_cues.end_ms, MarkerEnd, -1);
    for (size_t i = 0; i < g_cues.marks.size(); ++i)
        inspect(g_cues.marks[i], MarkerCue, static_cast<int>(i));
    return g_marker != MarkerNone;
}

void RemoveMarker() {
    switch (g_marker) {
    case MarkerLoopIn: g_cues.link_in=-1; g_cues.auto_loop=false; break;
    case MarkerLoopOut: g_cues.link_out=-1; g_cues.auto_loop=false; break;
    case MarkerStart: g_cues.start_ms = -1; break;
    case MarkerEnd: g_cues.end_ms = -1; break;
    case MarkerCue:
        if (g_markerIndex >= 0 && static_cast<size_t>(g_markerIndex) < g_cues.marks.size())
            g_cues.marks.erase(g_cues.marks.begin() + g_markerIndex);
        break;
    default: return;
    }
    ClearMarker();
    CommitCues();
    g_status = L"Repere supprime.";
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

bool MoveMarker(int64_t ms) {
    if (!g_wave) return false;
    bool valid = false;
    switch (g_marker) {
    case MarkerLoopIn: case MarkerLoopOut:
        valid=wavecue::set_link(g_cues,g_marker==MarkerLoopIn,ms,PlotDuration()); break;
    case MarkerStart: valid = wavecue::set_start(g_cues, ms, PlotDuration()); break;
    case MarkerEnd: valid = wavecue::set_end(g_cues, ms, PlotDuration()); break;
    case MarkerCue:
        if (g_markerIndex >= 0 && static_cast<size_t>(g_markerIndex) < g_cues.marks.size()) {
            g_cues.marks[static_cast<size_t>(g_markerIndex)] = ms;
            valid = true;
        }
        break;
    default: break;
    }
    return valid;
}

void ToggleTool(int id);
#include "navigation.inc"

void ActivateButton(int id, bool shifted=false) {
    if(id==BUTTON_LOOP_MODULE) {
        if(g_dragging || g_playlistClockInTick) return;
        loopModule=!loopModule;
        loopRun={};
        KillTimer(g_hwnd,loopTimer);
        KillTimer(g_hwnd,TIMER_PLAYLIST_TOTAL);
        g_playlistClock.reset();
        g_playlistTotal=-1;
        g_playlistPartial=false;
        g_status=loopModule?L"Liens actifs.":L"Liens ignores en lecture.";
        if(!WritePrivateProfileStringW(L"Navigation",L"LoopModule",loopModule?L"1":L"0",
            (g_dataDir+L"\\preview.ini").c_str()))
            g_status=L"LINK : sauvegarde impossible.";
        RefreshButtonLayout();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    const bool loopBoundary=id==BUTTON_LOOP_IN || id==BUTTON_LOOP_OUT;
    if((id==BUTTON_START || id==BUTTON_END || loopBoundary) &&
       (g_mode==ModePreview || CursorVisible())) {
        const auto ms=CurrentCursor().cue;
        const auto path=g_selectedPath;
        const auto row=g_selectedIndex;
        SelectPlaylistItem();
        if(row!=g_selectedIndex || path!=g_selectedPath) return;
        if(g_mode==ModePreview && !shifted) {
            const Mode target=loopBoundary ? (id==BUTTON_LOOP_IN?ModeLoopIn:ModeLoopOut)
                                           : (id==BUTTON_START?ModeStart:ModeEnd);
            previewEdit=previewEdit==target?ModeNone:target;
            ClearMarker();
            InvalidateRect(g_hwnd,nullptr,FALSE);
        } else {
            previewEdit=ModeNone;
            if(loopBoundary) PlaceLoop(id==BUTTON_LOOP_IN,ms);
            else PlaceCursorCue(id==BUTTON_START,ms);
            InvalidateRect(g_hwnd,nullptr,FALSE);
        }
        return;
    }
    if(id>=BUTTON_LOOP_IN && id<=BUTTON_AUTO_LOOP) {
        const auto path=g_selectedPath;
        SelectPlaylistItem();
        if(path!=g_selectedPath) return;
        if(id==BUTTON_HOLD) { ToggleLoopHold(); return; }
        if(id==BUTTON_AUTO_LOOP) { ToggleAutoLoop(); return; }
        const auto mode=id==BUTTON_LOOP_IN?ModeLoopIn:ModeLoopOut;
        g_mode=g_mode==mode?ModeNone:mode;
        ClearMarker();
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(g_mode==ModePreview && id==BUTTON_DELETE) {
        previewEdit=previewEdit==ModeDelete?ModeNone:ModeDelete;
        g_status=previewEdit==ModeDelete ? L"DELETE : choisissez un repere." : L"PREVIEW";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(id==BUTTON_LOAD || id==BUTTON_SWITCH || id==BUTTON_SEEK || id==BUTTON_DELETE)
        ResetWheel();
    if(id==ID_PREF_PLANNER_OPEN || id==ID_PREF_LIBRARY_OPEN) {ToggleTool(id);return;}
    if(g_mode==ModePreview && (id==BUTTON_LOAD || id==BUTTON_SWITCH || id==BUTTON_SEEK)) StopPreview();
    switch (id) {
    case BUTTON_PREVIEW:
        if(g_mode==ModePreview) {
            StopPreview();g_status=L"PREVIEW : arrete.";
        } else if(previewEndpoint.empty()) {
            g_status=L"PREVIEW : choisissez une sortie casque dans Audio Preview.";
            g_propertiesPage=5;
            if(g_propertiesHwnd && IsWindow(g_propertiesHwnd)) ShowPropertiesPage(5);
            ShowPropertiesWindow();
        } else {
            ClearMarker();
            g_mode=ModePreview;
            if(CursorVisible()) {
                previewFromNav=true;
                previewPlayer.start(g_selectedPath,previewEndpoint,navigation.position);
                g_status=L"PREVIEW";
            } else g_status=L"PREVIEW : cliquez dans la waveform du titre selectionne.";
        }
        break;
    case BUTTON_PLAYLIST_TOTAL: StartPlaylistClock(g_hwnd); break;
    case BUTTON_STREAM_DELAY:
        g_streamDelayEnabled = !g_streamDelayEnabled;
        UpdateDelayedPlayhead();
        SaveStreamDelay();
        RefreshButtonLayout();
        g_status = g_streamDelayEnabled
            ? L"Indicateur Twitch actif : delai visuel estime, sans traitement audio."
            : L"Indicateur Twitch desactive.";
        break;
    case BUTTON_MASTER_AUTO:
        g_masterAuto = !g_masterAuto;
        loopRun.hold=false;
        loopRun.previous=-1;
        loopRun.seekDeadline=0;
        g_cueHookAuto.store(g_masterAuto && g_earlyInEnabled);
        if (!g_masterAuto) {
            g_earlyRequest.store(0);
            g_earlyExpectedFlush.store(-1);
            SetCueGate();
        }
        SaveMasterAuto();
        // Toggling the master switch in mid-song must never rewind or
        // immediately skip because the playhead passed OUT while disabled.
        g_startPending = false;
        g_skipSent = g_masterAuto && g_playbackCues.end_ms >= 0 &&
                     g_playheadMs >= g_playbackCues.end_ms;
        g_status = g_masterAuto
            ? L"Auto IN/OUT et boucles actifs. Les reglages des chansons sont conserves."
            : L"Auto IN/OUT et boucles suspendus. Lecture Winamp normale.";
        RefreshButtonLayout();
        break;
    case BUTTON_LOAD: RequestLoad(); break;
    case BUTTON_PLAYING_LOAD: RequestPlayingLoad(); break;
    case BUTTON_SEEK:
        g_mode = g_mode == ModeSeek ? ModeNone : ModeSeek;
        g_status = g_mode == ModeSeek
            ? L"SEEK : cliquez dans ACTUALLY PLAYING pour deplacer la lecture."
            : L"SEEK desactive.";
        break;
    case BUTTON_SWITCH:
        g_mode = g_mode == ModeSwitch ? ModeNone : ModeSwitch;
        g_status = g_mode == ModeSwitch
            ? L"SWITCH : cliquez dans SELECTED TRACK pour jouer ce morceau a cet endroit."
            : L"SWITCH annule.";
        break;
    case BUTTON_START: g_mode = g_mode == ModeStart ? ModeNone : ModeStart; break;
    case BUTTON_END: g_mode = g_mode == ModeEnd ? ModeNone : ModeEnd; break;
    case BUTTON_DELETE:
        g_mode = g_mode == ModeDelete ? ModeNone : ModeDelete;
        g_status = g_mode == ModeDelete
            ? L"Mode suppression : cliquez sur une ligne IN, OUT ou CUE."
            : L"Mode suppression termine.";
        break;
    case BUTTON_PLAYING_AUTO:
        if (!g_playingPath.empty() && g_playingIndex >= 0) {
            g_playbackCues.auto_apply = !g_playbackCues.auto_apply;
            SaveCues(g_playingPath, g_playbackCues);
            // Selected-track editor and playing panel must show the same
            // persisted setting when they refer to the same audio file.
            if (_wcsicmp(g_selectedPath.c_str(), g_playingPath.c_str()) == 0)
                g_cues.auto_apply = g_playbackCues.auto_apply;
            // Enabling Auto mid-track must not instantly skip an already
            // passed OUT boundary; do not rewind to IN either.
            if (g_playbackCues.auto_apply)
                g_skipSent = g_playbackCues.end_ms >= 0 &&
                             g_playheadMs >= g_playbackCues.end_ms;
            g_status = g_playbackCues.auto_apply
                ? L"Auto IN/OUT actif pour le morceau en lecture."
                : L"Auto IN/OUT desactive pour le morceau en lecture.";
        }
        break;
    case BUTTON_AUTO:
        if (!g_selectedPath.empty()) {
            g_cues.auto_apply = !g_cues.auto_apply;
            CommitCues();
            // A new activation on the current track must not cause an accidental
            // immediate OUT skip; it applies at the next boundary crossing.
            if (g_cues.auto_apply && _wcsicmp(g_selectedPath.c_str(), g_playingPath.c_str()) == 0)
                g_skipSent = (g_cues.end_ms >= 0 && g_playheadMs >= g_cues.end_ms);
            g_status = g_cues.auto_apply
                ? L"Auto IN/OUT actif pour ce morceau seulement."
                : L"Auto IN/OUT desactive pour ce morceau.";
        }
        break;
    default: break;
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// The tempo badge is interactive in either panel. It never triggers seek
// or cue editing, and the chosen half/double-time view is saved per song.
bool ClickBpmBadge(POINT pt) {
    const bool selected = PtInRect(&g_plot, pt) != 0;
    const bool playing = PtInRect(&g_playingPlot, pt) != 0;
    if (!selected && !playing) return false;
    const RECT& plot = selected ? g_plot : g_playingPlot;
    std::shared_ptr<WaveData> wave = selected ? g_wave : g_playingWave;
    const std::wstring& path = selected ? g_selectedPath : g_playingPath;
    const int cachedBpm=selected?g_selectedMetaBpm:g_playingMetaBpm;
    const int bpm=wave?wave->bpm:cachedBpm;
    if (!g_showBpm || bpm < 80 || path.empty()) return false;
    RECT badge{plot.left + 10, plot.top + 8, plot.left + 74, plot.top + 39};
    if (!PtInRect(&badge, pt)) return false;
    const bool doubled=!ReadBpmChoice(path);
    if(wave) wave->bpmDouble=doubled;
    WriteBpmChoice(path,doubled);
    if (g_wave && _wcsicmp(path.c_str(), g_selectedPath.c_str()) == 0)
        g_wave->bpmDouble = wave->bpmDouble;
    if (g_playingWave && _wcsicmp(path.c_str(), g_playingPath.c_str()) == 0)
        g_playingWave->bpmDouble = wave->bpmDouble;
    g_status = !doubled ? L"Tempo detecte restaure." :
        (bpm >= 110 ? L"Tempo divise par deux et memorise." :
                      L"Tempo multiplie par deux et memorise.");
    InvalidateRect(g_hwnd, &g_plot, FALSE);
    InvalidateRect(g_hwnd, &g_playingPlot, FALSE);
    return true;
}

// Winamp may send synchronous status notifications while changing the row
// or opening the decoder. Keep the manual target intact through both calls.
void StartAtPosition(const std::wstring& path, int64_t ms, int row=-1) {
    g_manualStarting=true;
    g_manualReadyTick=0;
    g_earlyCuePath.clear();
    g_switchPendingPath=path;
    g_switchPendingMs=ms;
    g_switchPendingUntil=GetTickCount64()+5000;
    if(row>=0) SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(row),IPC_SETPLAYLISTPOS);
    SendMessageW(g_winamp,WM_COMMAND,WINAMP_BUTTON2,0);
    g_manualStarting=false;
}

void SeekPlayingTrack(int64_t ms) {
    if(!g_winamp || !IsWindow(g_winamp) || !SeekReady()) return;
    const int row=static_cast<int>(SendMessageW(g_winamp,WM_WA_IPC,0,IPC_GETLISTPOS));
    if(row<0 || !EqualPaths(PlaylistPath(row),g_playingPath)) {
        g_status=L"SEEK : morceau change.";
        return;
    }
    const auto state=SendMessageW(g_winamp,WM_WA_IPC,0,IPC_ISPLAYING);
    if(state==0) {
        // The upper panel already points to Winamp's current row.
        StartAtPosition(g_playingPath,ms);
        g_status=L"SEEK : lancement au point "+TimeLabel(ms)+L".";
        PollWinamp();
    } else if(state==1 || state==3) {
        const auto result=SendMessageW(g_winamp,WM_WA_IPC,static_cast<WPARAM>(ms),IPC_JUMPTOTIME);
        if(result==0) g_status=L"SEEK : lecture deplacee a "+TimeLabel(ms)+L".";
        else g_status=L"SEEK : deplacement refuse.";
    }
}

void ClickPlot(POINT pt) {
    if (!g_wave || !IsInPlot(pt)) return;
    // SEEK is armed for the playing panel only.
    if (g_mode == ModeSeek) return;
    // Consume the placement before ResetWheel or preview seeking.
    const bool loopBoundary=previewEdit==ModeLoopIn || previewEdit==ModeLoopOut;
    if(g_mode==ModePreview && (previewEdit==ModeStart || previewEdit==ModeEnd || loopBoundary)) {
        const bool start=previewEdit==ModeStart || previewEdit==ModeLoopIn;
        SelectPlaylistItem();
        if(g_mode!=ModePreview || !g_wave) return;
        const auto ms=MsAt(pt.x);
        const bool placed=loopBoundary?PlaceLoop(start,ms):PlaceCursorCue(start,ms);
        if(placed) previewEdit=ModeNone;
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    // A delete click (including a miss) must never seek or cancel a queued jump.
    if (DeletingMarker()) {
        if (MarkAtX(pt.x)) {
            previewEdit=ModeNone;
            RemoveMarker();
        } else g_status = L"Pour supprimer, cliquez sur une ligne coloree.";
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    ResetWheel();
    const int64_t ms = MsAt(pt.x);
    if(g_mode==ModePreview) {
        previewPlayer.start(g_selectedPath,previewEndpoint,ms);
        g_status=L"PREVIEW";
        InvalidateRect(g_hwnd,nullptr,FALSE);
        return;
    }
    if(g_mode==ModeLoopIn || g_mode==ModeLoopOut) {
        if(PlaceLoop(g_mode==ModeLoopIn,ms)) g_mode=ModeNone;
        return;
    }
    if (g_mode == ModeSwitch) {
        // Explicit two-step action; never alter stored IN/OUT markers.
        g_mode = ModeNone;
        if (!g_winamp || !IsWindow(g_winamp) || g_selectedIndex < 0 ||
            g_selectedPath.empty()) {
            g_status = L"SWITCH indisponible : selection invalide.";
        } else {
            StartAtPosition(g_selectedPath,ms,g_selectedIndex);
            g_status = L"SWITCH : lancement au point " + TimeLabel(ms) + L".";
            PollWinamp();
        }
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (g_mode == ModeStart || g_mode == ModeEnd) {
        if (PlaceCursorCue(g_mode == ModeStart, ms)) g_mode = ModeNone;
        return;
    }
    if (MarkAtX(pt.x)) {
        g_dragging = true;
        g_moved = false;
        g_down = pt;
        SetCapture(g_hwnd);
    } else {
        ClearMarker();
        g_status.clear();
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// A separate lightweight native Win32 settings window. It deliberately
// keeps preferences separate from the waveform and cue editor layout.
// The properties panel uses Win32 controls only: no web runtime or GPU.
HWND g_batchProgressLabel = nullptr;
HWND g_analysisMetricsLabel = nullptr;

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
void WlIndexStatus() {
    if(!g_indexProgressLabel || !IsWindow(g_indexProgressLabel)) return;
    const int done=g_indexCompleted.load(),total=g_indexTotal.load();
    std::wstring line;
    if(g_indexRunning.load())
        line=L"Indexing: "+std::to_wstring(done)+L" / "+std::to_wstring(total);
    else if(total>0)
        line=L"Index: "+std::to_wstring(done)+L" / "+std::to_wstring(total)+
            (done<total?L" - cancelled":L" - complete");
    else line=g_energyEnabled.load()?L"Ready. Index missing Key, BPM and Energy.":L"Ready. Index missing Key and BPM.";
    SetWindowTextW(g_indexProgressLabel,line.c_str());
}
void WlIndexCancel() {
    if(g_turboActive.load()){
        if(!g_turboStop.exchange(true))++g_indexGeneration;
        WlIndexStatus();return;
    }
    {
        std::lock_guard<std::mutex> lock(g_taskMutex);
        ++g_indexGeneration;
        g_indexTasks.clear();
        g_indexRunning=false;
    }
    WlIndexStatus();
}
void WlIndexCollect(const std::wstring& folder,int depth,std::vector<Task>& pending,
                    uint64_t generation,size_t limit=10000,bool turbo=false) {
    if(depth>35 || pending.size()>=limit ||
       generation!=g_indexGeneration.load()) return;
    WIN32_FIND_DATAW data{};
    HANDLE h=FindFirstFileW((folder+L"\\*").c_str(),&data);
    if(h==INVALID_HANDLE_VALUE) return;
    do {
        if(generation!=g_indexGeneration.load()) break;
        const std::wstring name=data.cFileName;
        if(name==L"." || name==L"..") continue;
        if(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        const std::wstring path=folder+L"\\"+name;
        if(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WlIndexCollect(path,depth+1,pending,generation,limit,turbo);
        } else if(WlAudioFile(name)) {
            FileStamp stamp{};
            if(!ReadFileStamp(path,stamp)) continue;
            Task task{path,stamp};
            task.generation=generation;
            task.index=true;
            task.turbo=turbo;
            task.doKey=true;
            task.doBpm=true;
            // Read only the small metadata sidecar:
            // no peaks, RMS or audio data are loaded for completed titles.
            int key=-2,bpm=-2;
            ReadTrackMetadata(task,key,bpm);
            task.doEnergy=g_energyEnabled.load();
            std::optional<double> prior;
            if(key!=-2 && bpm!=-2 && (!task.doEnergy || ReadEnergy(task,prior,nullptr,true))) continue;
            pending.push_back(std::move(task));
            if(turbo){g_turboTotal=static_cast<int>(pending.size());g_indexTotal=g_turboTotal.load();}
        }
    } while(pending.size()<limit && FindNextFileW(h,&data));
    FindClose(h);
}
void WlIndexUpdateField() {
    HWND edit=GetDlgItem(g_propertiesHwnd,ID_PREF_INDEX_PATH);
    if(edit) SetWindowTextW(edit,WlFolderSummary(wlIndexFolders).c_str());
}
void WlIndexSaveFolders() {
    WlSaveFoldersTo(L"wave_catalogue_index_folders.txt",wlIndexFolders);
    WlIndexUpdateField();
}
void WlIndexBrowsePref() {
    if(WlChooseFolder(g_propertiesHwnd,wlIndexFolders))
        WlIndexSaveFolders();
}
void WlIndexMenuPref() {
    if(WlFolderMenu(g_propertiesHwnd,
        GetDlgItem(g_propertiesHwnd,ID_PREF_INDEX_MENU),wlIndexFolders))
        WlIndexSaveFolders();
}
void WlIndexClearPref() {
    if(wlIndexFolders.empty()) return;
    wlIndexFolders.clear();
    WlIndexSaveFolders();
}
#include "turbo_index.inc"

void WlIndexStart() {
    if(g_indexRunning.load() || g_turboActive.load()) {
        MessageBoxW(g_propertiesHwnd,L"An indexing job is already running.",
                    L"Wave Catalogue",MB_OK|MB_ICONINFORMATION);
        return;
    }
    WlLoadIndexFolders();
    if(wlIndexFolders.empty()) {
        MessageBoxW(g_propertiesHwnd,L"Add one or more folders before indexing.",
                    L"Wave Catalogue",MB_OK|MB_ICONWARNING);
        return;
    }
    const std::wstring message=std::wstring(g_energyEnabled.load()?
        L"Index missing Key, BPM and Energy (all profiles) in ":L"Index missing Key and BPM in ")+
        std::to_wstring(wlIndexFolders.size())+
        L" selected folder(s), including subfolders?\r\n\r\n"
        L"Existing caches are reused; decoding may take time.";
    if(MessageBoxW(g_propertiesHwnd,message.c_str(),L"Index Folder",
                   MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
    const uint64_t generation=++g_indexGeneration;
    std::vector<Task> pending;
    for(const auto& root:wlIndexFolders) {
        if(pending.size()>=10000 || generation!=g_indexGeneration.load()) break;
        WlIndexCollect(root,0,pending,generation);
    }
    // Overlapping search roots should never schedule duplicate analyses.
    std::sort(pending.begin(),pending.end(),[](const Task& a,const Task& b){
        return _wcsicmp(a.path.c_str(),b.path.c_str())<0;
    });
    pending.erase(std::unique(pending.begin(),pending.end(),
        [](const Task& a,const Task& b){
            return _wcsicmp(a.path.c_str(),b.path.c_str())==0;
        }),pending.end());
    {
        std::lock_guard<std::mutex> lock(g_taskMutex);
        g_indexTasks.clear();
        for(auto& task:pending) g_indexTasks.push_back(std::move(task));
        g_indexCompleted=0;
        g_indexTotal=static_cast<int>(pending.size());
        g_indexRunning=!pending.empty();
    }
    WlIndexStatus();
    if(!pending.empty()) g_taskWake.notify_one();
}

void ShowPropertiesPage(int page) {
    g_propertiesPage = page;
    if (!g_propertiesHwnd || !IsWindow(g_propertiesHwnd)) return;
    for (HWND control : g_propertyPageControls)
        if (IsWindow(control)) DestroyWindow(control);
    g_propertyPageControls.clear();
    g_batchProgressLabel = nullptr;
    g_indexProgressLabel = nullptr;
    g_analysisMetricsLabel = nullptr;
    g_earlyInDiagnosticLabel = nullptr;

    // Left navigation and recessed content panel follow classic Winamp.
    if (page == 0) {
        AddPrefControl(SS_LEFT, L"STATIC", L"General Preferences", 218, 20, 420, 24);
        AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP, L"BUTTON",
            L"Auto Load waveform (Selected + Actually Playing)",
            219, 67, 420, 25, ID_PREF_AUTO);
        HWND check = g_propertyPageControls.back();
        SendMessageW(check, BM_SETCHECK,
            g_autoAnalyzeSelection ? BST_CHECKED : BST_UNCHECKED, 0);
        AddPrefControl(SS_LEFT, L"STATIC",
            L"Analyse automatiquement les nouveaux titres locaux.\r\n"
            L"Les fichiers deja en cache s'affichent immediatement.",
            237, 96, 415, 48);
        AddPrefControl(SS_LEFT,L"STATIC",L"Playback protection",218,168,420,24);
        HWND guard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Block Winamp volume changes by mouse wheel",219,200,425,25,ID_PROTECT_VOLUME);
        SendMessageW(guard,BM_SETCHECK,protectWheelVolume?BST_CHECKED:BST_UNCHECKED,0);
        HWND clickGuard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Block double-click playback in Playlist Editor",219,233,425,25,ID_BLOCK_DOUBLE_CLICK);
        SendMessageW(clickGuard,BM_SETCHECK,blockPlaylistDoubleClick?BST_CHECKED:BST_UNCHECKED,0);
        HWND arrowGuard=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Block seeking with Left / Right arrow keys",219,266,425,25,ID_BLOCK_ARROW_SEEK);
        SendMessageW(arrowGuard,BM_SETCHECK,blockArrowSeek?BST_CHECKED:BST_UNCHECKED,0);
        AddPrefControl(SS_LEFT,L"STATIC",L"Mouse navigation",218,312,420,24);
        HWND outsideNav=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Navigate waveform outside WaveCue",219,344,425,25,ID_NAV_OUTSIDE_WAVE);
        SendMessageW(outsideNav,BM_SETCHECK,navigateOutsideWaveCue?BST_CHECKED:BST_UNCHECKED,0);
        AddPrefControl(SS_LEFT,L"STATIC",
            L"Off: focus WaveCue to navigate; other windows scroll normally.",
            237,373,410,40);
    } else if (page == 1) {
        AddPrefControl(SS_LEFT, L"STATIC", L"Analysis Preferences",
            218, 20, 420, 24);
        auto option=[](int y, int id, bool enabled, const wchar_t* title, const wchar_t* detail) {
            HWND box=AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP,L"BUTTON",
                title,219,y,423,25,id);
            SendMessageW(box,BM_SETCHECK,enabled?BST_CHECKED:BST_UNCHECKED,0);
            AddPrefControl(SS_LEFT,L"STATIC",detail,238,y+28,410,43);
        };
        option(62,ID_PREF_RMS_GAIN,g_normalizeRms,L"Amplify quiet waveforms (RMS)",
            L"Boosts the waveform display only. Playback volume stays unchanged.");
        option(148,ID_PREF_SHOW_KEY,g_showKey,L"Analyze musical key (Camelot)",
            L"Detects the key for harmonic mixing. Previously cached keys remain available.");
        option(234,ID_PREF_SHOW_BPM,g_showBpm,L"Analyze tempo (BPM)",
            L"Uses BTrack to estimate the tempo for Set Planner and Wave Catalogue.");
        option(320,ID_PREF_ENERGY,g_energyEnabled.load(),L"Analyze energy (Chill to Full-On)",
            L"Caches energy for Wave Catalogue. Set Planner ranks tracks relative to the current set.");
        RECT client{};
        GetClientRect(g_propertiesHwnd,&client);
        g_analysisMetricsLabel=AddPrefControl(SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
            L"STATIC",g_analysisFooter.c_str(),218,client.bottom-54,client.right-354,29);
        if(g_analysisMetricsLabel && g_loopFont)
            SendMessageW(g_analysisMetricsLabel,WM_SETFONT,(WPARAM)g_loopFont,TRUE);
    } else if (page == 2) {
        AddPrefControl(SS_LEFT, L"STATIC", L"Set Planner", 218, 20, 420, 24);
        AddPrefControl(SS_LEFT, L"STATIC",
            L"Read-only harmonic sandbox for the Winamp playlist.\r\n"
            L"Import cached Camelot/BPM, lock tracks and transitions,\r\n"
            L"sort free tracks, or keep uncertain songs in reserve.\r\n\r\n"
            L"Changes never alter the real Winamp playlist.",
            219, 73, 427, 120);
        AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Open Set Planner",
            219, 216, 205, 30, ID_PREF_PLANNER_OPEN);
        AddPrefControl(SS_LEFT, L"STATIC", L"Playlist preloading", 218, 268, 420, 24);
        AddPrefControl(SS_LEFT, L"STATIC",
            L"Maximum : 30 titres locaux non analyses par lot.",
            219, 300, 425, 24);
        AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Batch Load",
            219, 338, 199, 29, ID_PREF_BATCH);
        AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Cancel",
            429, 338, 100, 29, ID_PREF_BATCH_CANCEL);
        g_batchProgressLabel = AddPrefControl(SS_LEFT, L"STATIC",
            L"", 219, 380, 400, 24);
        UpdatePropertiesProgress();
    } else if (page == 4) {
        WlLoadRoot();
        WlLoadIndexFolders();
        AddPrefControl(SS_LEFT, L"STATIC", L"Wave Catalogue", 218, 20, 420, 24);
        AddPrefControl(SS_LEFT, L"STATIC",
            g_energyEnabled.load()?
            L"Search by Camelot, BPM or Energy.\r\nIndex Folder adds Key, BPM and all energy profiles.\r\nExisting analyses are reused.":
            L"Search by Camelot, BPM or cached Energy.\r\nEnable Analyze energy to index all three energy\r\nprofiles alongside Key and BPM.",
            219, 55, 427, 70);
        AddPrefControl(BS_OWNERDRAW, L"BUTTON", L"Open Wave Catalogue",
            219, 132, 205, 30, ID_PREF_LIBRARY_OPEN);
        AddPrefControl(SS_LEFT, L"STATIC", L"Folders to index",219,184,420,24);
        AddPrefControl(WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY, L"EDIT",
            WlFolderSummary(wlIndexFolders).c_str(), 219, 214, 258, 27, ID_PREF_INDEX_PATH);
        AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"+",
            482,214,35,27,ID_PREF_INDEX_BROWSE);
        AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"▼",
            522,214,35,27,ID_PREF_INDEX_MENU);
        AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Clear",
            562,214,65,27,ID_PREF_INDEX_CLEAR);
        AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Index Folder",
            219,255,199,29,ID_PREF_INDEX_START);
        AddPrefControl(BS_OWNERDRAW,L"BUTTON",L"Cancel",
            429,255,100,29,ID_PREF_INDEX_CANCEL);
        AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Turbo",
            534,255,94,29,ID_PREF_TURBO_INDEX);
        g_indexProgressLabel=AddPrefControl(SS_LEFT,L"STATIC",L"",
            219,304,425,30);
        WlIndexStatus();
    } else if(page==5) {
        AddPrefControl(SS_LEFT,L"STATIC",L"Audio Preview",218,20,420,24);
        AddPrefControl(SS_LEFT,L"STATIC",L"Headphone output (WASAPI)",219,49,420,24);
        HWND outputs=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
            219,72,421,235,ID_PREVIEW_DEVICE);
        previewDevices=audition::devices();
        SendMessageW(outputs,CB_ADDSTRING,0,(LPARAM)L"Disabled - select an output");
        int selected=0;
        for(size_t i=0;i<previewDevices.size();++i) {
            const auto& dev=previewDevices[i];
            const LRESULT idx=SendMessageW(outputs,CB_ADDSTRING,0,(LPARAM)dev.name.c_str());
            if(idx<0) continue;
            SendMessageW(outputs,CB_SETITEMDATA,idx,i);
            if(dev.id==previewEndpoint) selected=int(idx);
        }
        SendMessageW(outputs,CB_SETCURSEL,selected,0);
        AddPrefControl(SS_LEFT,L"STATIC",L"Preview volume",219,121,155,24);
        AddPrefControl(SS_LEFT,L"STATIC",L"Fixed step per notch",389,121,245,24);
        HWND wheel=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
            389,145,180,230,ID_WHEEL_STEP);
        for(int step:wheelSteps) {
            auto label=step<1000?std::to_wstring(step)+L" ms":std::to_wstring(step/1000)+(step%1000?L".5 s":L" s");
            SendMessageW(wheel,CB_ADDSTRING,0,(LPARAM)label.c_str());
        }
        SendMessageW(wheel,CB_SETCURSEL,wheelIndex,0);
        HWND reverse=AddPrefControl(BS_AUTOCHECKBOX | WS_TABSTOP,L"BUTTON",
            L"Invert mouse wheel direction",219,177,425,24,ID_WHEEL_INVERT);
        SendMessageW(reverse,BM_SETCHECK,invertPreviewWheel?BST_CHECKED:BST_UNCHECKED,0);
        HWND volume=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,L"COMBOBOX",L"",
            219,145,130,230,ID_PREVIEW_VOLUME);
        for(int i=0;i<=100;i+=5) {
            const auto label=std::to_wstring(i)+L" %";
            SendMessageW(volume,CB_ADDSTRING,0,(LPARAM)label.c_str());
        }
        SendMessageW(volume,CB_SETCURSEL,previewPlayer.volume.load()/5,0);
        HWND accel=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Accelerate wheel by rotation speed",219,201,425,24,ID_ACCEL);
        SendMessageW(accel,BM_SETCHECK,accelerateWheel?BST_CHECKED:BST_UNCHECKED,0);
        EnableWindow(wheel,!accelerateWheel);
        AddPrefControl(SS_LEFT,L"STATIC",L"Wheel timing (ms between notches)",219,232,425,22);
        int i=0;
        for(const auto& field:timingFields) {
            const int x=219+218*(i%2), y=257+29*(i/2);
            AddPrefControl(SS_LEFT,L"STATIC",field.label,x,y+2,135,22);
            HWND box=AddPrefControl(WS_BORDER|WS_TABSTOP|ES_NUMBER|ES_CENTER,L"EDIT",
                std::to_wstring(wheelTiming.*field.member).c_str(),x+137,y,61,23,ID_TIMING_FIRST+i);
            SendMessageW(box,EM_SETLIMITTEXT,4,0);
            ++i;
        }
        AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Apply timing",219,347,194,28,ID_TIMING_APPLY);
        AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Reset timing",437,347,198,28,ID_TIMING_RESET);
        AddPrefControl(SS_LEFT,L"STATIC",!selected && !previewEndpoint.empty()?
            L"Saved output disconnected or unavailable.":
            L"Shift + wheel or Shift + middle click: preview. Esc: stop.",219,384,430,24);
    } else if(page==6) {
        AddPrefControl(SS_LEFT,L"STATIC",L"Technical Preferences",218,20,420,24);
        HWND apiBox=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Enable local control API (experimental)",219,67,425,25,ID_CONTROL);
        SendMessageW(apiBox,BM_SETCHECK,controlEnabled?BST_CHECKED:BST_UNCHECKED,0);
        AddPrefControl(SS_LEFT,L"STATIC",L"Enable only on a trusted desktop.",237,98,408,24);
        AddPrefControl(SS_LEFT,L"STATIC",wheelHook && g_winampSubclassInstalled && playlistWindow?
            L"Winamp input routing available.":
            L"Warning: wheel routing or protection unavailable.",219,151,430,24);
        AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"Open Cache Folder",
            219,197,200,28,ID_PREF_OPEN_CACHE);
        AddPrefControl(SS_LEFT,L"STATIC",L"Energy profile",219,252,410,22);
        HWND profileBox=AddPrefControl(CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,
            L"COMBOBOX",L"",219,279,408,130,ID_ENERGY_PROFILE);
        for(auto text:{L"V3 - Original score",L"K1 - V3 with promotions (default)",
                       L"V4 - 75% correction + K1 (experimental)"})
            SendMessageW(profileBox,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
        SendMessageW(profileBox,CB_SETCURSEL,static_cast<int>(g_energyMode.load()),0);
        AddPrefControl(SS_LEFT,L"STATIC",
            L"One energy index covers V3, K1 and V4.\r\n"
            L"Enable Analyze energy and run Index Folder or Turbo\r\n"
            L"to complete older caches. V4 uses K1 until ready.",
            219,315,427,60);
    } else if(page==7) {
        AddPrefControl(SS_LEFT,L"STATIC",L"Early Cue-In",218,20,420,24);
        HWND early=AddPrefControl(BS_AUTOCHECKBOX|WS_TABSTOP,L"BUTTON",
            L"Enable Early Cue-In (DirectSound)",219,67,425,25,ID_PREF_EARLY_IN);
        SendMessageW(early,BM_SETCHECK,g_earlyInEnabled?BST_CHECKED:BST_UNCHECKED,0);
        AddPrefControl(SS_LEFT,L"STATIC",
            L"Applies SET IN, SWITCH and SEEK from stop before\r\n"
            L"buffering. Uses a normal seek when unavailable.",
            237,98,415,46);
        g_earlyInDiagnosticLabel=AddPrefControl(SS_LEFT,L"STATIC",L"",219,163,430,24);
        AddPrefControl(SS_LEFT,L"STATIC",L"Format",219,207,110,22);
        AddPrefControl(SS_LEFT,L"STATIC",L"Input module",337,207,155,22);
        AddPrefControl(SS_LEFT,L"STATIC",L"Status",496,207,151,22);
        for(size_t i=0;i<kCueDecoderCount;++i) {
            const int y=239+29*static_cast<int>(i);
            AddPrefControl(SS_LEFT,L"STATIC",g_cueDecoders[i].label,219,y,110,21);
            AddPrefControl(SS_LEFT,L"STATIC",g_cueDecoders[i].dll,337,y,155,21);
            AddPrefControl(SS_LEFT,L"STATIC",L"",496,y,151,21,
                ID_CUE_DECODER_FIRST+static_cast<int>(i));
        }
        UpdateEarlyInDiagnostic(true);
    } else {
        const std::wstring title=L"WaveCue " WAVECUE_VERSION_WTEXT;
        HWND titleControl=AddPrefControl(SS_LEFT,L"STATIC",title.c_str(),219,20,290,30);
        if(titleControl && g_bigFont)
            SendMessageW(titleControl,WM_SETFONT,reinterpret_cast<WPARAM>(g_bigFont),TRUE);
        const std::wstring build=WAVECUE_BUILD_NUMBER>0
            ? L"Build #"+std::to_wstring(WAVECUE_BUILD_NUMBER) : L"Local build";
        AddPrefControl(SS_RIGHT,L"STATIC",build.c_str(),512,26,140,21,ID_ABOUT_BUILD);
        AddPrefControl(SS_LEFT,L"STATIC",L"DJ tools for classic Winamp",
            219,59,425,22,ID_ABOUT_SUBTITLE);
        AddPrefControl(SS_LEFT,L"STATIC",
            L"Extending Winamp while preserving its original\r\n"
            L"simplicity and character.",219,87,425,43,ID_ABOUT_MOTTO);
        AddPrefControl(SS_LEFT|SS_NOPREFIX,L"STATIC",L"Concept, design & testing",219,143,425,21);
        AddPrefControl(SS_LEFT,L"STATIC",L"Porte-Noir",219,165,425,22,ID_ABOUT_CONCEPT);
        AddPrefControl(SS_LEFT,L"STATIC",L"AI-assisted development",219,195,425,21);
        AddPrefControl(SS_LEFT,L"STATIC",L"Poe — ChatGPT (OpenAI)",
            219,217,425,22,ID_ABOUT_DEVELOPMENT);
        AddPrefControl(SS_LEFT,L"STATIC",L"Energy analysis research",219,247,425,21);
        AddPrefControl(SS_LEFT,L"STATIC",L"WaveCue V3 · K1 · V4 — Porte-Noir, with Poe",
            219,269,425,22,ID_ABOUT_ENERGY);
        AddPrefControl(SS_LEFT,L"STATIC",L"Free and open-source software — GNU GPLv3",
            219,316,425,22,ID_ABOUT_LICENSE);
        AddPrefControl(SS_LEFT,L"STATIC",L"© 2026 Porte-Noir",
            219,340,425,22,ID_ABOUT_COPYRIGHT);
        AddPrefControl(BS_OWNERDRAW|WS_TABSTOP,L"BUTTON",L"GitHub — Source & Documentation",
            219,375,425,31,ID_ABOUT_SOURCE);
    }
    InvalidateRect(g_propertiesHwnd, nullptr, TRUE);
}

LRESULT CALLBACK PropertiesWndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        if (id == ID_PROPERTIES_CLOSE) { SendMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
        if(id==ID_ABOUT_SOURCE && HIWORD(wparam)==BN_CLICKED) {
            constexpr const wchar_t* url=L"https://github.com/Porte-Noir/Winamp-WaveCue";
            if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",url,nullptr,nullptr,SW_SHOWNORMAL))<=32)
                MessageBoxW(hwnd,url,L"WaveCue — GitHub",MB_OK|MB_ICONINFORMATION);
            return 0;
        }
        if(id==ID_EARLY_PAGE) {ShowPropertiesPage(7);return 0;}
        if(id==ID_TECH_PAGE) {ShowPropertiesPage(6);return 0;}
        if(id==ID_PREF_TURBO_INDEX && HIWORD(wparam)==BN_CLICKED){TurboOpen();return 0;}
        if(id==ID_ENERGY_PROFILE && HIWORD(wparam)==CBN_SELCHANGE){
            HWND box=reinterpret_cast<HWND>(lparam);
            const auto index=SendMessageW(box,CB_GETCURSEL,0,0);
            if(index<0 || index>2 || index==static_cast<int>(g_energyMode.load()))return 0;
            const bool busy=g_indexRunning.load() || g_turboActive.load() || wlJob || spSortJob || spDuplicateReview;
            if(busy || !WritePrivateProfileStringW(L"Energy",L"Profile",std::to_wstring(index).c_str(),
                                                    (g_dataDir+L"\\preview.ini").c_str())){
                SendMessageW(box,CB_SETCURSEL,static_cast<int>(g_energyMode.load()),0);
                MessageBoxW(hwnd,busy?L"Wait for indexing, searching or sorting to finish.":L"Could not save the profile.",
                            L"WaveCue - Energy",MB_OK|MB_ICONINFORMATION);
                return 0;
            }
            g_energyMode=static_cast<EnergyMode>(index);
            ++g_energyRevision;
            for(auto* list:{&spRows,&spUndo})for(auto& row:*list){
                if(row.type || row.path.empty())continue;
                FileStamp stamp{};
                if(ReadFileStamp(row.path,stamp))
                    ReadEnergy(Task{row.path,stamp},row.rawEnergy,&row.promotion);
                else {row.rawEnergy.reset();row.promotion=0;}
            }
            SpRender();
            wlCatalogReady=false;
            if(wlWindow && IsWindow(wlWindow))WlRebuild();
            if(g_hwnd)InvalidateRect(g_hwnd,nullptr,FALSE);
            return 0;
        }
        if(id==ID_PREF_OPEN_CACHE && HIWORD(wparam)==BN_CLICKED) {
            if(g_cacheDir.empty() || reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",
                g_cacheDir.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32) {
                MessageBoxW(hwnd,L"Could not open the WaveCue cache folder.",
                    L"WaveCue - Technical",MB_OK|MB_ICONWARNING);
            }
            return 0;
        }
        if((id==ID_TIMING_APPLY || id==ID_TIMING_RESET) && HIWORD(wparam)==BN_CLICKED) {
            wavecue::WheelTiming next;
            if(id==ID_TIMING_APPLY) {
                int i=0;
                for(const auto& field:timingFields)
                    next.*field.member=int(GetDlgItemInt(hwnd,ID_TIMING_FIRST+i++,nullptr,FALSE));
                if(!next.valid(mouseRampMs)) {
                    const auto note=L"Fast < Medium from <= Medium to < Fine < "+
                        std::to_wstring(mouseRampMs)+L" ms.\nLaunch pause: 1 to "+
                        std::to_wstring(mouseRampMs)+L" ms. Seek delay: 10 to 2000 ms.";
                    MessageBoxW(hwnd,note.c_str(),L"Check wheel timing",MB_OK|MB_ICONWARNING);
                    return 0;
                }
            }
            const auto file=g_dataDir+L"\\preview.ini";
            int i=0;
            for(const auto& field:timingFields) {
                const int value=next.*field.member;
                if(!WritePrivateProfileStringW(L"Navigation",field.key,std::to_wstring(value).c_str(),file.c_str())) {
                    MessageBoxW(hwnd,L"Could not save all timing values.",L"Audio Preview",MB_OK|MB_ICONWARNING);
                    return 0;
                }
                SetDlgItemInt(hwnd,ID_TIMING_FIRST+i++,value,FALSE);
            }
            wheelTiming=next;
            navigation.direction=0;
            return 0;
        }
        if((id==ID_ACCEL || id==ID_CONTROL || id==ID_PROTECT_VOLUME || id==ID_BLOCK_DOUBLE_CLICK ||
            id==ID_BLOCK_ARROW_SEEK || id==ID_NAV_OUTSIDE_WAVE) && HIWORD(wparam)==BN_CLICKED) {
            const bool checked=SendMessageW(reinterpret_cast<HWND>(lparam),BM_GETCHECK,0,0)==BST_CHECKED;
            if(id==ID_BLOCK_DOUBLE_CLICK) blockPlaylistDoubleClick=checked;
            else if(id==ID_BLOCK_ARROW_SEEK) blockArrowSeek=checked;
            else if(id==ID_PROTECT_VOLUME) protectWheelVolume=checked;
            else if(id==ID_NAV_OUTSIDE_WAVE) {
                navigateOutsideWaveCue=checked;
                navigation.direction=0;
                wheelRemainder=0;
            }
            else if(id==ID_CONTROL) controlEnabled=checked;
            else { accelerateWheel=checked; navigation.direction=0; EnableWindow(GetDlgItem(hwnd,ID_WHEEL_STEP),!checked); }
            SavePreview();
            return 0;
        }
        if(id==ID_WHEEL_INVERT && HIWORD(wparam)==BN_CLICKED) {
            invertPreviewWheel=SendMessageW(reinterpret_cast<HWND>(lparam),BM_GETCHECK,0,0)==BST_CHECKED;
            wheelRemainder=0;
            SavePreview();
            return 0;
        }
        if(id==ID_PREVIEW_PAGE) {ShowPropertiesPage(5);return 0;}
        if((id==ID_PREVIEW_DEVICE || id==ID_PREVIEW_VOLUME || id==ID_WHEEL_STEP) && HIWORD(wparam)==CBN_SELCHANGE) {
            HWND combo=reinterpret_cast<HWND>(lparam);
            const LRESULT idx=SendMessageW(combo,CB_GETCURSEL,0,0);
            if(idx<0) return 0;
            if(id==ID_WHEEL_STEP) wheelIndex=std::clamp<int>(int(idx),0,wheelLast);
            else if(id==ID_PREVIEW_VOLUME) previewPlayer.volume=std::clamp<int>(int(idx)*5,0,100);
            else {
                StopPreview();
                const auto key=SendMessageW(combo,CB_GETITEMDATA,idx,0);
                previewEndpoint=idx>0 && key>=0 && size_t(key)<previewDevices.size()?
                    previewDevices[size_t(key)].id:std::wstring{};
                g_status=previewEndpoint.empty()?L"PREVIEW : desactive.":L"PREVIEW : sortie enregistree.";
            }
            SavePreview();InvalidateRect(g_hwnd,nullptr,FALSE);return 0;
        }
        if (id == ID_PREF_GENERAL) { ShowPropertiesPage(0); return 0; }
        if (id == ID_PREF_ANALYSIS) { ShowPropertiesPage(1); return 0; }
        if (id == ID_PREF_ABOUT) { ShowPropertiesPage(3); return 0; }
        if (id == ID_PREF_PLANNER) { ShowPropertiesPage(2); return 0; }
        if (id == ID_PREF_LIBRARY) { ShowPropertiesPage(4); return 0; }
        if (id == ID_PREF_LIBRARY_OPEN) { ShowWaveLibrary(); return 0; }
        if (id == ID_PREF_INDEX_BROWSE) { WlIndexBrowsePref(); return 0; }
        if (id == ID_PREF_INDEX_MENU) { WlIndexMenuPref(); return 0; }
        if (id == ID_PREF_INDEX_CLEAR) { WlIndexClearPref(); return 0; }
        if (id == ID_PREF_INDEX_START) { WlIndexStart(); return 0; }
        if (id == ID_PREF_INDEX_CANCEL) { WlIndexCancel(); return 0; }
        if (id == ID_PREF_PLANNER_OPEN) { ShowSetPlanner(); return 0; }
        if (id == ID_PREF_BATCH) { StartBatch(); return 0; }
        if (id == ID_PREF_BATCH_CANCEL) { CancelBatch(); return 0; }
        if ((id == ID_PREF_ENERGY || id == ID_PREF_SHOW_BPM || id == ID_PREF_SHOW_KEY ||
             id == ID_PREF_RMS_GAIN) && HIWORD(wparam) == BN_CLICKED) {
            const bool checked = SendMessageW(reinterpret_cast<HWND>(lparam),
                BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (id == ID_PREF_SHOW_BPM) {
                g_showBpm = checked;
                g_analyzeBpm = checked;
            }
            if (id == ID_PREF_SHOW_KEY) {
                g_showKey = checked;
                g_analyzeKey = checked;
            }
            if(id==ID_PREF_ENERGY)g_energyEnabled=checked;
            if (id == ID_PREF_RMS_GAIN) g_normalizeRms = checked;
            SaveAnalysisPreferences();
            if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == ID_PREF_EARLY_IN && HIWORD(wparam) == BN_CLICKED) {
            g_earlyInEnabled = SendMessageW(reinterpret_cast<HWND>(lparam),
                BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cueHookAuto.store(g_masterAuto && g_earlyInEnabled);
            if (!g_earlyInEnabled) {
                g_earlyRequest.store(0);
                g_earlyExpectedFlush.store(-1);
                SetCueGate();
            }
            SaveEarlyInPreference();
            UpdateCueGateStatus();
            UpdateEarlyInDiagnostic(true);
            return 0;
        }
        if (id == ID_PREF_AUTO && HIWORD(wparam) == BN_CLICKED) {
            g_autoAnalyzeSelection =
                SendMessageW(reinterpret_cast<HWND>(lparam), BM_GETCHECK, 0, 0) == BST_CHECKED;
            SaveAutoAnalyzePreference();
            if (g_autoAnalyzeSelection) {
                if (!g_selectedPath.empty() && !g_wave) RequestLoad();
                if (!g_playingPath.empty() && !g_playingWave) RequestPlayingLoad();
            }
            return 0;
        }
        break;
    }
    case WM_DRAWITEM: {
        auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
        if (!item || item->CtlType != ODT_BUTTON) break;
        const bool selected = item->CtlID == static_cast<UINT>(
            g_propertiesPage == 0 ? ID_PREF_GENERAL :
            g_propertiesPage == 1 ? ID_PREF_ANALYSIS :
            g_propertiesPage == 2 ? ID_PREF_PLANNER :
            g_propertiesPage == 4 ? ID_PREF_LIBRARY : g_propertiesPage==5 ? ID_PREVIEW_PAGE :
            g_propertiesPage==6 ? ID_TECH_PAGE : g_propertiesPage==7 ? ID_EARLY_PAGE : ID_PREF_ABOUT);
        const bool nav = item->CtlID == ID_PREF_GENERAL ||
            item->CtlID == ID_PREF_ANALYSIS || item->CtlID == ID_PREF_PLANNER ||
             item->CtlID == ID_PREF_LIBRARY || item->CtlID == ID_PREVIEW_PAGE || item->CtlID == ID_TECH_PAGE ||
            item->CtlID == ID_EARLY_PAGE || item->CtlID == ID_PREF_ABOUT;
        const bool pressed = (item->itemState & ODS_SELECTED) != 0;
        HBRUSH background = CreateSolidBrush(
            pressed ? RGB(53, 76, 53) : selected && nav ? RGB(53, 76, 53) :
            RGB(53, 51, 68));
        FillRect(item->hDC, &item->rcItem, background);
        DeleteObject(background);
        RECT edgeRect = item->rcItem;
        HPEN light = CreatePen(PS_SOLID, 1, pressed ? RGB(20, 22, 30) : RGB(123, 119, 142));
        HPEN dark = CreatePen(PS_SOLID, 1, pressed ? RGB(122, 129, 112) : RGB(16, 17, 25));
        HGDIOBJ previousPen = SelectObject(item->hDC, light);
        MoveToEx(item->hDC, edgeRect.left, edgeRect.bottom - 1, nullptr);
        LineTo(item->hDC, edgeRect.left, edgeRect.top);
        LineTo(item->hDC, edgeRect.right - 1, edgeRect.top);
        SelectObject(item->hDC, dark);
        LineTo(item->hDC, edgeRect.right - 1, edgeRect.bottom - 1);
        LineTo(item->hDC, edgeRect.left, edgeRect.bottom - 1);
        SelectObject(item->hDC, previousPen);
        DeleteObject(light);
        DeleteObject(dark);
        wchar_t label[128]{};
        GetWindowTextW(item->hwndItem, label, 128);
        SetTextColor(item->hDC, selected && nav ? RGB(124, 225, 66) : RGB(221, 224, 229));
        SetBkMode(item->hDC, TRANSPARENT);
        HGDIOBJ old = g_font ? SelectObject(item->hDC, g_font) : nullptr;
        RECT r = item->rcItem;
        DrawTextW(item->hDC, label, -1, &r,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (old) SelectObject(item->hDC, old);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        COLORREF color=RGB(0,255,0);
        if(message==WM_CTLCOLORSTATIC && g_propertiesPage==3) {
            const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
            if(id==ID_ABOUT_SUBTITLE) color=SECTION_YELLOW;
            else if(id==ID_ABOUT_BUILD || id==ID_ABOUT_LICENSE || id==ID_ABOUT_COPYRIGHT)
                color=RGB(185,185,202);
            else if(id>=ID_ABOUT_MOTTO && id<=ID_ABOUT_ENERGY) color=TEXT;
        }
        SetTextColor(dc,color);
        SetBkColor(dc, RGB(47, 47, 64));
        return reinterpret_cast<LRESULT>(g_propertiesBrush);
    }
    case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        HDC dc = reinterpret_cast<HDC>(wparam);
        FillRect(dc, &rect, g_propertiesBrush);
        RECT sidebar{11, 11, 191, rect.bottom - 13};
        RECT content{203, 11, rect.right - 12, rect.bottom - 13};
        HBRUSH dark = CreateSolidBrush(RGB(27, 27, 39));
        HBRUSH mid = CreateSolidBrush(RGB(47, 47, 64));
        FillRect(dc, &sidebar, dark);
        FillRect(dc, &content, mid);
        DeleteObject(dark);
        DeleteObject(mid);
        HBRUSH border = CreateSolidBrush(RGB(118, 118, 145));
        FrameRect(dc, &sidebar, border);
        FrameRect(dc, &content, border);
        DeleteObject(border);
        return 1;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_propertyPageControls.clear();
        g_batchProgressLabel = nullptr;
        g_indexProgressLabel = nullptr;
        g_analysisMetricsLabel = nullptr;
        g_earlyInDiagnosticLabel = nullptr;
        if (g_propertiesHwnd == hwnd) g_propertiesHwnd = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void ShowPropertiesWindow() {
    if (g_propertiesHwnd && IsWindow(g_propertiesHwnd)) {
        ShowWindow(g_propertiesHwnd, SW_RESTORE);
        SetForegroundWindow(g_propertiesHwnd);
        return;
    }
    const wchar_t* className = L"WinampWaveCueProperties1";
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = PropertiesWndProc;
    cls.hInstance = g_plugin.hDllInstance;
    cls.lpszClassName = className;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    RECT owner{};
    if (g_hwnd) GetWindowRect(g_hwnd, &owner);
    if (!g_propertiesBrush) g_propertiesBrush = CreateSolidBrush(RGB(47, 47, 64));
    // Keep a common footer below the tallest page (418 px).
    constexpr DWORD style=WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0,0,680,480};
    if(!AdjustWindowRectEx(&bounds,style,FALSE,WS_EX_TOOLWINDOW)) return;
    HWND dialog = CreateWindowExW(WS_EX_TOOLWINDOW, className,
        L"WaveCue Preferences", style,
        owner.left + 90, owner.top + 90, bounds.right-bounds.left, bounds.bottom-bounds.top,
        g_hwnd, nullptr,
        g_plugin.hDllInstance, nullptr);
    if (!dialog) return;
    g_propertiesHwnd = dialog;
    const struct { const wchar_t* title; int id; } tabs[] = {
        {L"Set Planner", ID_PREF_PLANNER},
        {L"Wave Catalogue", ID_PREF_LIBRARY},
        {L"General Preferences", ID_PREF_GENERAL},
        {L"Analysis", ID_PREF_ANALYSIS},
        {L"Audio Preview", ID_PREVIEW_PAGE},
        {L"Early Cue-In", ID_EARLY_PAGE},
        {L"Technical", ID_TECH_PAGE},
        {L"About WaveCue", ID_PREF_ABOUT}
    };
    for (const auto& tab : tabs) {
        const int i=static_cast<int>(&tab-tabs);
        HWND button = CreateWindowExW(0, L"BUTTON", tab.title,
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            17, 39 + i * 35 + (i>=2?14:0), 168, 29, dialog,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(tab.id)),
            g_plugin.hDllInstance, nullptr);
        if (button && g_font)
            SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
    // Like the tabs, this button survives page changes.
    RECT client{};
    GetClientRect(dialog,&client);
    HWND closeButton=CreateWindowExW(0,L"BUTTON",L"Close",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        client.right-128,client.bottom-54,100,29,dialog,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PROPERTIES_CLOSE)),
        g_plugin.hDllInstance,nullptr);
    if(closeButton && g_font)
        SendMessageW(closeButton,WM_SETFONT,reinterpret_cast<WPARAM>(g_font),TRUE);
    ShowPropertiesPage(g_propertiesPage);
    ShowWindow(dialog, SW_SHOW);
    UpdateWindow(dialog);
}

void ShowPropertiesMenu(HWND hwnd, POINT pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, ID_PROPERTIES_MENU, L"Proprietes...");
    SetForegroundWindow(hwnd);
    const UINT chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                       pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (chosen == ID_PROPERTIES_MENU) ShowPropertiesWindow();
}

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
    case WM_ACTIVATE:
    case WM_ACTIVATEAPP:
        if(message==WM_ACTIVATEAPP && !wparam) UpdateMouseRouting(false);
        PostMessageW(hwnd,WM_WAVE_INPUT_UPDATE,0,0);
        break;
    case WM_WAVE_INPUT_UPDATE:
        UpdateMouseRouting(NavigationForeground());
        return 0;
    case WM_WAVE_PROBE_END:
        if((wparam & MK_SHIFT) && NavigationForeground()) KeepProbePlaying();
        else EndProbe();
        return 0;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONDBLCLK:
    case WM_WAVE_PROBE: {
        if(!NavigationForeground()) return 0;
        if(message!=WM_WAVE_PROBE) {
            POINT screen{GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
            ClientToScreen(hwnd,&screen);
            if(!NavigationMouseAt(screen)) return 0;
        }
        const bool keep=(wparam & MK_SHIFT)!=0;
        // A short Shift-click can be fully released before this message runs.
        if(message==WM_WAVE_PROBE && lparam && !routedMiddleDown && !keep) return 0;
        if(g_mode!=ModeNone || g_dragging || g_delayDragging || GetCapture()) return 0;
        SelectPlaylistItem();
        if(!g_wave || !CursorVisible()) return 0;
        if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint)) {
            g_status=L"PREVIEW : choisissez un titre local et une sortie casque.";
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        SetCapture(hwnd);
        if(GetCapture()!=hwnd) return 0;
        if(!probePreview.begin(navigation,GetTickCount(),cursorTimeout)) {
            ReleaseCapture();
            return 0;
        }
        ClearMarker();
        g_mode=ModePreview;
        previewPlayer.start(g_selectedPath,previewEndpoint,probePreview.anchor);
        if(keep) KeepProbePlaying();
        g_status=L"PREVIEW";
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }
    case WM_MBUTTONUP:
        if(probePreview.active() && (wparam & MK_SHIFT) && NavigationForeground()) {
            KeepProbePlaying();
            return 0;
        }
        [[fallthrough]];
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if(probePreview.active()) {
            EndProbe();
            return 0;
        }
        break;
    case WM_WAVE_HOVER_WHEEL:
    case WM_MOUSEWHEEL: {
        if(!NavigationForeground() || g_dragging || g_delayDragging || probePreview.active()) return 0;
        if(message==WM_MOUSEWHEEL &&
           !NavigationMouseAt(POINT{GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)})) return 0;
        const DWORD wheelTime=message==WM_WAVE_HOVER_WHEEL?
            static_cast<DWORD>(lparam):GetTickCount();
        SelectPlaylistItem();
        if(g_mode!=ModePreview && g_mode!=ModeNone) return 0;
        const bool shifted=(wparam & MK_SHIFT)!=0;
        if(!g_wave && !shifted) return 0;
        wheelRemainder+=GET_WHEEL_DELTA_WPARAM(wparam);
        const int steps=(invertPreviewWheel?-1:1)*(wheelRemainder/WHEEL_DELTA);
        wheelRemainder%=WHEEL_DELTA;
        if(!steps) return 0;
        const bool startPreview=shifted && g_mode==ModeNone;
        if(startPreview) {
            if(!wavecue::preview::can_open(g_selectedPath,previewEndpoint)) {
                g_status=L"PREVIEW : choisissez un titre local et une sortie casque.";
                InvalidateRect(hwnd,nullptr,FALSE);
                return 0;
            }
            ClearMarker();
            g_mode=ModePreview;
            if(!g_wave) {
                // Audition immediately while the selected waveform is being built.
                previewPlayer.start(g_selectedPath,previewEndpoint,0);
                if(!SelectedLoading()) RequestLoad();
                InvalidateRect(hwnd,nullptr,FALSE);
                return 0;
            }
        }
        if(!NavigateSelected(steps,false,wheelTime) && startPreview) StopPreview();
        return 0;
    }
    case WM_TIMER:
        if(wparam==previewDisplayTimer) {
            if(previewDisplayActive) PollPreview(hwnd);
            return 0;
        }
        if(wparam==loopTimer) {
            KillTimer(hwnd,loopTimer);
            PollWinamp();
            return 0;
        }
        if(wparam==wheelTimer) {
            if(wheelTarget<0 || GetTickCount()-lastWheelTick<pendingSeekDelay) return 0;
            SelectPlaylistItem();
            if(wheelTarget<0) return 0;
            const auto target=wheelTarget;
            KillTimer(hwnd,wheelTimer);
            wheelTarget=-1;
            previewFromNav=false;
            if(g_mode==ModePreview && g_wave && !g_selectedPath.empty()) {
                previewPlayer.start(g_selectedPath,previewEndpoint,target);
                g_status=L"PREVIEW";
            }
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        if (wparam == TIMER_PLAYLIST_TOTAL) {
            TickPlaylistClock(hwnd);
            return 0;
        }
        if (wparam == TIMER_POLL) {
            UpdateMouseRouting(NavigationForeground());
            const std::wstring selectedBefore = g_selectedPath;
            const auto oldPlayhead = g_playheadMs;
            if(!IsWindow(playlistWindow))
                playlistWindow=reinterpret_cast<HWND>(SendMessageW(g_winamp,WM_WA_IPC,1,260));
            SelectPlaylistItem();
            PollWinamp();
            UpdateCueGateStatus();
            if(!previewDisplayActive) PollPreview(hwnd);
            if(navigation.position>=0 && !CursorVisible()) {
                navigation={};
                InvalidateRect(hwnd,nullptr,FALSE);
            }
            RefreshToolButtons();
            if (selectedBefore == g_selectedPath &&
                (oldPlayhead != g_playheadMs || SelectedLoading()))
                InvalidateRect(hwnd, &g_plot, FALSE);
            if (oldPlayhead != g_playheadMs)
                InvalidateRect(hwnd, &g_playingPlot, FALSE);
            return 0;
        }
        break;
    case WM_WAVE_RESULT:
        AcceptWorkerResult();
        WlIndexStatus();
        return 0;
    case WM_LBUTTONDOWN: {
        if(probePreview.active()) return 0;
        POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        if (pt.x >= 22 && pt.x < 142 && pt.y >= 5 && pt.y < 39) {
            if(IsWindow(g_propertiesHwnd)) SendMessageW(g_propertiesHwnd,WM_CLOSE,0,0);
            else ShowPropertiesWindow();
            return 0;
        }
        SetFocus(hwnd);
        int button = ButtonUnder(pt);
        if (button) ActivateButton(button,(wparam & MK_SHIFT)!=0);
        else if (ClickBpmBadge(pt)) return 0;
        else if (g_mode == ModeSeek && PtInRect(&g_playingPlot, pt) &&
                 g_playingWave && g_playingWave->duration_ms > 0) {
            const int width = std::max(1L, g_playingPlot.right - g_playingPlot.left - 20L);
            const int relX = std::clamp<int>(pt.x - g_playingPlot.left - 10, 0, width);
            const int64_t ms = static_cast<int64_t>(relX) *
                static_cast<int64_t>(g_playingWave->duration_ms) / width;
            g_mode = ModeNone;
            SeekPlayingTrack(ms);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        else if (InDelaySlider(pt)) {
            g_delayDragging = true;
            SetCapture(hwnd);
            SetDelayFromX(pt.x);
        } else ClickPlot(pt);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        if (g_delayDragging) {
            SetDelayFromX(pt.x);
            g_delayDragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            SaveStreamDelay();
            return 0;
        }
        if (g_dragging) {
            if (GetCapture() == hwnd) ReleaseCapture();
            g_dragging = false;
            if (g_moved) {
                if (MoveMarker(MsAt(pt.x))) {
                    CommitCues();
                    g_status = L"Repere deplace et sauvegarde.";
                } else {
                    g_cues = LoadCues(g_selectedPath);
                    g_status = L"Limites IN/OUT incompatibles.";
                }
            } else if (g_marker != MarkerNone) {
                // Selecting an existing marker must never seek implicitly.
                g_status = L"Repere selectionne. Activez SEEK pour deplacer la lecture.";
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        if (g_delayDragging && (wparam & MK_LBUTTON)) {
            SetDelayFromX(pt.x);
            return 0;
        }
        int hover = ButtonUnder(pt);
        if (hover != g_hover) {
            g_hover = hover;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (g_dragging && (wparam & MK_LBUTTON)) {
            if (abs(pt.x - g_down.x) > 3) g_moved = true;
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            holds.leave(g_playingPath);
            loopRun.hold=false;
            ResetWheel();
            if(g_mode==ModePreview) {StopPreview();g_status=L"PREVIEW : arrete.";}
            g_mode = ModeNone;
            ClearMarker();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wparam == VK_DELETE) {
            if(probePreview.active()) return 0;
            if(g_mode==ModePreview) {
                if(!(lparam & (1L<<30))) ActivateButton(BUTTON_DELETE);
                return 0;
            }
            ResetWheel();
            if (g_marker != MarkerNone) RemoveMarker();
            else {
                g_mode = ModeDelete;
                g_status = L"Mode suppression : cliquez sur un repere, sans seek.";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        UpdateMouseRouting(false);
        holds.leave(g_playingPath);
        loopRun.hold=false;
        StopPreview();
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_DESTROY:
        UpdateMouseRouting(false);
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
    UpdateMouseRouting(false);
    if(wheelHook) { UnhookWindowsHookEx(wheelHook); wheelHook=nullptr; }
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
