# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

add_executable(test_state test_state.c)
target_link_libraries(test_state PRIVATE guardian_core guardian_hardening)
add_test(NAME state COMMAND test_state)

add_executable(test_key_watch test_key_watch.c)
target_link_libraries(test_key_watch PRIVATE guardian_core guardian_hardening)
add_test(NAME key-watch COMMAND test_key_watch)

add_test(NAME credits COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/test_credits.sh"
  "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
set_tests_properties(credits PROPERTIES SKIP_RETURN_CODE 77)

add_test(NAME messages COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/test_messages.sh"
  "${PROJECT_SOURCE_DIR}/messages")

add_executable(test_text test_text.c)
target_link_libraries(test_text PRIVATE guardian_text guardian_hardening)
add_test(NAME text COMMAND test_text)

add_executable(test_history test_history.c)
target_link_libraries(test_history PRIVATE guardian_text guardian_hardening)
add_test(NAME history COMMAND test_history)

add_executable(test_question test_question.c)
target_link_libraries(test_question PRIVATE guardian_core guardian_hardening)
add_test(NAME question COMMAND test_question)

add_executable(test_camera_picture test_camera_picture.c)
target_compile_definitions(test_camera_picture PRIVATE _GNU_SOURCE)
target_link_libraries(test_camera_picture PRIVATE guardian_camera guardian_hardening)
add_test(NAME camera-picture COMMAND test_camera_picture)

add_executable(test_switch test_switch.c)
target_link_libraries(test_switch PRIVATE guardian_core guardian_hardening)
add_test(NAME switch COMMAND test_switch)

add_executable(test_token test_token.c)
target_compile_definitions(test_token PRIVATE _GNU_SOURCE)
target_link_libraries(test_token PRIVATE guardian_token guardian_hardening)
add_test(NAME token COMMAND test_token)
set_tests_properties(token PROPERTIES TIMEOUT 120)

add_executable(test_settings test_settings.c)
target_compile_definitions(test_settings PRIVATE _GNU_SOURCE)
target_link_libraries(test_settings PRIVATE guardian_settings guardian_hardening)
add_test(NAME settings COMMAND test_settings)

add_executable(test_recovery test_recovery.c)
target_compile_definitions(test_recovery PRIVATE _GNU_SOURCE)
target_link_libraries(test_recovery PRIVATE guardian_settings guardian_hardening)
add_test(NAME recovery COMMAND test_recovery)

add_executable(test_pin test_pin.c)
target_compile_definitions(test_pin PRIVATE _GNU_SOURCE)
target_link_libraries(test_pin PRIVATE guardian_settings guardian_hardening)
add_test(NAME pin COMMAND test_pin)

add_test(NAME help-pages COMMAND sh
  "${CMAKE_CURRENT_SOURCE_DIR}/test_help_pages.sh" $<TARGET_FILE:help-pages>)
add_executable(test_help_file test_help_file.c)
target_compile_definitions(test_help_file PRIVATE _GNU_SOURCE)
target_link_libraries(test_help_file PRIVATE guardian_help guardian_hardening)
add_test(NAME help-file COMMAND test_help_file)

add_executable(fake_session_manager fake_session_manager.c)
target_link_libraries(fake_session_manager
  PRIVATE guardian_hardening PkgConfig::GIO)

add_executable(fake_idle_monitor fake_idle_monitor.c)
target_link_libraries(fake_idle_monitor
  PRIVATE guardian_hardening PkgConfig::GIO)

find_program(DBUS_RUN_SESSION_EXECUTABLE dbus-run-session REQUIRED)
foreach(name IN ITEMS service cameras inputs switch stopped lock_failed idle)
  add_test(NAME ${name}-run COMMAND "${DBUS_RUN_SESSION_EXECUTABLE}" --
    sh "${CMAKE_CURRENT_SOURCE_DIR}/test_${name}.sh"
    $<TARGET_FILE:guardiand> $<TARGET_FILE:guardianctl>
    "${PROJECT_SOURCE_DIR}/data/guardian-stopped")
  set_tests_properties(${name}-run PROPERTIES TIMEOUT 60)
endforeach()

add_test(NAME daemon-version COMMAND guardiand --version)
set_tests_properties(daemon-version PROPERTIES
  PASS_REGULAR_EXPRESSION "^guardiand ${PROJECT_VERSION}")

add_test(NAME daemon-rejects-unknown COMMAND guardiand --no-such-option)
set_tests_properties(daemon-rejects-unknown PROPERTIES WILL_FAIL ON)

find_program(READELF_EXECUTABLE NAMES readelf REQUIRED)
foreach(program IN ITEMS
    guardiand guardian-agent guardianctl guardian-settings guardian-token
    security-key-probe)
  add_test(NAME no-key-reset-${program} COMMAND "${CMAKE_COMMAND}"
    -DREADELF=${READELF_EXECUTABLE} -DBINARY=$<TARGET_FILE:${program}>
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_key_reset.cmake")
endforeach()
if(NOT GUARDIAN_SANITIZE)
  add_test(NAME hardening COMMAND "${CMAKE_COMMAND}"
    -DREADELF=${READELF_EXECUTABLE} -DBINARY=$<TARGET_FILE:guardiand>
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_hardening.cmake")
endif()
