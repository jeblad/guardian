# Guardian: project conventions

- The specification is `docs/specification.md`. It is a draft, not authoritative. Question it, and point out gaps instead of filling them silently.
- Background notes and concepts are also in `docs/`. They record discussions. Where they differ from the specification, the specification applies.
- Scope: defense of a workstation during physical intrusion. Network attacks are out of scope.
- C17, CMake and CTest. First target: Ubuntu 26.10 with GNOME.
- Oldest version to support: Ubuntu 26.04 LTS with GNOME 50. It has not been tested yet, so `shell-version` in `extension/metadata.json` lists only 51 until it has.
- License: `GPL-3.0-only`. Every source file starts with the two SPDX lines used in the existing files. Check that new dependencies are compatible.
- All project files are in English. User-visible text goes through gettext (`_()`).
- The first localization is Norwegian Bokmål (`nb`), in moderate Bokmål: "maskinen", not "maskina"; "boken", not "boka".

## Limits while the project is experimental

- On a real machine, Guardian only locks the screen. No changes to login or PAM, no logout, no suspend, no discarding of keys, no USB blocking.
- Try anything beyond that in a virtual machine (GNOME Boxes) first. John decides when it is stable enough to move out of it.
- Use `guardiand --session-bus --dry-run` when testing, so that the screen is not locked by surprise. Install the system service only in a virtual machine.

## Structure

- `guardiand` does the work and owns all protected files. Other programs run without privileges and only talk to it over D-Bus.
- `guardian-agent` shows all messages, since the service has no access to the session. Each kind of message has its own slot, is replaced rather than repeated, and is withdrawn when it is no longer true.
- Hard locking will have several triggers. Memory keys are the first.
- The service checks every value it receives, and asks polkit before every change. Never cache the authorization.

## Security keys: absolute rule

**Guardian must never reset or reconfigure a security key (FIDO2/U2F).** People use these keys for many other things, and a reset destroys all of it for good.

- Never reset a key, set or change its PIN, delete or change credentials, or change its configuration. This also applies to tests, tools, scripts and commands suggested to the user.
- Store nothing on the key: create only non-discoverable credentials.
- Never use up the PIN attempts. Do not retry a PIN automatically, and do not send one when few attempts remain, since the key blocks itself after too many errors.
- `tests/check_no_key_reset.cmake` fails if a program uses such functions. Do not weaken it.

## Security rules for the code

- Fail closed. Unknown states, errors and missing input mean locked. The locked state has the value zero.
- Link every target with `guardian_hardening`. Do not silence a warning without a comment explaining why.
- Treat everything from USB, the camera and other processes as hostile: check lengths and ranges before use.
- Keep privileged code small, and keep image processing and the user interface out of it.
- Wipe secrets with `sodium_memzero()` or `explicit_bzero()`. Never log keystrokes, secrets or biometric data.
- Use established cryptographic libraries, never home-made algorithms.

## Build and test

    cmake --preset default
    cmake --build --preset default
    ctest --preset default

Use the `sanitize` preset for the same steps with address and undefined behavior sanitizers. The presets limit the number of parallel jobs; do not override this.

After changing translatable text, run `cmake --build --preset default --target update-po` and update the files in `po/`.

Tests are small, hand-written programs, one per clear execution path. No test framework.

## Commit messages

Use semantic commit messages (Conventional Commits): `type(scope): description`, in English and the imperative mood, without a final period.

- Types: `feat`, `fix`, `docs`, `test`, `refactor`, `build`, `chore`.
- Scopes, when useful: `daemon`, `token`, `settings`, `ctl`, `agent`, `spec`, `po`.
- Mark incompatible changes with `!` and a `BREAKING CHANGE:` footer.
- John makes all commits himself. Only draft the message.
