#pragma once
// Win32 scalar message ABI, also usable by a 64-bit controller.
namespace wavecue::control {
inline constexpr wchar_t message[]=L"Porte-Noir.WaveCue.Control.v1";
inline constexpr wchar_t windowClass[]=L"WinampWaveCueWindow1";
enum Command : unsigned {
    Version=1, SelectedRow=2, PlayingRow=3, PlaylistSize=4, CursorMs=5,
    Navigate=10, SetIn=11, SetOut=12, CancelCursor=13,
    PreviewStart=14, PreviewStop=15, PreviewVolume=16,
    Previous=20, Play=21, PauseToggle=22, Stop=23, Next=24,
    LoopIn=30, LoopOut=31, ToggleLoopHold=32, ToggleAutoLoop=33
};
}
