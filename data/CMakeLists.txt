# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

configure_file(guardiand.service.in guardiand.service @ONLY)
configure_file(io.github.jeblad.Guardian.Agent.desktop.in
  io.github.jeblad.Guardian.Agent.desktop @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/io.github.jeblad.Guardian.Agent.desktop"
  DESTINATION "${CMAKE_INSTALL_FULL_SYSCONFDIR}/xdg/autostart")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/guardiand.service"
  DESTINATION lib/systemd/system)
install(PROGRAMS guardian-stopped DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
install(FILES io.github.jeblad.Guardian.conf
  DESTINATION "${CMAKE_INSTALL_DATADIR}/dbus-1/system.d")
install(FILES io.github.jeblad.Guardian.Settings.desktop
  DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES io.github.jeblad.guardian.policy
  DESTINATION "${CMAKE_INSTALL_DATADIR}/polkit-1/actions")
