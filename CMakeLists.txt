# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

cmake_minimum_required(VERSION 3.28)
project(guardian VERSION 0.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CTest)

option(GUARDIAN_WERROR "Treat compiler warnings as errors" ON)
option(GUARDIAN_SANITIZE "Build with address and undefined behavior sanitizers" OFF)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/Hardening.cmake)

add_subdirectory(src)
add_subdirectory(data)
add_subdirectory(extension)
add_subdirectory(messages)
add_subdirectory(po)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
