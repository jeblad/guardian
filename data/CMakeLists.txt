# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

configure_file(guardian-session.service.in guardian-session.service @ONLY)
# systemd looks here for both /usr/local and ~/.local.
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/guardian-session.service"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/systemd/user")
