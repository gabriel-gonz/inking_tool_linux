cmake_minimum_required(VERSION 3.20)
project(mint_ink_toolbar VERSION 1.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_TESTING "Build unit tests" ON)

include(GNUInstallDirs)

if(WIN32)
    enable_language(RC)
endif()

find_package(nlohmann_json REQUIRED)
find_package(Threads REQUIRED)

# 1. Núcleo lógico multiplataforma
add_library(mint_ink_core STATIC
    src/core/types.cpp
    src/core/config_manager.cpp
    src/core/path_sanitizer.cpp
    src/core/canvas_state.cpp
    src/core/eraser.cpp
    src/core/timer_engine.cpp
    src/core/presentation_session.cpp
    src/core/ink_layer_plan.cpp
    src/core/slide_identity_reconciler.cpp
    src/core/visual_page_matcher.cpp
    src/core/pdf_page_locator.cpp
    src/core/document_title_parser.cpp
)
target_include_directories(mint_ink_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(mint_ink_core PUBLIC nlohmann_json::nlohmann_json)

if(MSVC)
    target_compile_options(mint_ink_core PRIVATE /W4)
else()
    target_compile_options(mint_ink_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# 2. Ejecutable principal (Linux Mint X11 vs Windows Win32)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
    pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)

    add_executable(mint-ink-toolbar
        src/main.cpp
        src/graphics/cairo_renderer.cpp
        src/export/thumbnail_loader.cpp
        src/export/presentation_exporter.cpp
        src/ui/floating_toolbar.cpp
        src/ui/timer_popover.cpp
        src/ui/popup_window.cpp
        src/ui/timer_display.cpp
        src/ui/clipboard.cpp
        src/ui/save_prompt.cpp
    )

    target_link_libraries(mint-ink-toolbar PRIVATE
        mint_ink_core
        PkgConfig::GTK3
        PkgConfig::CAIRO
        Threads::Threads
    )

    if(WIN32)
        configure_file(
            packaging/windows/mint-ink-toolbar.rc.in
            ${CMAKE_CURRENT_BINARY_DIR}/mint-ink-toolbar.rc
            @ONLY
        )
        target_sources(mint-ink-toolbar PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/mint-ink-toolbar.rc
            src/platform/win32/win32_session.cpp
            src/platform/win32/win32_input.cpp
            src/platform/win32/win32_monitor.cpp
            src/platform/win32/global_hotkeys.cpp
            src/platform/win32/user_dirs.cpp
            src/platform/win32/win32_document_detector.cpp
            src/platform/win32/win32_powerpoint_exporter.cpp
            src/ipc/win32_ipc_controller.cpp
        )
        target_link_libraries(mint-ink-toolbar PRIVATE
            user32
            gdi32
            ole32
            oleaut32
            dwmapi
            shell32
            shcore
            wtsapi32
        )
        # Evita abrir una ventana de consola negra detrás de la aplicación en modo Release
        set_target_properties(mint-ink-toolbar PROPERTIES
            WIN32_EXECUTABLE $<CONFIG:Release>
        )
    else()
        pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0 gio-unix-2.0)
        pkg_check_modules(X11_DEPS REQUIRED IMPORTED_TARGET x11 xfixes xi xrandr xrender xtst)
        pkg_check_modules(NOTIFY REQUIRED IMPORTED_TARGET libnotify)

        target_sources(mint-ink-toolbar PRIVATE
            src/platform/x11/x11_session.cpp
            src/platform/x11/x11_input.cpp
            src/platform/x11/xrandr_monitor.cpp
            src/platform/x11/global_hotkeys.cpp
            src/platform/x11/user_dirs.cpp
            src/platform/x11/x11_document_detector.cpp
            src/export/ink_layer_files.cpp
            src/export/pdf_pages.cpp
            src/platform/deckcraft/deckcraft_adapter.cpp
            src/platform/onlyoffice/onlyoffice_adapter.cpp
            src/platform/onlyoffice/onlyoffice_save_adapter.cpp
            src/platform/onlyoffice/onlyoffice_plugin_bridge.cpp
            src/ipc/dbus_controller.cpp
        )
        target_link_libraries(mint-ink-toolbar PRIVATE
            PkgConfig::GIO
            PkgConfig::X11_DEPS
            PkgConfig::NOTIFY
        )
    endif()

    if(MSVC)
        target_compile_options(mint-ink-toolbar PRIVATE /W4)
    else()
        target_compile_options(mint-ink-toolbar PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    target_compile_definitions(mint-ink-toolbar PRIVATE
        MINT_INK_VERSION="${PROJECT_VERSION}"
        MINT_INK_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    )

    # 2.1 Instalación (usada por CPack/DEB y por `cmake --install`)
    install(TARGETS mint-ink-toolbar
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(FILES packaging/mint-ink-toolbar.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
    )
    install(FILES assets/icon.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME mint-ink-toolbar.svg
    )
    install(FILES assets/icon-256.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
        RENAME mint-ink-toolbar.png
    )
    # Iconos optimizados de los botones de la barra flotante.
    install(DIRECTORY assets/icons/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/mint-ink-toolbar/assets/icons
        FILES_MATCHING PATTERN "*.png"
    )
    install(FILES packaging/linux/setup-deckcraft-integration.sh
        DESTINATION ${CMAKE_INSTALL_DATADIR}/mint-ink-toolbar
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    )
    # Plugin de sincronización ONLYOFFICE, incluido en .deb y en el staging de Windows.
    install(DIRECTORY integrations/onlyoffice-plugin/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/mint-ink-toolbar/onlyoffice-plugin
    )
    install(FILES README.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/mint-ink-toolbar
    )
endif()

# 3. Tests unitarios (multiplataforma)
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
    if(MSVC)
        target_compile_options(mint_ink_core_tests PRIVATE /W4)
    else()
        target_compile_options(mint_ink_core_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    include(GoogleTest)
    gtest_discover_tests(mint_ink_core_tests)
endif()

# 4. Empaquetado Linux (.deb) mediante CPack
if(TARGET mint-ink-toolbar AND NOT WIN32)
    set(CPACK_PACKAGE_NAME "mint-ink-toolbar")
    set(CPACK_PACKAGE_VENDOR "Gabriel Gonzalez")
    set(CPACK_PACKAGE_CONTACT "Gabriel Gonzalez <gabriel-gonz@users.noreply.github.com>")
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
        "Barra flotante de anotación y cronómetro para presentaciones (X11)")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/gabriel-gonz/inking_tool_linux")
    set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    set(CPACK_PACKAGE_EXECUTABLES "mint-ink-toolbar;Mint Ink Toolbar")
    set(CPACK_STRIP_FILES ON)

    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SECTION "graphics")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    # Guardado en PDF: qpdf combina las capas; pdftoppm/pdfinfo ubican las páginas.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qpdf, poppler-utils")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "xclip")
    set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
        "Superposición de anotación a pantalla completa, pizarra y cronómetro de presentación para Linux Mint/Ubuntu sobre X11.")
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/debian/postinst;${CMAKE_CURRENT_SOURCE_DIR}/packaging/debian/postrm")

    include(CPack)
endif()
