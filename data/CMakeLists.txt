# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

configure_file(guardiand.service.in guardiand.service @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/guardiand.service"
  DESTINATION lib/systemd/system)
install(FILES io.github.jeblad.Guardian.conf
  DESTINATION "${CMAKE_INSTALL_DATADIR}/dbus-1/system.d")
install(FILES io.github.jeblad.guardian.policy
  DESTINATION "${CMAKE_INSTALL_DATADIR}/polkit-1/actions")
