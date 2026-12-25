cmake_minimum_required(VERSION 3.22)

project(TheCuttingRoom VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)   # The Workshop's NAM core needs C++20
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)
# 8.0.12 carries the ASIO headers, so the Windows app needs no separate SDK folder
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.12
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

# The Workshop's chain and all its effects are built in from its own repository, at exactly this commit (branch workshop-chain).
# To move to a newer Workshop, change the tag.
FetchContent_Declare(TheWorkshopSource
    GIT_REPOSITORY https://github.com/rockymountainmusicman/TheWorkshop.git
    GIT_TAG f5b4525d35af3fc55d722542098160abd05f098a
    SOURCE_SUBDIR cmake/none)                 # only its files: its own CMakeLists.txt would build the plugin as well
FetchContent_MakeAvailable(TheWorkshopSource)
include(${theworkshopsource_SOURCE_DIR}/cmake/WorkshopChain.cmake)

juce_add_gui_app(TheCuttingRoom
    COMPANY_NAME "Umberfield Audio"
    PRODUCT_NAME "The Cutting Room"
    BUNDLE_ID com.umberfieldaudio.thecuttingroom
    VERSION ${PROJECT_VERSION}
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-small.png")

juce_add_binary_data(CuttingRoomData NAMESPACE CuttingRoomData HEADER_NAME CuttingRoomData.h SOURCES
    assets/AbrilFatface-Regular.ttf
    assets/Barlow-Medium.ttf
    assets/Barlow-SemiBold.ttf
    assets/BarlowSemiCondensed-SemiBold.ttf)

file(GLOB_RECURSE CUTTING_ROOM_HEADERS CONFIGURE_DEPENDS Source/*.h)
target_sources(TheCuttingRoom PRIVATE Source/Main.cpp Source/correction/Correction.cpp ${CUTTING_ROOM_HEADERS})
workshop_add_chain(TheCuttingRoom)

set(CUTTING_ROOM_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    CUTTING_ROOM_VERSION="${PROJECT_VERSION}"
    $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>)
target_compile_definitions(TheCuttingRoom PRIVATE ${CUTTING_ROOM_DEFINITIONS})
target_include_directories(TheCuttingRoom PRIVATE Source)
# only the correction code sees the effects' sound engines by their folder
set_source_files_properties(Source/correction/Correction.cpp PROPERTIES INCLUDE_DIRECTORIES "${theworkshopsource_SOURCE_DIR}/Source/effects")

target_link_libraries(TheCuttingRoom
    PRIVATE
        CuttingRoomData
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

enable_testing()

# the editing, measuring and file code, without the window
juce_add_console_app(CuttingRoomTest PRODUCT_NAME "CuttingRoomTest")
target_sources(CuttingRoomTest PRIVATE tests/EngineTest.cpp)
target_include_directories(CuttingRoomTest PRIVATE Source)
target_compile_definitions(CuttingRoomTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(CuttingRoomTest PRIVATE juce::juce_audio_formats juce::juce_events juce::juce_recommended_config_flags)
add_test(NAME CuttingRoomTest COMMAND CuttingRoomTest)

# the app itself, run without its window: the player, The Workshop's chain, and a measured correction through the real effects
add_test(NAME TheCuttingRoomSelfTest COMMAND TheCuttingRoom --self-test)
