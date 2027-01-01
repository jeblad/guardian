# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET GLOBAL gio-2.0)
pkg_check_modules(GIO_UNIX REQUIRED IMPORTED_TARGET gio-unix-2.0)
pkg_check_modules(ADWAITA REQUIRED IMPORTED_TARGET libadwaita-1>=1.7)
pkg_check_modules(GCR REQUIRED IMPORTED_TARGET gcr-4)
pkg_check_modules(PWQUALITY IMPORTED_TARGET pwquality)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)
pkg_check_modules(FIDO REQUIRED IMPORTED_TARGET libfido2)
pkg_check_modules(POLKIT REQUIRED IMPORTED_TARGET polkit-gobject-1)

add_library(guardian_core STATIC core/key_watch.c core/process.c core/question.c core/state.c
  core/switch.c)
target_include_directories(guardian_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_core PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_core PRIVATE guardian_hardening)

add_library(guardian_token STATIC token/io.c token/token.c token/token_state.c)
target_include_directories(guardian_token PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_token PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_token
  PRIVATE guardian_hardening PkgConfig::SODIUM)

# Separate from the service, so that it can be tested.
add_library(guardian_settings STATIC
  daemon/files.c daemon/keys.c daemon/pin.c daemon/recovery.c daemon/settings.c)
target_include_directories(guardian_settings PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_settings PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_settings
  PUBLIC PkgConfig::GIO PkgConfig::SODIUM PRIVATE guardian_hardening)
# Without this, the user has to enter the minimum password length.
if(PWQUALITY_FOUND)
  target_compile_definitions(guardian_settings PRIVATE
    GUARDIAN_HAVE_PWQUALITY
    GUARDIAN_ARCHITECTURE="${CMAKE_LIBRARY_ARCHITECTURE}")
  target_link_libraries(guardian_settings PRIVATE PkgConfig::PWQUALITY)
endif()

add_executable(guardiand
  daemon/cameras.c daemon/inputs.c daemon/main.c daemon/monitor.c
  daemon/peripherals.c daemon/screen.c daemon/security.c daemon/volumes.c)
target_link_libraries(guardiand PRIVATE
  guardian_core guardian_token guardian_settings guardian_hardening
  PkgConfig::GIO PkgConfig::POLKIT PkgConfig::UDEV PkgConfig::FIDO)

add_executable(guardianctl ctl/main.c)
target_include_directories(guardianctl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(guardianctl PRIVATE guardian_hardening PkgConfig::GIO)

# Separate from the agent, so that it can be tested.
add_library(guardian_text STATIC agent/history.c agent/text.c)
target_include_directories(guardian_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(guardian_text
  PUBLIC PkgConfig::GIO PRIVATE guardian_hardening)

add_executable(guardian-agent agent/main.c)
target_link_libraries(guardian-agent
  PRIVATE guardian_core guardian_text guardian_hardening PkgConfig::GIO
  PkgConfig::GIO_UNIX)

# The icons of the application. The logo is the same as in the extension.
find_program(GLIB_COMPILE_RESOURCES_EXECUTABLE glib-compile-resources REQUIRED)
set(logo "${PROJECT_SOURCE_DIR}/extension/icons")
set(icons "${CMAKE_CURRENT_SOURCE_DIR}/app/icons")
set(resources "${CMAKE_CURRENT_BINARY_DIR}/settings-resources.c")
add_custom_command(OUTPUT "${resources}"
  COMMAND "${GLIB_COMPILE_RESOURCES_EXECUTABLE}" --generate-source
    "--sourcedir=${logo}" "--sourcedir=${icons}" "--target=${resources}"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/settings.gresource.xml"
  DEPENDS app/settings.gresource.xml "${logo}/guardian-symbolic.svg"
    "${icons}/guardian-key-symbolic.svg"
    "${icons}/guardian-key-file-symbolic.svg" VERBATIM)

# The help: the pages of the wiki, which is a submodule. Without it, the pages
# are opened in the browser.
set(help_directory "${CMAKE_CURRENT_BINARY_DIR}/help")
set(help_checksums "${CMAKE_CURRENT_BINARY_DIR}/help-checksums.c")
set(wiki "${PROJECT_SOURCE_DIR}/wiki")
add_executable(help-pages tool/help_pages.c)
target_link_libraries(help-pages PRIVATE guardian_hardening PkgConfig::GIO)
if(EXISTS "${wiki}/Home.md")
  file(GLOB wiki_pages CONFIGURE_DEPENDS "${wiki}/*.md")
  # The last arguments are the pages that the program opens.
  add_custom_command(OUTPUT "${help_checksums}"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${help_directory}"
    COMMAND help-pages "${wiki}" "${help_directory}" en "${help_checksums}"
      Are-You-Protected Back-to-the-Defaults Cameras Glossary Home
      Keyboards-and-Mice Memory-Keys Messages Recovery-Code Security-Keys When-the-Screen-Locks
    DEPENDS help-pages ${wiki_pages} VERBATIM)
  install(DIRECTORY "${help_directory}/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/guardian/help")
else()
  message(WARNING "The submodule wiki is missing. Building without the help.")
  file(CONFIGURE OUTPUT "${help_checksums}" CONTENT
"#include \"app/help_file.h\"
const struct guardian_help_checksum guardian_help_checksums[] = {{NULL, NULL}};
")
endif()

# Separate from the application, so that it can be tested.
add_library(guardian_help STATIC app/help_file.c)
target_include_directories(guardian_help PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_help PRIVATE _GNU_SOURCE
  GUARDIAN_HELP_DIR="${CMAKE_INSTALL_FULL_DATADIR}/guardian/help")
target_link_libraries(guardian_help
  PUBLIC PkgConfig::GIO PRIVATE guardian_hardening)

# The names in the about dialog.
set(authors "${PROJECT_SOURCE_DIR}/AUTHORS")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${authors}")
file(STRINGS "${authors}" names REGEX "^[^#]" ENCODING UTF-8)
set(GUARDIAN_AUTHORS "")
foreach(name IN LISTS names)
  if(name MATCHES "[\"\\]")
    message(FATAL_ERROR "AUTHORS: unexpected character in: ${name}")
  endif()
  string(APPEND GUARDIAN_AUTHORS "    \"${name}\",\n")
endforeach()
if(GUARDIAN_AUTHORS STREQUAL "")
  message(FATAL_ERROR "AUTHORS: no names")
endif()
configure_file(app/authors.h.in authors.h @ONLY)

add_executable(guardian-settings app/help.c app/main.c
  app/preview.c app/recovery.c "${help_checksums}" "${resources}")
# Required by the headers of the library.
target_compile_definitions(guardian-settings PRIVATE GCR_API_SUBJECT_TO_CHANGE)
target_include_directories(guardian-settings
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(guardian-settings
  PRIVATE guardian_camera guardian_help guardian_hardening PkgConfig::ADWAITA PkgConfig::GCR)

# Pictures from a camera. Separate, so that it can be tested.
add_library(guardian_camera STATIC camera/capture.c camera/frame.c)
target_include_directories(guardian_camera PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(guardian_camera PRIVATE _GNU_SOURCE)
target_link_libraries(guardian_camera PRIVATE guardian_hardening)

# A development tool, not installed.
add_executable(guardian-token tool/token.c)
target_link_libraries(guardian-token
  PRIVATE guardian_core guardian_token guardian_hardening)

add_executable(security-key-probe tool/security_key_probe.c)
target_compile_definitions(security-key-probe PRIVATE _GNU_SOURCE)
target_link_libraries(security-key-probe PRIVATE
  guardian_core guardian_hardening PkgConfig::FIDO PkgConfig::SODIUM)

foreach(program IN ITEMS guardiand guardian-agent guardianctl guardian-settings guardian-token)
  target_compile_definitions(${program} PRIVATE
    _GNU_SOURCE
    GUARDIAN_VERSION="${PROJECT_VERSION}"
    GUARDIAN_TEXT_DOMAIN="${PROJECT_NAME}"
    GUARDIAN_LOCALE_DIR="${CMAKE_INSTALL_FULL_LOCALEDIR}")
endforeach()
target_compile_definitions(guardian-agent PRIVATE
  GUARDIAN_MESSAGES_DIR="${CMAKE_INSTALL_FULL_DATADIR}/guardian/messages")

install(TARGETS guardiand guardian-agent
  RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
install(TARGETS guardianctl guardian-settings
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
