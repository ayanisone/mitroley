cmake_minimum_required(VERSION 3.22)
project(momolay VERSION 0.1.0 LANGUAGES C CXX)

# The version the app reports and compares with GitHub Releases. Builds by hand end in -dev and never look for updates;
# the release build on GitHub sets it to 0.1.<run number>. MOMOLAY_REPO is where the releases come from.
set(MOMOLAY_VERSION "${PROJECT_VERSION}-dev" CACHE STRING "momolay's version")
set(MOMOLAY_REPO "hadesfromhell/mitroley" CACHE STRING "owner/name of the repository with momolay's releases")

# Release builds keep full debug information in a .pdb beside the exe (not shipped), so hangs and crashes can be traced.
if(MSVC)
    add_compile_options($<$<CONFIG:Release>:/Zi>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

# Build in a short folder (for example `b`): Visage's shader tools fail past Windows' 260-character path limit.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

include(FetchContent)

# Every dependency is free for a closed-source app. See docs/THIRD_PARTY.md.
FetchContent_Declare(json                                   # MIT
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE)
set(JSON_BuildTests OFF CACHE INTERNAL "")

FetchContent_Declare(miniaudio                              # public domain or MIT-0
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.26
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR header-only-no-build)   # header only: fetch it without building its own targets

FetchContent_Declare(visage                                 # MIT, Direct3D 11 on Windows, Metal on the Mac
    GIT_REPOSITORY https://github.com/VitalAudio/visage.git
    GIT_TAG b50ae858cb5e90724dffab30e10fff781a440605)
set(VISAGE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(VISAGE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VISAGE_APPLICATION_NAME "momolay" CACHE STRING "" FORCE)

FetchContent_MakeAvailable(json visage miniaudio)

# FFmpeg, LGPL build, as separate DLLs (the LGPL needs them replaceable). tools/get-ffmpeg.ps1 puts it in third_party.
set(FFMPEG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg CACHE PATH "FFmpeg LGPL shared build")
if(NOT EXISTS ${FFMPEG_DIR}/include/libavformat/avformat.h)
    message(FATAL_ERROR "FFmpeg is missing: run tools/get-ffmpeg.ps1 first")
endif()
add_library(ffmpeg INTERFACE)
target_include_directories(ffmpeg INTERFACE ${FFMPEG_DIR}/include)
foreach(lib avformat avcodec avfilter avutil swresample swscale)
    target_link_libraries(ffmpeg INTERFACE ${FFMPEG_DIR}/lib/${lib}.lib)
endforeach()
file(GLOB FFMPEG_DLLS ${FFMPEG_DIR}/bin/*.dll)

# VST3 hosting: the Steinberg VST3 SDK (MIT). Only its interfaces and the host helpers are built (no VSTGUI, no
# samples), as one small library of our own.
option(MOMOLAY_VST3 "Host VST3 plug-ins with the Steinberg VST3 SDK (MIT)" ON)
if(MOMOLAY_VST3)
    FetchContent_Declare(vst3sdk                                # MIT
        GIT_REPOSITORY https://github.com/steinbergmedia/vst3sdk.git
        GIT_TAG v3.8.1_build_84
        GIT_SHALLOW TRUE
        GIT_SUBMODULES "pluginterfaces;public.sdk;base"
        SOURCE_SUBDIR host-only-no-build)                   # fetch without building the SDK's own targets
    FetchContent_MakeAvailable(vst3sdk)
    set(VST3 ${vst3sdk_SOURCE_DIR})
    set(VST3_HOST_SOURCES
        ${VST3}/pluginterfaces/base/coreiids.cpp
        ${VST3}/pluginterfaces/base/funknown.cpp
        ${VST3}/pluginterfaces/base/ustring.cpp
        ${VST3}/public.sdk/source/common/commonstringconvert.cpp
        ${VST3}/public.sdk/source/common/memorystream.cpp
        ${VST3}/public.sdk/source/vst/vstinitiids.cpp
        ${VST3}/public.sdk/source/vst/utility/stringconvert.cpp
        ${VST3}/public.sdk/source/vst/hosting/connectionproxy.cpp
        ${VST3}/public.sdk/source/vst/hosting/eventlist.cpp
        ${VST3}/public.sdk/source/vst/hosting/hostclasses.cpp
        ${VST3}/public.sdk/source/vst/hosting/module.cpp
        ${VST3}/public.sdk/source/vst/hosting/parameterchanges.cpp
        ${VST3}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp
        ${VST3}/public.sdk/source/vst/hosting/plugprovider.cpp
        ${VST3}/public.sdk/source/vst/hosting/processdata.cpp)
    if(WIN32)
        list(APPEND VST3_HOST_SOURCES ${VST3}/public.sdk/source/vst/hosting/module_win32.cpp ${VST3}/public.sdk/source/common/threadchecker_win32.cpp)
    elseif(APPLE)
        list(APPEND VST3_HOST_SOURCES ${VST3}/public.sdk/source/vst/hosting/module_mac.mm ${VST3}/public.sdk/source/common/threadchecker_mac.mm)
    else()
        list(APPEND VST3_HOST_SOURCES ${VST3}/public.sdk/source/vst/hosting/module_linux.cpp ${VST3}/public.sdk/source/common/threadchecker_linux.cpp)
    endif()
    add_library(vst3host STATIC ${VST3_HOST_SOURCES})
    # The SDK's Windows module code is written for C++17 (u8string turned into char8_t in C++20).
    set_target_properties(vst3host PROPERTIES CXX_STANDARD 17)
    target_include_directories(vst3host PUBLIC ${VST3})
    target_compile_definitions(vst3host PUBLIC RELEASE=1 PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        target_compile_options(vst3host PRIVATE /utf-8 /W0)
        target_link_libraries(vst3host PUBLIC ole32 shell32)
    endif()
endif()

# The core: model, store, DSP and engine. No interface code, so the self-test and tools can link it alone.
file(GLOB_RECURSE MOMOLAY_CORE CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Base/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Model/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Media/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/DSP/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Engine/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/StoreEdits.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/SelfTest.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/Theme.cpp)
add_library(momolay_core STATIC ${MOMOLAY_CORE})
target_include_directories(momolay_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Source ${miniaudio_SOURCE_DIR})
target_link_libraries(momolay_core PUBLIC nlohmann_json::nlohmann_json ffmpeg)
target_compile_definitions(momolay_core PUBLIC _USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN)
if(MOMOLAY_VST3)
    target_link_libraries(momolay_core PUBLIC vst3host)
    target_compile_definitions(momolay_core PRIVATE MOMOLAY_VST3)
endif()

# The app.
file(GLOB_RECURSE MOMOLAY_UI CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/*.cpp)
list(REMOVE_ITEM MOMOLAY_UI ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/Theme.cpp)
# The command layer Claude drives, the control server, the agents and the web services (WinHTTP, DPAPI: system libraries).
file(GLOB_RECURSE MOMOLAY_COMMANDS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Source/Commands/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/Source/Services/*.cpp)
add_executable(momolay WIN32 ${CMAKE_CURRENT_SOURCE_DIR}/Source/Main.cpp ${MOMOLAY_UI} ${MOMOLAY_COMMANDS})
if(WIN32)
    target_link_libraries(momolay PRIVATE winhttp crypt32 ws2_32 bcrypt)
    # Only Update.cpp knows the version, so changing it rebuilds one file.
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Source/Services/Update.cpp PROPERTIES COMPILE_DEFINITIONS "MOMOLAY_VERSION=\"${MOMOLAY_VERSION}\";MOMOLAY_REPO=\"${MOMOLAY_REPO}\"")
endif()

# momolay-mcp: the stdio MCP server that forwards to the running app (foley-mcp on the Mac). No logic of its own.
add_executable(momolay-mcp ${CMAKE_CURRENT_SOURCE_DIR}/Source/Mcp/main.cpp ${CMAKE_CURRENT_SOURCE_DIR}/Source/Services/Http.cpp
               ${CMAKE_CURRENT_SOURCE_DIR}/Source/Base/Base.cpp)
target_include_directories(momolay-mcp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(momolay-mcp PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(momolay-mcp PRIVATE _USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN)
if(WIN32)
    target_link_libraries(momolay-mcp PRIVATE winhttp shell32 ole32)
endif()
if(MSVC)
    target_compile_options(momolay-mcp PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus)
endif()

# The interface's own shaders (the backdrop flag) and the theme pictures, built into the exe.
file(GLOB MOMOLAY_SHADERS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/Look/shaders/[vf]s_*.sc)
visage_embed_shaders(MomolayShaders "momolay_shaders.h" "mt::shaders" "${MOMOLAY_SHADERS}")
file(GLOB MOMOLAY_BACKDROPS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Backdrops/*.jpg)
add_embedded_resources(MomolayBackdrops "momolay_backdrops.h" "mt::backdrops" "${MOMOLAY_BACKDROPS}")

target_link_libraries(momolay PRIVATE momolay_core visage MomolayShaders MomolayBackdrops)
# FFmpeg's DLLs and its licence go beside the executable.
add_custom_command(TARGET momolay POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FFMPEG_DLLS} $<TARGET_FILE_DIR:momolay>
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:momolay>/licenses
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FFMPEG_DIR}/LICENSE.txt $<TARGET_FILE_DIR:momolay>/licenses/FFmpeg-LGPL-3.0.txt)

if(MSVC)
    foreach(t momolay_core momolay)
        target_compile_options(${t} PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus)
    endforeach()
endif()
