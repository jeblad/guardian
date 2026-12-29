# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Compiler and linker hardening, applied to every target that links
# guardian_hardening. Flags that the compiler does not support are skipped, and
# the "hardening" test checks the properties of the finished binary.
include(CheckCCompilerFlag)
include(CheckPIESupported)

check_pie_supported(LANGUAGES C)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_library(guardian_hardening INTERFACE)

function(guardian_add_flag flag)
  string(MAKE_C_IDENTIFIER "HAVE${flag}" var)
  check_c_compiler_flag("${flag}" ${var})
  if(${var})
    target_compile_options(guardian_hardening INTERFACE "${flag}")
  endif()
endfunction()

foreach(flag IN ITEMS
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
    -Wformat=2 -Wformat-security -Wundef -Wvla -Wcast-qual -Wwrite-strings
    -Wstrict-prototypes -Wmissing-prototypes -Wimplicit-fallthrough
    -Wswitch-enum -Wnull-dereference
    -fstack-protector-strong -fstack-clash-protection -fcf-protection=full
    -ftrivial-auto-var-init=zero -fzero-call-used-regs=used-gpr
    -fstrict-flex-arrays=3 -fno-delete-null-pointer-checks
    -fno-strict-overflow -fno-strict-aliasing)
  guardian_add_flag("${flag}")
endforeach()

if(GUARDIAN_WERROR)
  target_compile_options(guardian_hardening INTERFACE -Werror)
endif()

if(GUARDIAN_SANITIZE)
  # Source fortification hides errors from the address sanitizer.
  target_compile_options(guardian_hardening INTERFACE
    -U_FORTIFY_SOURCE -fsanitize=address,undefined -fno-sanitize-recover=all
    -fno-omit-frame-pointer)
  target_link_options(guardian_hardening INTERFACE -fsanitize=address,undefined)
else()
  target_compile_options(guardian_hardening INTERFACE
    -U_FORTIFY_SOURCE "$<$<NOT:$<CONFIG:Debug>>:-D_FORTIFY_SOURCE=3>")
endif()

target_link_options(guardian_hardening INTERFACE
  LINKER:-z,relro LINKER:-z,now LINKER:-z,noexecstack LINKER:-z,separate-code)
