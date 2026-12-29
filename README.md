# Guardian

Guardian aims to protect a workstation against unwanted access by someone who is physically present, from a nosy coworker to an intruder. It keeps the session open while the user is there, and locks the machine when the user leaves.

**Status:** experimental. The only working part locks the screen when a memory stick used as a key is removed. It runs as the user, and can be stopped by anyone with access to the open session.

The design is described in the [specification](continuous_authentication_and_workstation_security_specification.md), which is a draft.

## Building

The first target is Ubuntu 26.10 with GNOME. You need GCC, CMake 3.28 or later, Ninja, binutils, gettext, pkg-config, libsodium and GLib.

```sh
cmake --preset default
cmake --build --preset default
ctest --preset default
```

## Locking the screen when a memory stick is removed

Build and install for the current user:

```sh
cmake --preset user
cmake --build --preset user
cmake --install build/user
```

Enroll the stick. Replace `STICK` with the directory where it is mounted. This creates one 64 MiB file and leaves the rest of the stick alone.

```sh
mkdir -p -m 700 ~/.local/state/guardian
mkdir -p ~/.config/guardian
build/user/src/guardian-token enroll STICK/guardian.key ~/.local/state/guardian/key.state
echo 'GUARDIAN_KEY_FILE="STICK/guardian.key"' > ~/.config/guardian/session.conf
```

Start the service, now and at every login:

```sh
systemctl --user daemon-reload
systemctl --user enable --now guardian-session.service
```

The screen locks 7 seconds after the stick has been removed. Unlock it with your normal password. To turn it off, run `systemctl --user disable --now guardian-session.service`.

## Translations

Translations are in `po/`. To add a language, add its code to `po/LINGUAS` and create the file from `po/guardian.pot` with `msginit`.

## License

Copyright © 2026 John Erling Blad. Licensed under the GNU General Public License, version 3 only (`GPL-3.0-only`). See [LICENSE](LICENSE).

## Acknowledgements

Created with assistance from AI tools (Gemini and Claude Opus) across all parts of this work. This project was developed independently, with no external financial or institutional support other than the AI tools mentioned.
