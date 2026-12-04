cmake_minimum_required(VERSION 3.20)
project(mint_ink_toolbar VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_TESTING "Build unit tests" ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0 gio-unix-2.0)
pkg_check_modules(X11_DEPS REQUIRED IMPORTED_TARGET x11 xfixes xi xrandr xrender xtst)
pkg_check_modules(NOTIFY REQUIRED IMPORTED_TARGET libnotify)
find_package(nlohmann_json REQUIRED)

add_library(mint_ink_core STATIC
    src/core/types.cpp
    src/core/config_manager.cpp
    src/core/path_sanitizer.cpp
    src/core/canvas_state.cpp
    src/core/eraser.cpp
    src/core/timer_engine.cpp
)
target_include_directories(mint_ink_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(mint_ink_core PUBLIC nlohmann_json::nlohmann_json)
target_compile_options(mint_ink_core PRIVATE -Wall -Wextra -Wpedantic)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    add_executable(mint-ink-toolbar
        src/main.cpp
        src/platform/x11/x11_session.cpp
        src/platform/x11/x11_input.cpp
        src/platform/x11/xrandr_monitor.cpp
        src/platform/x11/global_hotkeys.cpp
        src/graphics/cairo_renderer.cpp
        src/ui/floating_toolbar.cpp
        src/ui/timer_popover.cpp
        src/ui/popup_window.cpp
        src/ui/timer_display.cpp
        src/ipc/dbus_controller.cpp
    )
    target_link_libraries(mint-ink-toolbar PRIVATE
        mint_ink_core
        PkgConfig::GTK3
        PkgConfig::CAIRO
        PkgConfig::GIO
        PkgConfig::X11_DEPS
        PkgConfig::NOTIFY
    )
    target_compile_options(mint-ink-toolbar PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(mint-ink-toolbar PRIVATE
        MINT_INK_VERSION="${PROJECT_VERSION}"
    )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_core.cpp")
    enable_testing()
    find_package(GTest REQUIRED)
    add_executable(mint_ink_core_tests
        tests/unit/test_core.cpp
    )
    target_link_libraries(mint_ink_core_tests PRIVATE
        mint_ink_core
        GTest::gtest_main
    )
    target_compile_options(mint_ink_core_tests PRIVATE -Wall -Wextra -Wpedantic)
    include(GoogleTest)
    gtest_discover_tests(mint_ink_core_tests)
endif()
