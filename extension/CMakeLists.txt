# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Installed for all users. Each user turns it on.
set(directory
  "${CMAKE_INSTALL_DATADIR}/gnome-shell/extensions/guardian@jeblad.github.io")
install(FILES extension.js inputs.js switch.js metadata.json stylesheet.css
  DESTINATION "${directory}"
  COMPONENT extension)
install(FILES icons/guardian-symbolic.svg DESTINATION "${directory}/icons"
  COMPONENT extension)
