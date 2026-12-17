#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include <cwctype>

namespace wavecue {

struct Cues {
    int64_t start_ms = -1;
    int64_t end_ms = -1;
    bool auto_apply = false; // independent Auto IN/OUT setting for this audio file
    std::vector<int64_t> marks;
};

// Stable, case-insensitive hash of Windows paths (UTF-16 code units).
inline uint64_t path_hash(const std::wstring& path) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (wchar_t original : path) {
        uint32_t c = static_cast<uint32_t>(std::towlower(original));
        // On Windows wchar_t contains a single UTF-16 code unit.
        h ^= (c & 0xFFFFu);
        h *= UINT64_C(1099511628211);
    }
    return h;
}

inline bool valid_range(const Cues& cues, int64_t duration_ms) {
    return cues.start_ms >= -1 && cues.end_ms >= -1 &&
        (cues.start_ms < 0 || cues.start_ms <= duration_ms) &&
        (cues.end_ms < 0 || cues.end_ms <= duration_ms) &&
        (cues.start_ms < 0 || cues.end_ms < 0 || cues.start_ms < cues.end_ms);
}

inline bool set_start(Cues& cues, int64_t ms, int64_t duration_ms) {
    if (ms < 0 || ms > duration_ms || (cues.end_ms >= 0 && ms >= cues.end_ms)) return false;
    cues.start_ms = ms;
    return true;
}

inline bool set_end(Cues& cues, int64_t ms, int64_t duration_ms) {
    if (ms < 0 || ms > duration_ms || (cues.start_ms >= 0 && ms <= cues.start_ms)) return false;
    cues.end_ms = ms;
    return true;
}

inline bool add_mark(Cues& cues, int64_t ms, int64_t duration_ms) {
    if (ms < 0 || ms > duration_ms) return false;
    auto it = std::lower_bound(cues.marks.begin(), cues.marks.end(), ms);
    if (it != cues.marks.end() && (*it - ms) < 20) return false;
    if (it != cues.marks.begin() && (ms - *(it - 1)) < 20) return false;
    cues.marks.insert(it, ms);
    return true;
}

inline void tidy(Cues& cues) {
    std::sort(cues.marks.begin(), cues.marks.end());
    cues.marks.erase(std::unique(cues.marks.begin(), cues.marks.end()), cues.marks.end());
}

inline int64_t clamp_ms(int64_t ms, int64_t duration_ms) {
    return std::clamp<int64_t>(ms, 0, std::max<int64_t>(0, duration_ms));
}

// Waveform ownership: selection changes may cancel only Selected jobs.
// A shared selection waits for the independent Playing job.
enum class WaveQueue { None, Selected, Playing };

inline WaveQueue next_wave_queue(bool selected_pending, bool playing_pending) {
    if (playing_pending) return WaveQueue::Playing;
    return selected_pending ? WaveQueue::Selected : WaveQueue::None;
}

inline WaveQueue selected_wave_owner(bool same_path, bool playing_loading) {
    return same_path && playing_loading ? WaveQueue::Playing : WaveQueue::Selected;
}

// A manual playlist estimate models one sequential pass from the start.
// OUT is an audible-position trigger, not the end of the outgoing fade.
struct PlaylistTiming {
    int64_t full_ms = 0;     // duration after an active, valid IN
    int64_t played_ms = 0;   // duration up to an active, valid OUT (or EOF)
};

inline PlaylistTiming playlist_timing(int64_t duration, const Cues& cues, bool master_auto) {
    if (duration <= 0) return {};
    const bool apply = master_auto && cues.auto_apply && valid_range(cues, duration);
    const int64_t start = apply && cues.start_ms >= 0 ? cues.start_ms : 0;
    const int64_t end = apply && cues.end_ms >= 0 ? cues.end_ms : duration;
    return {duration - start, end - start};
}

struct PlaylistFades {
    int64_t natural_ms = 0;
    int64_t stop_ms = 0;
};

// Estimate scheduled transitions using the configured end-of-song fade.
// The user's rendered mix confirms that it can exceed the nominal buffer.
// Only the residual stop fade after an OUT on the final track is bounded
// by the buffer. Actual live output timing can vary with the decoder.
inline PlaylistFades playlist_fades(int64_t natural_ms, int64_t stop_ms, int64_t buffer_ms) {
    return {std::max<int64_t>(0, natural_ms),
            std::max<int64_t>(0, std::min(stop_ms, buffer_ms))};
}

inline int64_t playlist_total_ms(const std::vector<PlaylistTiming>& tracks,
                                int64_t natural_fade_ms, int64_t stop_fade_ms) {
    int64_t total = 0;
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& t = tracks[i];
        if (t.full_ms <= 0) continue; // unknown duration: no invented overlap
        int64_t contribution = t.played_ms;
        if (i + 1 < tracks.size()) {
            const auto& next = tracks[i + 1];
            const int64_t overlap = std::max<int64_t>(0, std::min(
                {natural_fade_ms, t.full_ms, next.played_ms}));
            // The first of natural crossfade and OUT wins. Never subtract a
            // second fade from a cue that already triggers the next track.
            contribution = std::min(contribution, t.full_ms - overlap);
        } else {
            // With no successor, any buffered stop fade may still be heard.
            contribution += std::max<int64_t>(0, std::min(
                stop_fade_ms, t.full_ms - t.played_ms));
        }
        total += contribution;
    }
    return total;
}

} // namespace wavecue
