# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Installed for all users. Each user turns it on.
install(FILES extension.js metadata.json stylesheet.css
  DESTINATION "${CMAKE_INSTALL_DATADIR}/gnome-shell/extensions/guardian@jeblad.github.io")
