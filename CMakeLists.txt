cmake_minimum_required(VERSION 3.22)
project(momolay VERSION 0.1.0 LANGUAGES C CXX)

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
foreach(lib avformat avcodec avutil swresample swscale)
    target_link_libraries(ffmpeg INTERFACE ${FFMPEG_DIR}/lib/${lib}.lib)
endforeach()
file(GLOB FFMPEG_DLLS ${FFMPEG_DIR}/bin/*.dll)

# The core: model, store, DSP and engine. No interface code, so the self-test and tools can link it alone.
file(GLOB_RECURSE MOMOLAY_CORE CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Base/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Model/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Media/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/DSP/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Engine/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/SelfTest.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/Theme.cpp)
add_library(momolay_core STATIC ${MOMOLAY_CORE})
target_include_directories(momolay_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Source ${miniaudio_SOURCE_DIR})
target_link_libraries(momolay_core PUBLIC nlohmann_json::nlohmann_json ffmpeg)
target_compile_definitions(momolay_core PUBLIC _USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN)

# The app.
file(GLOB_RECURSE MOMOLAY_UI CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/*.cpp)
list(REMOVE_ITEM MOMOLAY_UI ${CMAKE_CURRENT_SOURCE_DIR}/Source/UI/Theme.cpp)
add_executable(momolay WIN32 ${CMAKE_CURRENT_SOURCE_DIR}/Source/Main.cpp ${MOMOLAY_UI})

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
