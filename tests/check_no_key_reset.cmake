# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Guardian must never reset or reconfigure a security key: its owner uses it for
# many other things. This fails if a program uses a libfido2 function that can
# do so, or runs the tool that can. Do not weaken it.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C "${READELF}" -sW "${BINARY}"
  OUTPUT_VARIABLE symbols COMMAND_ERROR_IS_FATAL ANY)

string(CONCAT forbidden
  "fido_dev_(reset|set_pin|enable_entattest|toggle_always_uv|force_pin_change"
  "|set_pin_minlen[a-z_]*|largeblob_(set|remove)[a-z_]*)"
  "|fido_credman_(del|set)[a-z_]*"
  "|fido_bio_dev_(enroll|set)[a-z_]*")
if(symbols MATCHES "${forbidden}")
  message(FATAL_ERROR "Forbidden function: ${CMAKE_MATCH_0}")
endif()

file(STRINGS "${BINARY}" commands REGEX "fido2-token|ykman")
if(commands)
  message(FATAL_ERROR "Forbidden command: ${commands}")
endif()
