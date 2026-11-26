cmake_minimum_required(VERSION 3.22)
project(mitroley VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_gui_app(mitroley
    PRODUCT_NAME "mitroley"
    COMPANY_NAME "mitroley"
    BUNDLE_ID "studio.foley.app"
    VERSION ${PROJECT_VERSION})

file(GLOB_RECURSE MITROLEY_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h)
target_sources(mitroley PRIVATE ${MITROLEY_SOURCES})
juce_generate_juce_header(mitroley)
target_include_directories(mitroley PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)

file(GLOB MITROLEY_BACKDROPS ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Backdrops/*.jpg ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Backdrops/*.png)
juce_add_binary_data(mitroley_data SOURCES ${MITROLEY_BACKDROPS})

target_compile_definitions(mitroley PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:mitroley,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:mitroley,JUCE_VERSION>"
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1
    _USE_MATH_DEFINES)

target_link_libraries(mitroley PRIVATE
    mitroley_data
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_dsp
    juce::juce_opengl
    juce::juce_video
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(mitroley PRIVATE /utf-8 /W3 /wd4100 /wd4244 /wd4267)
endif()
