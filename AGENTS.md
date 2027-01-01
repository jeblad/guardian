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
- **The account password must always unlock the machine, exactly as it does without Guardian.** It stands in for the recovery code (PUK) while this is being built. Nothing may refuse, delay or reinterpret it, also when Guardian has failed, since John could otherwise be locked out. Only John decides when this ends.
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

## Words and help

The settings window has short texts only. Concepts are explained on help pages in the same window, with Back and Forward in the title bar and no sidebar. This follows gAudit (`github.com/jeblad/gaudit`).

- **Why it is done this way:** people do not like to ask for help, so the program must not make them do it. It invites them to explore instead, and while they explore, they learn why things are as they are. There is therefore no "Help" button or row.
- **Exploring must be safe.** Back and Forward never move, and what a click cannot undo is said before the click. Readers arrive at any page in any order, so each page must make sense by itself.
- **The explanation is where the question arises.** The user should not have to look for it: "Read more" in the description of the group, and the meaning of a difficult word when the pointer is over it.
- The build turns the pages into files of their own (`src/tool/help_pages.c`), installed beside the program. Only their checksums are compiled in. A page that has been changed since is never shown; the wiki is opened in the browser instead.
- The build stops at a link to a page or term that does not exist, and at Markdown that is not supported.
- The pages are the GitHub wiki of the project, `github.com/jeblad/guardian.wiki.git`, which is the submodule `wiki/`. It is fetched over https, so that anyone can clone it, and John pushes over SSH with a local push URL. What is written in `wiki/` is a draft until it is pushed. Changes made on GitHub are fetched with `git -C wiki pull`.
- **The reader** is an ordinary user, or the one in the family who looks after the computers. The tone takes them seriously and never talks down. Much of what Guardian does can seem frightening, so a page answers the worry first, and then explains why.
- **Write for people:** flowing prose that explains how things hang together, not a row of statements. Plain is never vague, and each term means one thing.
- **A text is read in order.** Every sentence must be true and not misleading with only the text before it as context. A reservation belongs in the sentence it concerns.
- **Only what works today.** Say so where something is missing. Check every claim against the code, also after the language has been revised by a person or another AI.
- **What cannot be undone** is said before the step, never after.
- **No implementation details that can change.** Do not tell what choices such as Fast, Normal and Slow are in seconds, neither in the help nor in the specification. Such numbers must be maintained, and are only defined in the code.
- **The glossary settles the words.** Each entry has a key that is the same in every language (`<!-- term: security-key -->`). Words shared with gAudit mean the same in both.
- **One landing page for each group**, opened by its "Read more". It is about the problem that the group is there to solve, not about the controls. What can be settled in a sentence or two is settled there. Problems that need more, or that are not visible in the group, have secondary pages that the landing page links to, such as "What Guardian Stores".
- **Short texts in the program:** every group has a description of one or two lines. Links to help pages are "Read more" at the end of it. Rows never lead to a help page, and an arrow on a row means something else, such as a dialog.
- **American English** in all texts: color, behavior, center, recognize, canceled.
- **Markdown in the pages:** `##` and `###` headings, paragraphs, lists of at most two levels, code, bold, italics, `[[Label|Page]]`, `[[label|Glossary#key]]` and links with http or https. No `#` heading, tables, images, block quotes or HTML, except the comments in the glossary.

## Build and test

    cmake --preset default
    cmake --build --preset default
    ctest --preset default

Use the `sanitize` preset for the same steps with address and undefined behavior sanitizers. The presets limit the number of parallel jobs; do not override this.

After changing translatable text, run `cmake --build --preset default --target update-po` and update the files in `po/`.

Tests are small, hand-written programs, one per clear execution path. No test framework.

## Credits

Credit is a courtesy to those who contribute, and often the only thing they get in return. It must therefore be visible, and complete.

- **Code, texts, documentation and ideas:** `AUTHORS`, one name per line. The build puts the names in the about dialog, so they are written in one place only.
- **Translations:** the entry `translator-credits` in each file in `po/`, one name per line.
- **Names are added, never removed or replaced.** The test `credits` fails if the author of a commit is missing in `AUTHORS`, or if a name has disappeared from `translator-credits`. Use `.mailmap` when somebody changes their name. People who contribute without a commit of their own are added by hand.
- **AI tools are never listed in `AUTHORS` or `translator-credits`.** That could be read as a claim that they hold copyright. They are named under "Acknowledgements" in `README.md` instead, by family name without a version.

## Commit messages

Use semantic commit messages (Conventional Commits): `type(scope): description`, in English and the imperative mood, without a final period.

- Types: `feat`, `fix`, `docs`, `test`, `refactor`, `build`, `chore`.
- Scopes, when useful: `daemon`, `token`, `settings`, `ctl`, `agent`, `spec`, `po`.
- Mark incompatible changes with `!` and a `BREAKING CHANGE:` footer.
- John makes all commits himself. Only draft the message.
