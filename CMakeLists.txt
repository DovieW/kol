cmake_minimum_required(VERSION 3.22)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/package.json" kol_manifest)
string(JSON kol_version GET "${kol_manifest}" version)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS package.json)
project(Kol VERSION ${kol_version} LANGUAGES C CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS packaging/dependencies.json)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/packaging/dependencies.json" kol_dependencies)
function(kol_dependency name version hash)
  string(JSON pin_version GET "${kol_dependencies}" native "${name}" version)
  string(JSON pin_sha GET "${kol_dependencies}" native "${name}" sha256)
  set(${version} "${pin_version}" PARENT_SCOPE)
  set(${hash} "${pin_sha}" PARENT_SCOPE)
endfunction()
add_subdirectory(native/audio/codecs EXCLUDE_FROM_ALL)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
include(CTest)

option(KOL_SANITIZE "Use address and undefined behavior sanitizers" OFF)
option(KOL_COVERAGE "Instrument native tests for gcov" OFF)
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror=return-type)
  if(KOL_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
  if(KOL_COVERAGE)
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
  endif()
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network WebSockets Sql Multimedia Qml Quick QuickControls2 Concurrent Svg)
add_library(kol_core STATIC
  native/catalog.qrc
  native/core/settings.cpp
  native/core/deployment.cpp
  native/core/setup.cpp
  native/core/organization.cpp
  native/core/management.cpp
  native/providers/network_proxy.cpp
  native/core/profiles.cpp
  native/core/import.cpp
  native/core/kolboo_store.cpp
  native/core/kolboo_providers.cpp
  native/core/history.cpp
  native/meetings/store.cpp
  native/meetings/mix.cpp
  native/meetings/transcription.cpp
  native/meetings/session.cpp
  native/platform/computer_audio.h
  native/core/catalog.cpp
  native/core/dictation.cpp
  native/core/dictation_queue.cpp
  native/providers/failure.h
  native/providers/litellm.cpp
  native/providers/wallet.cpp
  native/providers/kolboo_wallet.cpp
  native/providers/mods.cpp
  native/providers/live.cpp
  native/providers/provider.cpp
  native/platform/shortcuts.cpp
  native/platform/insertion.cpp
  native/audio/wave.cpp
  native/audio/compressed.cpp
  native/audio/wave_import.cpp
  native/audio/capture.cpp
)
target_include_directories(kol_core PUBLIC native)
target_link_libraries(kol_core PUBLIC Qt6::Core Qt6::Gui Qt6::Multimedia Qt6::Network Qt6::WebSockets Qt6::Sql)
target_compile_definitions(kol_core PUBLIC KOL_VERSION="${PROJECT_VERSION}")
target_link_libraries(kol_core PUBLIC Qt6::Concurrent PRIVATE Opus::opus Ogg::ogg)
if(WIN32)
  target_link_libraries(kol_core PRIVATE advapi32 ole32 oleaut32 user32 gdi32 uuid ksuser uiautomationcore)
  target_sources(kol_core PRIVATE native/platform/windows_keys.cpp native/platform/windows_input.cpp native/platform/windows_audio.cpp)
elseif(APPLE)
  enable_language(OBJCXX)
  set_target_properties(kol_core PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
  target_sources(kol_core PRIVATE native/platform/mac_audio.mm)
  set_source_files_properties(native/platform/mac_audio.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(kol_core PRIVATE "-framework ScreenCaptureKit" "-framework CoreMedia" "-framework Foundation")
  target_link_libraries(kol_core PRIVATE "-framework Security" "-framework CoreFoundation" "-framework Carbon")
  target_link_libraries(kol_core PRIVATE "-framework ApplicationServices")
  set_source_files_properties(native/platform/mac_input.cpp PROPERTIES LANGUAGE OBJCXX COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(kol_core PRIVATE "-framework AppKit")
  target_sources(kol_core PRIVATE native/platform/mac_keys.cpp native/platform/mac_input.cpp)
else()
  find_package(Qt6 6.5 REQUIRED COMPONENTS DBus)
  find_package(X11 REQUIRED COMPONENTS Xtst)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ATSPI REQUIRED IMPORTED_TARGET atspi-2 gobject-2.0)
  find_package(KWayland QUIET)
  if(TARGET Plasma::KWaylandClient)
    target_link_libraries(kol_core PRIVATE Plasma::KWaylandClient)
    target_compile_definitions(kol_core PRIVATE KOL_KWAYLAND)
  endif()
  target_sources(kol_core PRIVATE native/platform/focus.cpp native/platform/wayland_paste.cpp native/platform/linux_input.cpp native/platform/linux_audio.cpp)
  target_link_libraries(kol_core PRIVATE PkgConfig::ATSPI)
  target_sources(kol_core PRIVATE native/platform/portal.cpp native/platform/wayland_keys.cpp native/platform/x11_keys.cpp)
  target_link_libraries(kol_core PRIVATE X11::X11 X11::Xtst)
  target_link_libraries(kol_core PUBLIC Qt6::DBus)
endif()
add_library(kol_desktop STATIC native/platform/overlay_desktops.cpp native/desktop/control.cpp native/desktop/control_settings.cpp
  native/desktop/operations.cpp native/desktop/control_read.cpp native/desktop/control_library.cpp
  native/desktop/updates.cpp native/desktop/management.cpp native/desktop/overlay.cpp native/desktop/desktop.cpp native/desktop/desktop_import.cpp native/desktop/desktop_meeting.cpp native/desktop/runtime.cpp native/desktop/workbench.cpp native/ipc/channel.cpp native/ipc/browser.cpp
  native/desktop/screen_context.cpp native/desktop/organization.cpp native/platform/screen_grab.cpp native/platform/files.cpp)
# Package only extension files. Chrome requires manifest.json at the ZIP root.
set(kol_extension manifest.json popup.html popup.js rules.js store.js style.css theme.js worker.js
  kol-16.png kol-32.png kol-48.png kol-128.png)
foreach(entry IN LISTS kol_extension)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "extension/${entry}")
endforeach()
set(extension_zip "${CMAKE_CURRENT_BINARY_DIR}/kol-chrome.zip")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${extension_zip}" --format=zip ${kol_extension}
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/extension" COMMAND_ERROR_IS_FATAL ANY)
qt_add_resources(kol_desktop "extension_archive" PREFIX "/" BASE "${CMAKE_CURRENT_BINARY_DIR}"
  FILES "${extension_zip}")
file(GLOB kol_glyphs CONFIGURE_DEPENDS "native/window/icons/*.svg" "native/window/icons/LICENSE-*" "native/window/icons/README.md")
qt_add_resources(kol_desktop "kol_glyphs" PREFIX "/glyphs"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/native/window/icons" FILES ${kol_glyphs})
target_sources(kol_desktop PRIVATE native/desktop/icons.cpp native/desktop/indicator.cpp native/desktop/overlay_design.cpp)
target_link_libraries(kol_desktop PUBLIC kol_core Qt6::Widgets PRIVATE Qt6::Svg)
if(WIN32)
  target_sources(kol_desktop PRIVATE native/platform/session.cpp)
  target_link_libraries(kol_desktop PRIVATE gdi32 wtsapi32)
elseif(APPLE)
  set_target_properties(kol_desktop PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
  # Use Sparkle's release binaries, including the separately packaged installer.
  set(sparkle_dir "${CMAKE_CURRENT_BINARY_DIR}/sparkle")
  kol_dependency(Sparkle sparkle_version sparkle_sha)
  set(sparkle_archive "${CMAKE_CURRENT_BINARY_DIR}/Sparkle-${sparkle_version}.tar.xz")
  file(DOWNLOAD "https://github.com/sparkle-project/Sparkle/releases/download/${sparkle_version}/Sparkle-${sparkle_version}.tar.xz"
    "${sparkle_archive}" TLS_VERIFY ON
    EXPECTED_HASH SHA256=${sparkle_sha})
  if(NOT EXISTS "${sparkle_dir}/${sparkle_version}.ok")
    file(ARCHIVE_EXTRACT INPUT "${sparkle_archive}" DESTINATION "${sparkle_dir}")
    file(TOUCH "${sparkle_dir}/${sparkle_version}.ok")
  endif()
  file(STRINGS packaging/macos/sparkle-public.key KOL_SPARKLE_PUBLIC_KEY LIMIT_COUNT 1)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS packaging/macos/sparkle-public.key)
  target_sources(kol_desktop PRIVATE native/platform/mac_grab.mm native/platform/mac_session.mm native/platform/mac_updates.mm)
  set_source_files_properties(native/platform/mac_updates.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-F${sparkle_dir}")
  set_source_files_properties(native/platform/mac_grab.mm native/platform/mac_session.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(kol_desktop PRIVATE "-framework ScreenCaptureKit" "-framework AppKit")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(kol_desktop PRIVATE native/platform/kwin_grab.cpp native/platform/session.cpp)
  if(TARGET X11::Xcomposite)
    target_sources(kol_desktop PRIVATE native/platform/x11_grab.cpp)
    target_link_libraries(kol_desktop PRIVATE X11::Xcomposite X11::X11)
    target_compile_definitions(kol_desktop PRIVATE KOL_XCOMPOSITE)
  endif()
  find_package(KF6StatusNotifierItem 6.14 QUIET)
  if(TARGET KF6::StatusNotifierItem)
    find_package(KF6WindowSystem REQUIRED)
    target_compile_definitions(kol_desktop PUBLIC KOL_KDE_TRAY)
    target_link_libraries(kol_desktop PUBLIC KF6::StatusNotifierItem KF6::WindowSystem)
  endif()
  find_package(LayerShellQt QUIET)
  if(TARGET LayerShellQt::Interface)
    target_compile_definitions(kol_desktop PRIVATE KOL_LAYERS)
    target_link_libraries(kol_desktop PRIVATE LayerShellQt::Interface)
  endif()
endif()
add_executable(kol native/main.cpp native/desktop/setup.cpp native/desktop/control_cli.cpp)
target_link_libraries(kol PRIVATE kol_desktop)
if("$ENV{GITHUB_SHA}" MATCHES "^[0-9a-f]+$")
  set(kol_revision "$ENV{GITHUB_SHA}")
else()
  set(kol_revision "local")
endif()
# Keep the per-commit define out of unrelated translation units.
set_property(SOURCE native/core/management.cpp native/desktop/runtime.cpp native/main.cpp
             native/platform/mac_updates.mm native/tests/channel_test.cpp
             APPEND PROPERTY COMPILE_DEFINITIONS KOL_REVISION="${kol_revision}")
if(WIN32)
  target_sources(kol PRIVATE native/platform/windows_setup.cpp)
  target_link_libraries(kol PRIVATE advapi32)
endif()
add_custom_target(stage-terminal
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/dist/transcribe${CMAKE_EXECUTABLE_SUFFIX}" "$<TARGET_FILE_DIR:kol>/transcribe${CMAKE_EXECUTABLE_SUFFIX}"
  DEPENDS kol)
add_executable(kol-window WIN32 native/window/main.cpp native/window/window.qrc)
target_link_libraries(kol-window PRIVATE kol_desktop Qt6::Quick Qt6::QuickControls2)
if(WIN32)
  target_link_libraries(kol-window PRIVATE dwmapi)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS native/window/window.qrc)
option(KOL_RENDER_ICONS "Build icon assets outside the native installer targets" OFF)
if(WIN32 OR APPLE OR KOL_RENDER_ICONS)
  add_executable(kol-icons packaging/render-icons.cpp)
  target_link_libraries(kol-icons PRIVATE Qt6::Svg)
  set(icons_dir "${CMAKE_CURRENT_BINARY_DIR}/icons")
  add_custom_command(OUTPUT "${icons_dir}/kol.ico"
    COMMAND kol-icons "${CMAKE_CURRENT_SOURCE_DIR}/packaging/kol.svg" "${icons_dir}"
    DEPENDS kol-icons packaging/kol.svg
    VERBATIM)
  add_custom_target(icon-assets ALL DEPENDS "${icons_dir}/kol.ico")
endif()
if(WIN32 OR APPLE)
  # Finalize the bundle with Qt so NSMicrophoneUsageDescription links
  # both the macOS microphone status and request handlers into Kol.
  qt6_add_executable(kol-desktop WIN32 MACOSX_BUNDLE native/main.cpp)
  target_compile_definitions(kol-desktop PRIVATE KOL_GUI)
  target_link_libraries(kol-desktop PRIVATE kol_desktop)
  if(WIN32)
    enable_language(RC)
    configure_file(packaging/windows/kol.rc.in kol.rc @ONLY)
    foreach(target kol kol-desktop kol-window)
      add_dependencies(${target} icon-assets)
      target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/kol.rc")
      if(MSVC)
        target_sources(${target} PRIVATE packaging/windows/dpi.manifest)
      endif()
    endforeach()
  else()
    add_dependencies(kol-desktop icon-assets)
    set_target_properties(kol-desktop PROPERTIES OUTPUT_NAME Kol
      MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in")
    # The CLI must have a distinct filename on case-insensitive volumes.
    add_custom_target(stage-bundle ALL
      COMMAND iconutil -c icns "${icons_dir}/Kol.iconset" -o "${icons_dir}/Kol.icns"
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:kol-desktop>/Contents/Resources"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${icons_dir}/Kol.icns" "$<TARGET_BUNDLE_DIR:kol-desktop>/Contents/Resources/Kol.icns"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:kol>" "$<TARGET_FILE_DIR:kol-desktop>/kol-cli"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:kol-window>" "$<TARGET_FILE_DIR:kol-desktop>/kol-window"
      DEPENDS kol-desktop kol kol-window VERBATIM)
  endif()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  install(TARGETS kol kol-window RUNTIME DESTINATION bin)
  install(FILES packaging/linux/app.kol.dictation.desktop DESTINATION share/applications)
  # Plasma checks restricted interfaces against the calling process's real
  # executable. A PATH lookup (or a staging directory) won't identify Kol.
  install(CODE [[
    set(launcher "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share/applications/app.kol.dictation.desktop")
    if(CMAKE_INSTALL_PREFIX MATCHES "[\n\r\"`$\\\\]")
      message(FATAL_ERROR "Unsupported characters in Kol desktop launcher path")
    endif()
    string(REPLACE "%" "%%" prefix "${CMAKE_INSTALL_PREFIX}")
    file(READ "${launcher}" entry)
    string(REPLACE "Exec=kol desktop" "Exec=\"${prefix}/bin/kol\" desktop" entry "${entry}")
    file(WRITE "${launcher}" "${entry}")
  ]])
  install(FILES packaging/kol.svg DESTINATION share/icons/hicolor/scalable/apps RENAME app.kol.dictation.svg)
  install(FILES LICENSE DESTINATION share/doc/kol RENAME copyright)
endif()
if(BUILD_TESTING)
  find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
  function(kol_test name)
    add_executable(${name} native/tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE kol_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endfunction()
  kol_test(audio_test)
  kol_test(library_test)
  kol_test(meeting_test)
  kol_test(profile_test)
  kol_test(import_test)
  kol_test(setup_test)
  kol_test(organization_test)
  kol_test(provider_test)
  kol_test(dictation_test)
  kol_test(shortcut_test)
  kol_test(insertion_test)
  kol_test(overlay_test)
  target_link_libraries(overlay_test PRIVATE kol_desktop)
  if(WIN32)
    kol_test(windows_update_test)
    target_link_libraries(windows_update_test PRIVATE kol_desktop)
    set_tests_properties(windows_update_test PROPERTIES TIMEOUT 80)
    # Requires an isolated interactive test desktop.
    add_executable(windows_paste_test native/tests/windows_paste_test.cpp)
    target_link_libraries(windows_paste_test PRIVATE kol_desktop Qt6::Test user32)
    add_dependencies(windows_paste_test kol-desktop kol-window)
    # Invoked with the installed window's PID by the installer smoke test.
    add_executable(window_paint_test native/tests/window_paint_test.cpp)
    set_target_properties(window_paint_test PROPERTIES AUTOMOC OFF)
    target_link_libraries(window_paint_test PRIVATE user32 gdi32)
  endif()
  if(WIN32 OR APPLE)
    # This check needs a native panel. The remaining window tests use offscreen.
    add_executable(floating_test native/tests/floating_test.cpp)
    target_link_libraries(floating_test PRIVATE kol_desktop Qt6::Quick)
    if(MSVC)
      target_sources(floating_test PRIVATE packaging/windows/dpi.manifest)
    endif()
    if(APPLE)
      set_source_files_properties(native/tests/floating_test.cpp PROPERTIES LANGUAGE OBJCXX COMPILE_OPTIONS "-fobjc-arc")
      set_target_properties(floating_test PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
      target_link_libraries(floating_test PRIVATE "-framework AppKit")
    endif()
    add_test(NAME floating_test COMMAND floating_test)
    set_tests_properties(floating_test PROPERTIES TIMEOUT 15)
  endif()
  kol_test(control_test)
  target_sources(control_test PRIVATE native/desktop/control_cli.cpp)
  target_link_libraries(control_test PRIVATE kol_desktop)
  kol_test(channel_test)
  target_link_libraries(channel_test PRIVATE kol_desktop)
  target_compile_definitions(channel_test PRIVATE KOL_CMAKE="${CMAKE_COMMAND}")
  kol_test(screen_test)
  target_link_libraries(screen_test PRIVATE kol_desktop)
  kol_test(settings_window_test)
  target_sources(settings_window_test PRIVATE native/window/window.qrc)
  target_link_libraries(settings_window_test PRIVATE kol_desktop Qt6::Quick Qt6::QuickControls2)
  if(MSVC)
    target_sources(settings_window_test PRIVATE packaging/windows/dpi.manifest)
  endif()
  kol_test(scroll_test)
  target_link_libraries(scroll_test PRIVATE Qt6::Quick)
  add_executable(workbench_test EXCLUDE_FROM_ALL native/tests/workbench_test.cpp)
  target_link_libraries(workbench_test PRIVATE kol_desktop Qt6::Test)
  add_dependencies(workbench_test stage-terminal)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(DBUS_RUN dbus-run-session)
    if(DBUS_RUN)
      if(TARGET Plasma::KWaylandClient)
        # Not an installed target. Input for tools/kwin-smoke.mjs's private session.
        add_executable(kwin_picker_test EXCLUDE_FROM_ALL native/tests/kwin_picker_test.cpp)
        target_link_libraries(kwin_picker_test PRIVATE Plasma::KWaylandClient Qt6::Gui)
      endif()
      add_executable(kwin_test native/tests/kwin_test.cpp)
      target_link_libraries(kwin_test PRIVATE kol_desktop Qt6::Test)
      add_test(NAME kwin_test COMMAND "${DBUS_RUN}" -- $<TARGET_FILE:kwin_test>)
      set_tests_properties(kwin_test PROPERTIES TIMEOUT 20 ENVIRONMENT "KOL_TEST_DBUS=1;QT_QPA_PLATFORM=offscreen")
      add_executable(portal_test native/tests/portal_test.cpp)
      target_link_libraries(portal_test PRIVATE kol_core Qt6::Test)
      add_test(NAME portal_test COMMAND "${DBUS_RUN}" -- $<TARGET_FILE:portal_test>)
      set_tests_properties(portal_test PROPERTIES TIMEOUT 20 ENVIRONMENT "KOL_TEST_DBUS=1")
      find_program(XVFB_RUN xvfb-run)
      if(XVFB_RUN)
        add_executable(x11_test native/tests/x11_test.cpp)
        target_link_libraries(x11_test PRIVATE kol_desktop Qt6::Test X11::X11 X11::Xtst)
        add_test(NAME x11_test COMMAND "${XVFB_RUN}" -a "${DBUS_RUN}" -- $<TARGET_FILE:x11_test>)
        set_tests_properties(x11_test PROPERTIES TIMEOUT 25 ENVIRONMENT "KOL_TEST_X11=1;QT_QPA_PLATFORM=xcb;QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1;AT_SPI_BUS_ADDRESS=;WAYLAND_DISPLAY=")
      endif()
    endif()
  endif()
endif()
