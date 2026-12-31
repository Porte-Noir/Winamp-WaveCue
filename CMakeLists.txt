cmake_minimum_required(VERSION 3.20)
project(WinampWaveCue LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "Le plugin se compile uniquement sous Windows.")
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Winamp 5.x classique necessite une DLL 32 bits. Configurez -A Win32.")
endif()

# Include the MSVC runtime statically; useful for legacy Winamp installations.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
# libKeyFinder is GPL-3.0-or-later; FFTW3 is GPL-2.0-or-later.
# Both are statically linked in the experimental DLL.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/libkeyfinder)
# BTrack GPLv3, pinned and fetched by the Windows CI. FFTW is reused from
# libKeyFinder, while libsamplerate is statically linked for the 32-bit target.
add_library(wavecue_btrack STATIC
  third_party/BTrack/src/BTrack.cpp
  third_party/BTrack/src/OnsetDetectionFunction.cpp)
target_include_directories(wavecue_btrack PUBLIC
  third_party/BTrack/src ${FFTW3_INCLUDE_DIR}
  ${LIBSAMPLERATE_INCLUDE_DIR})
# BTrack.h conditionally adds FFTW pointers to its class layout.
# Consumers must see the same definition to avoid heap corruption.
target_compile_definitions(wavecue_btrack PUBLIC USE_FFTW PRIVATE _USE_MATH_DEFINES)
target_link_libraries(wavecue_btrack PUBLIC
  ${FFTW3_LIBRARY} ${LIBSAMPLERATE_LIBRARY})
# SQLite amalgamation, pinned and checksum-checked by the Windows workflow.
add_library(wavecue_sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(wavecue_sqlite PUBLIC third_party/sqlite)
target_compile_definitions(wavecue_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION=1
  WINVER=0x0601 _WIN32_WINNT=0x0601)
enable_language(RC)
add_library(gen_wavecue SHARED src/gen_wavecue.cpp src/wavecue_version.rc)
target_compile_features(gen_wavecue PRIVATE cxx_std_17)
# Match the public Actions build number; a non-CI build is labelled local.
set(WAVECUE_BUILD_NUMBER 0)
if("$ENV{GITHUB_RUN_NUMBER}" MATCHES "^[1-9][0-9]*$")
  set(WAVECUE_BUILD_NUMBER "$ENV{GITHUB_RUN_NUMBER}")
endif()
target_compile_definitions(gen_wavecue PRIVATE WAVECUE_BUILD_NUMBER=${WAVECUE_BUILD_NUMBER})
target_compile_definitions(gen_wavecue PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0601 _WIN32_WINNT=0x0601)
target_link_libraries(gen_wavecue PRIVATE mfplat mfreadwrite mfuuid ole32 shell32 gdi32 user32 comctl32 keyfinder wavecue_btrack wavecue_sqlite)
if(MSVC)
  target_compile_options(gen_wavecue PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/EHsc;/utf-8>")
endif()
set_target_properties(gen_wavecue PROPERTIES PREFIX "" OUTPUT_NAME "gen_wavecue")

# Export the undecorated name required by the classic Winamp SDK.
if(MSVC)
  target_link_options(gen_wavecue PRIVATE "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/gen_wavecue.def")
endif()

# Standalone core tests; third-party test suites stay disabled.
enable_testing()
add_executable(wavecue_core_tests tests/test_core.cpp)
target_compile_features(wavecue_core_tests PRIVATE cxx_std_17)
add_test(NAME wavecue_core COMMAND wavecue_core_tests)

add_executable(wavecue_preview_tests tests/preview_windows.cpp)
target_compile_features(wavecue_preview_tests PRIVATE cxx_std_17)
target_compile_definitions(wavecue_preview_tests PRIVATE UNICODE _UNICODE WINVER=0x0601 _WIN32_WINNT=0x0601)
target_link_libraries(wavecue_preview_tests PRIVATE mfplat mfreadwrite mfuuid ole32 uuid)
target_link_libraries(gen_wavecue PRIVATE uuid)
add_test(NAME wavecue_preview COMMAND wavecue_preview_tests)
set_tests_properties(wavecue_preview PROPERTIES TIMEOUT 30)

# Live transaction regression tests (assertions must remain enabled in Release).
add_executable(wavecue_live_tests tests/live_plan.cpp)
target_compile_features(wavecue_live_tests PRIVATE cxx_std_17)
if(MSVC)
  target_compile_options(wavecue_live_tests PRIVATE /UNDEBUG)
else()
  target_compile_options(wavecue_live_tests PRIVATE -UNDEBUG)
endif()
add_test(NAME wavecue_live COMMAND wavecue_live_tests)

add_executable(wavecue_planner_levels_tests tests/planner_levels.cpp)
target_compile_features(wavecue_planner_levels_tests PRIVATE cxx_std_17)
if(MSVC)
  target_compile_options(wavecue_planner_levels_tests PRIVATE /UNDEBUG)
else()
  target_compile_options(wavecue_planner_levels_tests PRIVATE -UNDEBUG)
endif()
add_test(NAME wavecue_planner_levels COMMAND wavecue_planner_levels_tests)

foreach(check IN ITEMS energy_cache energy_integration energy_lamps smooth planner_sort)
  add_executable(wavecue_${check}_tests tests/${check}.cpp)
  target_compile_features(wavecue_${check}_tests PRIVATE cxx_std_17)
  if(MSVC)
    target_compile_options(wavecue_${check}_tests PRIVATE /UNDEBUG /utf-8)
  else()
    target_compile_options(wavecue_${check}_tests PRIVATE -UNDEBUG)
  endif()
  add_test(NAME wavecue_${check} COMMAND wavecue_${check}_tests)
endforeach()


add_executable(wavecue_metadata_db_tests tests/metadata_db.cpp)
target_compile_features(wavecue_metadata_db_tests PRIVATE cxx_std_17)
target_link_libraries(wavecue_metadata_db_tests PRIVATE wavecue_sqlite)
if(MSVC)
  target_compile_options(wavecue_metadata_db_tests PRIVATE /UNDEBUG /utf-8)
else()
  target_compile_options(wavecue_metadata_db_tests PRIVATE -UNDEBUG)
endif()
add_test(NAME wavecue_metadata_db COMMAND wavecue_metadata_db_tests)
set_tests_properties(wavecue_metadata_db PROPERTIES TIMEOUT 120)
