# Guardian

Guardian aims to protect a workstation against unwanted access by someone who is physically present, from a nosy coworker to an intruder. It keeps the session open while the user is there, and locks the machine when the user leaves.

**Status:** experimental. The only working part locks the screen when a memory stick used as a key is removed.

The design is described in the [specification](continuous_authentication_and_workstation_security_specification.md), which is a draft.

## Building

The first target is Ubuntu 26.10 with GNOME. You need GCC, CMake 3.28 or later, Ninja, binutils, gettext, pkg-config, libsodium, GLib, polkit and D-Bus.

```sh
cmake --preset default
cmake --build --preset default
ctest --preset default
```

## Programs

- `guardiand` is the service. It watches the key, locks the screen, and is the only program that reads and writes the settings.
- `guardianctl` shows and changes the settings through the service. It needs no privileges itself.
- `guardian-token` enrolls memory sticks during development.

## Trying it from a terminal

This needs no installation and no privileges. Replace `STICK` with the directory where the memory stick is mounted. Enrolling creates one 64 MiB file on it and leaves the rest alone.

```sh
mkdir -p -m 700 build/state
build/default/src/guardian-token enroll STICK/guardian.key build/state/key.state
build/default/src/guardiand --session-bus --state-dir build/state --dry-run
```

In another terminal:

```sh
build/default/src/guardianctl --session-bus set key-file STICK/guardian.key
build/default/src/guardianctl --session-bus set grace 7
build/default/src/guardianctl --session-bus status
```

Leave out `--dry-run` to lock the screen for real. Unlock it with your normal password. In this mode, the service can be stopped by anyone with access to the open session, and changes do not require a password.

## Running it as a system service

Only do this in a virtual machine for now. The service then runs as root, and every change requires the user's password.

```sh
cmake --preset system
cmake --build --preset system
sudo cmake --install build/system
sudo systemctl daemon-reload
sudo systemctl enable --now guardiand.service
```

## Translations

Translations are in `po/`. To add a language, add its code to `po/LINGUAS` and create the file from `po/guardian.pot` with `msginit`.

## License

Copyright © 2026 John Erling Blad. Licensed under the GNU General Public License, version 3 only (`GPL-3.0-only`). See [LICENSE](LICENSE).

## Acknowledgements

Created with assistance from AI tools (Gemini and Claude Opus) across all parts of this work. This project was developed independently, with no external financial or institutional support other than the AI tools mentioned.
