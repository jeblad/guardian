# Guardian

Guardian aims to protect a workstation against unwanted access by someone who is physically present, from a nosy coworker to an intruder. It keeps the session open while the user is there, and locks the machine when the user leaves.

**Status:** experimental. The only working part locks the screen when a memory stick or security key is removed.

The design is described in the [specification](docs/specification.md), which is a draft.

## Building

The first target is Ubuntu 26.10 with GNOME. You need GCC, CMake 3.28 or later, Ninja, binutils, gettext, pkg-config, libsodium, libfido2, libudev, GLib, GTK 4, libadwaita, gcr 4, polkit and D-Bus. With libpwquality, Guardian can also suggest the minimum password length of the system.

The help pages are the [wiki](https://github.com/jeblad/guardian/wiki), which is a submodule. Without it, Guardian is built without the help, and opens the pages in the browser.

```sh
git submodule update --init
cmake --preset default
cmake --build --preset default
ctest --preset default
```

## Programs

- `guardiand` is the service. It watches the keys, locks the screen, and is the only program that reads and writes the settings.
- `guardian-settings` is the settings application for GNOME. It needs no privileges itself.
- `guardianctl` does the same from the command line. It can also change how long the normal times for locking are, with `guardianctl set hard-lock-normal SECONDS` and `guardianctl set answer-normal SECONDS`.
- The extension for GNOME Shell in `extension/` turns Guardian on and off from the quick settings, and shows the question that comes before soft locking. Without it, the question is shown in the message center. Install the packages `fortune-mod` and `fortunes` to get more varied messages. Languages without a package for `fortune` can have a file in `messages/`.
- `guardian-agent` shows messages in the message center, and asks if you are there before soft locking. It runs in the user's session.

## Memory keys

A memory key is a memory stick with a 16 MiB file made by Guardian. The rest of the stick can be used as before. You can register several keys. The screen is locked when the last connected key has been removed, so do not leave a spare key in the machine.

A memory key is an ordinary memory stick to the rest of the system, and should be ejected before it is removed. This is easy to forget when you take it with you every time you leave. Guardian only reads from the stick when it is inserted, so its own file is safe. The risk is to other files that have just been saved to the stick, for up to about half a minute, and the system may complain that the stick was not removed properly.

If you do not use the stick for anything else, click on the key in the settings, and then on the button beside the trash can, and choose **Only a key**. Guardian then ejects it as soon as it has been checked, and you can pull it out at any time. The session is held open until you do. Click on the stick in the file manager if you need the files on it; eject it yourself afterwards. From the command line:

```sh
guardianctl only-key ID on
```

If the service is restarted while such a stick is inserted, insert it again.

## Security keys

A security key is a FIDO2 or U2F hardware key. Guardian stores nothing on it, and never resets it or changes its PIN. A key can be registered with only a touch, even if it has a PIN. If it has a PIN, the settings application asks for it in a dialog that belongs to the desktop; leave it empty to register with only a touch. From the command line:

```sh
guardianctl devices
guardianctl --pin add /dev/hidrawN "Blue key"
```

The future login has one field for both PINs and passwords, so Guardian must be able to tell them apart. A PIN is therefore only accepted if it is shorter than the minimum password length, or if you choose check bits, which store four bits of a hash of the PIN.

A wrong PIN uses up one of the attempts of the key, which blocks itself after eight wrong PINs in a row. Guardian refuses to send a PIN when fewer than four attempts remain.

## Recovery code

A recovery code is for logging in when your keys are lost. It is shown only once, and Guardian stores only a hash of it. It has no use yet, since Guardian does not handle the login.

## Trying it from a terminal

This needs no installation and no privileges. Start each program in a terminal of its own:

```sh
mkdir -p -m 700 build/state
build/default/src/guardiand --session-bus --state-dir build/state --dry-run
build/default/src/guardian-agent --session-bus
build/default/src/guardian-settings --session-bus --debug
```

Leave out `--dry-run` to lock the screen for real. Unlock it with your normal password. In this mode, the service can be stopped by anyone with access to the open session, and changes do not require a password.

The extension is installed on its own, for all users. Log out and in again afterwards, and turn it on:

```sh
sudo cmake --install build/default --component extension
gnome-extensions enable guardian@jeblad.github.io
```

A copy in `~/.local/share/gnome-shell/extensions` is used instead of this one, and must be removed.

To test without memory sticks, add `--simulate-drives DIRECTORY` to the service. Each directory in it then counts as a memory stick. With `--simulate-security-keys DIRECTORY`, each file counts as a security key with the PIN 1234. With `--simulate-cameras DIRECTORY`, each file counts as a camera, which is recognized by the contents of the file and shows a moving pattern. If the file is executable, the privacy shutter of the camera is closed. With `--simulate-inputs DIRECTORY`, each file counts as a keyboard or mouse. Its contents must end with `:keyboard`, `:mouse` or `:keyboard+mouse`.

## Installing the packages

Only do this in a virtual machine for now. The service then runs as root, and every change requires the user's password.

```sh
tools/build-deb.sh
sudo apt install ./build/deb/guardian_*.deb ./build/deb/guardian-settings_*.deb
```

Log out and in again, and open Guardian to register a key. Nothing is locked before that. The extension is turned on by each user:

```sh
gnome-extensions enable guardian@jeblad.github.io
```

- `guardian` contains the service, the messages, `guardianctl` and the extension.
- `guardian-settings` contains the settings application.

`sudo apt purge guardian` also deletes the settings and the list of registered keys. The keys themselves are not changed.

## Translations

Translations are in `po/`. To add a language, add its code to `po/LINGUAS` and create the file from `po/guardian.pot` with `msginit`. Add your name to the entry `translator-credits`, below those who are already there. It is shown in the about dialog.

## License

Copyright © 2026 John Erling Blad. Licensed under the GNU General Public License, version 3 only (`GPL-3.0-only`). See [LICENSE](LICENSE).

## Acknowledgements

Thank you to everyone who has contributed. Their names are in [AUTHORS](AUTHORS), and those of the translators are in the translations. Both are shown under "Credits" in the about dialog.

Created with assistance from AI tools (Gemini and Claude Opus) across all parts of this work. This project was developed independently, with no external financial or institutional support other than the AI tools mentioned.
