# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
pkg_check_modules(POLKIT REQUIRED IMPORTED_TARGET polkit-gobject-1)

add_library(guardian_core STATIC core/key_watch.c core/process.c core/state.c)
target_include_directories(guardian_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_core PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_core PRIVATE guardian_hardening)

add_library(guardian_token STATIC token/io.c token/token.c token/token_state.c)
target_include_directories(guardian_token PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_token PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_token
  PRIVATE guardian_hardening PkgConfig::SODIUM)

# Separate from the service, so that it can be tested.
add_library(guardian_settings STATIC daemon/settings.c)
target_include_directories(guardian_settings PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_settings PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_settings PRIVATE guardian_hardening PkgConfig::GIO)

add_executable(guardiand daemon/main.c daemon/monitor.c daemon/screen.c)
target_link_libraries(guardiand PRIVATE
  guardian_core guardian_token guardian_settings guardian_hardening
  PkgConfig::GIO PkgConfig::POLKIT)

add_executable(guardianctl ctl/main.c)
target_include_directories(guardianctl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(guardianctl PRIVATE guardian_hardening PkgConfig::GIO)

# A development tool, not installed.
add_executable(guardian-token tool/token.c)
target_link_libraries(guardian-token
  PRIVATE guardian_core guardian_token guardian_hardening)

foreach(program IN ITEMS guardiand guardianctl guardian-token)
  target_compile_definitions(${program} PRIVATE
    _GNU_SOURCE
    GUARDIAN_VERSION="${PROJECT_VERSION}"
    GUARDIAN_TEXT_DOMAIN="${PROJECT_NAME}"
    GUARDIAN_LOCALE_DIR="${CMAKE_INSTALL_FULL_LOCALEDIR}")
endforeach()

install(TARGETS guardiand RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
install(TARGETS guardianctl RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
