#ifndef WAVECUE_VERSION_H
#define WAVECUE_VERSION_H

// Single source for the version displayed in About and the DLL resource.
#define WAVECUE_VERSION_TEXT "1.0.0-rc4-test\0"
#define WAVECUE_WIDEN_IMPL(s) L##s
#define WAVECUE_WIDEN(s) WAVECUE_WIDEN_IMPL(s)
#define WAVECUE_VERSION_WTEXT WAVECUE_WIDEN(WAVECUE_VERSION_TEXT)

// GitHub Actions provides the workflow run number. Local builds use zero.
#ifndef WAVECUE_BUILD_NUMBER
#define WAVECUE_BUILD_NUMBER 0
#endif
#endif
