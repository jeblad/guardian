# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

find_package(Gettext REQUIRED)
find_program(XGETTEXT_EXECUTABLE xgettext REQUIRED)

file(STRINGS LINGUAS languages REGEX "^[^#]")
set(pot "${CMAKE_CURRENT_SOURCE_DIR}/${PROJECT_NAME}.pot")
set(catalogs)
set(merge_commands)

foreach(lang IN LISTS languages)
  set(po "${CMAKE_CURRENT_SOURCE_DIR}/${lang}.po")
  set(mo "${CMAKE_CURRENT_BINARY_DIR}/${lang}.mo")
  add_custom_command(OUTPUT "${mo}"
    COMMAND "${GETTEXT_MSGFMT_EXECUTABLE}" --check -o "${mo}" "${po}"
    DEPENDS "${po}" VERBATIM)
  install(FILES "${mo}"
    DESTINATION "${CMAKE_INSTALL_LOCALEDIR}/${lang}/LC_MESSAGES"
    RENAME "${PROJECT_NAME}.mo")
  list(APPEND catalogs "${mo}")
  list(APPEND merge_commands
    COMMAND "${GETTEXT_MSGMERGE_EXECUTABLE}" --update --backup=none "${po}" "${pot}")
endforeach()

add_custom_target(translations ALL DEPENDS ${catalogs})

# Run by hand after changing translatable text. It edits files in po/.
add_custom_target(update-po
  COMMAND "${XGETTEXT_EXECUTABLE}" --from-code=UTF-8 --language=C --keyword=_ --keyword=N_
    --add-comments=TRANSLATORS --package-name=${PROJECT_NAME}
    --files-from=po/POTFILES.in --output=${pot}
  COMMAND "${XGETTEXT_EXECUTABLE}" --from-code=UTF-8 --language=JavaScript
    --keyword=_ --add-comments=TRANSLATORS --package-name=${PROJECT_NAME}
    --join-existing --output=${pot} extension/switch.js
  ${merge_commands}
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
