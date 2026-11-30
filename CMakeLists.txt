cmake_minimum_required(VERSION 3.25)
project(MonitorFusion VERSION 0.3.3 LANGUAGES CXX)

option(FUSION_CORE_ONLY "Build only the platform-independent core" OFF)
include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(fusion_core
    src/core/geometry.cpp
    src/core/group_model.cpp
    src/core/work_area.cpp
)
target_include_directories(fusion_core PUBLIC src)
target_compile_features(fusion_core PUBLIC cxx_std_20)

add_library(fusion_controller src/controller/window_controller.cpp)
target_link_libraries(fusion_controller PUBLIC fusion_core)

if(BUILD_TESTING)
    add_executable(fusion_core_tests tests/core_tests.cpp)
    target_link_libraries(fusion_core_tests PRIVATE fusion_core)
    add_test(NAME fusion_core_tests COMMAND fusion_core_tests)
    add_executable(fusion_controller_tests tests/controller_tests.cpp)
    target_link_libraries(fusion_controller_tests PRIVATE fusion_controller)
    add_test(NAME fusion_controller_tests COMMAND fusion_controller_tests)
endif()

if(WIN32 AND NOT FUSION_CORE_ONLY)
    find_package(nlohmann_json 3.11.3 EXACT QUIET)
    if(NOT nlohmann_json_FOUND)
        include(FetchContent)
        FetchContent_Declare(nlohmann_json
            URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3
            URL_HASH SHA256=0d8ef5af7f9794e3263480193c491549b2ba6cc74bb018906202ada498a79406
            DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
        FetchContent_MakeAvailable(nlohmann_json)
    endif()
    add_library(fusion_config src/config/profile.cpp)
    target_link_libraries(fusion_config PUBLIC fusion_core PRIVATE nlohmann_json::nlohmann_json shell32 ole32)
    target_compile_definitions(fusion_config PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(BUILD_TESTING)
        add_executable(fusion_config_tests tests/config_tests.cpp)
        target_link_libraries(fusion_config_tests PRIVATE fusion_config)
        add_test(NAME fusion_config_tests COMMAND fusion_config_tests)
        add_executable(fusion_display_probe tests/runtime/display_probe.cpp src/platform/win32/display_enumerator.cpp)
        target_compile_definitions(fusion_display_probe PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(fusion_display_probe PRIVATE fusion_core user32 shcore shell32 dwmapi)
        add_executable(fusion_fullscreen_resize_tests tests/fullscreen_resize_tests.cpp src/platform/win32/window_backend.cpp)
        target_compile_definitions(fusion_fullscreen_resize_tests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(fusion_fullscreen_resize_tests PRIVATE fusion_core user32 dwmapi)
        add_test(NAME fusion_fullscreen_resize_tests COMMAND fusion_fullscreen_resize_tests)
    endif()
    add_executable(MonitorFusion WIN32
        src/main.cpp
        src/platform/win32/display_enumerator.cpp
        src/platform/win32/window_backend.cpp
        src/platform/win32/native_taskbars.cpp
        resources/app.rc
    )
    set_source_files_properties(resources/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.manifest")
    target_include_directories(MonitorFusion PRIVATE src)
    target_compile_definitions(MonitorFusion PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(MonitorFusion PRIVATE fusion_controller fusion_config user32 gdi32 shell32 dwmapi advapi32 shcore comctl32)
    target_compile_options(MonitorFusion PRIVATE /utf-8 /W4)
    # app.rc embeds the reviewed asInvoker/PerMonitorV2 manifest exactly once.
    target_link_options(MonitorFusion PRIVATE "/MANIFEST:NO")
    target_compile_features(MonitorFusion PRIVATE cxx_std_20)
    install(TARGETS MonitorFusion RUNTIME DESTINATION .)
    install(FILES README.md KNOWN_ISSUES.md DESTINATION .)
    install(FILES "$<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>/../LICENSE.MIT"
        DESTINATION licenses RENAME nlohmann-json.txt OPTIONAL)
endif()
