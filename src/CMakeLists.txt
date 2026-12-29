# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)

add_library(guardian_core STATIC core/process.c core/state.c)
target_include_directories(guardian_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_core PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_core PRIVATE guardian_hardening)

add_library(guardian_token STATIC token/io.c token/token.c token/token_state.c)
target_include_directories(guardian_token PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_token PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_token
  PRIVATE guardian_hardening PkgConfig::SODIUM)

add_executable(guardiand daemon/main.c)
target_link_libraries(guardiand PRIVATE guardian_core guardian_hardening)

# A development tool, not installed.
add_executable(guardian-token tool/token.c)
target_link_libraries(guardian-token
  PRIVATE guardian_core guardian_token guardian_hardening)

foreach(program IN ITEMS guardiand guardian-token)
  target_compile_definitions(${program} PRIVATE
    _GNU_SOURCE
    GUARDIAN_VERSION="${PROJECT_VERSION}"
    GUARDIAN_TEXT_DOMAIN="${PROJECT_NAME}"
    GUARDIAN_LOCALE_DIR="${CMAKE_INSTALL_FULL_LOCALEDIR}")
endforeach()

install(TARGETS guardiand RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
