# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

add_executable(test_state test_state.c)
target_link_libraries(test_state PRIVATE guardian_core guardian_hardening)
add_test(NAME state COMMAND test_state)

add_executable(test_key_watch test_key_watch.c)
target_link_libraries(test_key_watch PRIVATE guardian_core guardian_hardening)
add_test(NAME key-watch COMMAND test_key_watch)

add_executable(test_token test_token.c)
target_compile_definitions(test_token PRIVATE _GNU_SOURCE)
target_link_libraries(test_token PRIVATE guardian_token guardian_hardening)
add_test(NAME token COMMAND test_token)
set_tests_properties(token PROPERTIES TIMEOUT 120)

add_test(NAME daemon-version COMMAND guardiand --version)
set_tests_properties(daemon-version PROPERTIES
  PASS_REGULAR_EXPRESSION "^guardiand ${PROJECT_VERSION}")

add_test(NAME daemon-rejects-unknown COMMAND guardiand --no-such-option)
add_test(NAME daemon-not-ready COMMAND guardiand)
set_tests_properties(daemon-rejects-unknown daemon-not-ready PROPERTIES WILL_FAIL ON)

find_program(READELF_EXECUTABLE NAMES readelf REQUIRED)
if(NOT GUARDIAN_SANITIZE)
  add_test(NAME hardening COMMAND "${CMAKE_COMMAND}"
    -DREADELF=${READELF_EXECUTABLE} -DBINARY=$<TARGET_FILE:guardiand>
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_hardening.cmake")
endif()
