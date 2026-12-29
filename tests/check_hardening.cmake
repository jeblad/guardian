# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Checks the finished binary, not the flags we asked for.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C "${READELF}" -hldW "${BINARY}"
  OUTPUT_VARIABLE elf COMMAND_ERROR_IS_FATAL ANY)

function(require name pattern)
  if(NOT elf MATCHES "${pattern}")
    message(SEND_ERROR "Missing: ${name}")
  endif()
endfunction()

require("position independent executable" "Type:[ ]+DYN")
require("read-only relocations" "GNU_RELRO")
require("immediate binding" "BIND_NOW|FLAGS_1[^\n]*NOW")
require("non-executable stack" "GNU_STACK[^\n]* RW ")
if(elf MATCHES "LOAD[^\n]* RWE ")
  message(SEND_ERROR "A segment is both writable and executable")
endif()
