# Guardian

Guardian aims to protect a workstation against unwanted access by someone who is physically present, from a nosy coworker to an intruder. It keeps the session open while the user is there, and locks the machine when the user leaves.

**Status:** early skeleton. It does not protect anything yet.

The design is described in the [specification](continuous_authentication_and_workstation_security_specification.md), which is a draft.

## Building

The first target is Ubuntu 26.10 with GNOME. You need GCC, CMake 3.28 or later, Ninja, binutils, gettext, pkg-config, libsodium and GLib.

```sh
cmake --preset default
cmake --build --preset default
ctest --preset default
```

## Translations

Translations are in `po/`. To add a language, add its code to `po/LINGUAS` and create the file from `po/guardian.pot` with `msginit`.

## License

Copyright © 2026 John Erling Blad. Licensed under the GNU General Public License, version 3 only (`GPL-3.0-only`). See [LICENSE](LICENSE).

## Acknowledgements

Created with assistance from AI tools (Gemini and Claude Opus) across all parts of this work. This project was developed independently, with no external financial or institutional support other than the AI tools mentioned.
