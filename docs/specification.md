# Technical Specification: Continuous Authentication and Workstation Security

> **Purpose:** This specification defines the architecture, security rules and state machine for a system providing continuous authentication, physical access control and visual privacy protection on a workstation. It is a starting point for further architectural work, not a finished requirements specification.

> **Status: draft, not authoritative.** This document is a summary of a discussion with an AI model (Gemini). It has not been proofread or verified, and may contain errors, gaps and contradictions. Later AI-assisted edits and reviews do not constitute verification of its correctness. Do not implement it literally; question and check each requirement first.
>
> **Scope:** Defense of a workstation against unwanted access during a physical intrusion. Defense against network attacks, the purpose of the machine, and the reasons for defending it are out of scope.
>
> **Main threats:** (1) A nosy coworker who uses the machine as soon as the user steps away. (2) An intruder who forces the user away from the machine to prevent it from locking and discarding its disk key. Complete protection is not a goal; the aim is that an attacker does not have time to gain control.

---

## 1. General Principles

1. **Low friction, high security:** The user shall remain logged in during low keyboard/mouse activity (e.g. reading) as long as physical presence is confirmed, while the machine locks quickly when the user leaves.
2. **Separation of authentication and presence:** Strong authentication (key + PIN or password, or a long PUK) is used to open the session. Presence (the user's face or the inserted key) and, in camera-less mode, input activity only keep an open session open. They never unlock the machine. Section 2 explains the difference.
3. **Fail-closed:** In the event of a crash, process tampering, a missing camera or a security rule violation, the system shall always fail to a locked state.
4. **Privacy (ephemeral biometrics):** Unless the user turns on "Store biometrics" for the camera (section 2), the face reference (embedding) is created only at login, stored exclusively in volatile memory (RAM), and deleted immediately on every transition to the locked state and on logout. Methods that must learn over a long time, such as recognizing the user by typing (section 2.10), need a stored model. Such a model is biometric data: it is only created when the user turns the method on, it is encrypted, and what was typed cannot be recreated from it.
5. **Low resource usage:** Continuous monitoring shall use lightweight tracking (bounding box / landmarks / eye movement). Heavier operations (face recognition and liveness checks) run only in response to events.
6. **Improve, do not dictate:** The system shall improve the situation the user is in, using the equipment the user already has. It shall not require the user to work in a specific way.

---

## 2. Login, Presence and Locking

The rest of this document builds on the difference between knowing *who* the user is and knowing that *somebody* is there:

* **User verification** tells who it is. It is required to open the machine, and comes from one of these:
  * a security key and its PIN
  * a memory key, or a security key without a PIN, and the password of the account
  * the PUK
  * possibly a stored face and the password of the account (not decided, see section 8)
* **User presence** and **liveness** are in practice much the same: somebody is there, and is alive. Examples are a touch on the security key, a key that is inserted, and a click on the notice. They keep an earlier verification alive, but can never replace it.
* **The user must be verified again** when the verification is lost. There are two ways to lose it, and the machine locks in both:
  * **User away:** There is no longer any sign of presence, or the key has been removed.
  * **User unknown:** Somebody is there, but it may be someone else. A method such as recognizing the user by typing (section 2.10), or the face of another person, can cause this. A sign of presence cannot prevent it, since anyone can give one.

**Stored biometrics.** What a method can show depends on whether it has something stored to compare with:

| Method | Nothing stored | Stored, if the user turns it on |
|---|---|---|
| **Camera** | The face is followed from when the machine was unlocked. This is mostly user presence, but another face still means *user unknown*. | The face can be compared with the user's own. |
| **Keyboard** | Typing is only activity (section 2.9). | An anomaly in the way of typing means *user unknown* (section 2.10). |

The two are not symmetric. A face can be learned in a moment when the machine is unlocked, but the way of typing takes a long time to learn, so that method does not work without a stored model. The camera therefore gets a separate switch, "Store biometrics", which is off by default. For the keyboard, turning on the method is the same as allowing the model to be stored, and the user is told so.

In practice, users take the key with them when they leave. When they come back, they insert it and enter the PIN, which verifies them. From then on, signs of presence are enough, until they leave again.

### 2.1 Login and unlocking
A session can only be started or unlocked with one of the following strong factors:
* **Primary:** Security key + PIN (user verification).
* **Security key without a PIN:** The key and a touch (user presence) + the password of the user's account.
* **Memory key:** An enrolled USB memory stick (section 2.2) + the password of the user's account.
* **Account password:** It is checked by the system (PAM). Guardian never stores the password or a hash of it, so a changed password takes effect at once. It is never sufficient without a key.
  * **For now:** The PUK is not part of the login yet, and the account password stands in for it. Unlocking with the password and no key therefore corresponds to a PUK login.
* **Fallback:** PUK code, called *recovery code* in the user interface (25 characters with 125 bits of entropy, stored using a memory-hard KDF such as Argon2id, and protected by strict rate limiting).
  * It is made by the service and shown once. A new code becomes valid when the user confirms that it is stored, and the old one is valid until then.

The login uses the existing dialog with one text field. What the text means depends on what is connected, checked in this order:
1. **It has the form of a recovery code:** It is tried as one, whatever is connected. This also helps a user with a blocked key or a forgotten PIN.
2. **A security key registered with its PIN is connected, and the text is recognized as its PIN:** It is sent to the key.
3. **Any other key is connected:** It is the account password. If a security key is used, it must also be touched.
4. **Otherwise** the login is refused.

A password must not be sent to a security key, since the key blocks itself after eight wrong PINs in a row. The prompt therefore says what is expected, and Guardian stops sending PINs while the user still has attempts left. In addition, the user chooses how a PIN is recognized. The choice is remembered for each key when it is registered:
* **Short length** (default): The PIN is shorter than the minimum password length. A PIN that is too long is refused at registration. The minimum length is suggested from pwquality if its PAM module, which enforces it, is installed; otherwise the user must enter it. Passwords that are older than the limit, or set by root, may still be shorter.
* **Check bits:** Four bits of a slow, salted hash of the PIN are stored. This also works for long PINs. About 1 of 16 other texts is mistaken for the PIN. A thief who can read the state can rule out 15 of 16 PINs, which matters for a short PIN and hardly for a long one.
* **Delay after errors:** After three errors, the delay is doubled for each new one, from 2 seconds to 15 minutes. The count is stored, so that a restart does not reset it. Texts that are ruled out by the check bits count as errors. Correct recovery codes are not delayed.

Neither a camera nor a key is required:

| Equipment | Login | Session is held open by |
|---|---|---|
| Camera and key | Key + PIN/password | Face or key |
| Camera only | PUK | Face |
| Key only | Key + PIN/password | Input activity; locks when the key is removed |
| Neither | PUK | Input activity |

In the rest of this document, "key" means either type of key, and "key + PIN" includes key + account password, unless stated otherwise.

Camera rules at login:
* **Key + PIN with the camera enabled:** Exactly one clear face must be tracked and enrolled. Otherwise the machine remains locked. There is no automatic fallback to a session without a camera.
* **Face identity:** Login enrolls the face that is present, without comparing it with a stored reference. Key + PIN or PUK proves who the user is; the face is only followed through the session.
* **PUK:** Also works without a usable camera. This choice is made only at the moment of the PUK login. If a face is enrolled at that point, the camera is required for the rest of the session.
* **Disabling the camera:** The user can choose not to use the camera, but only while logged in. The setting must be readable before login and protected against modification by others.

### 2.2 Verifying the key
Terms for security keys, which this document and the program use in the sense of the FIDO specifications:

| Term | Meaning |
|---|---|
| **Security key** | Any FIDO hardware key. The name used in the user interface. |
| **U2F** | The original FIDO standard, from before FIDO2 ("FIDO1" is an informal name). Requires a touch, and has no PIN. |
| **FIDO2** | The current standard: WebAuthn (used by web pages) and CTAP2 (the protocol to the key). |
| **CTAP1** | The new name of the U2F protocol. Most FIDO2 keys also support it. |
| **User presence (UP)** | Someone touched the key. Does not show who. |
| **User verification (UV)** | The key verified the user, by a PIN or a fingerprint. |
| **Non-discoverable credential** | A credential that takes up no space on the key. The only type Guardian creates. |
| **Silent authentication** | The key proves its identity without a touch (UP = 0). |

A FIDO2 key works without a PIN, but then only shows user presence. A key that has a PIN can still be registered without it: Guardian then uses CTAP1. This matters to users who have forgotten the PIN.

Wherever this document says that the key is inserted, it means the key enrolled for the logged-in user, verified each time it is inserted. A USB ID is not sufficient, since it can be copied.

* **Security key:** Must give a cryptographic response. It cannot practically be copied.
  * The key is registered with a touch, and with its PIN if it has one and the user chooses to use it. The list shows which of the two the key gave at registration: "Presence" (UP, touch) or "Verification" (UV, PIN).
  * When inserted, the key is checked by silent authentication, without a touch or the PIN. A key that does not support this, which is expected of U2F-only keys, must be touched each time it is inserted.
  * The PIN is entered in the system dialog of the desktop, not in the settings window, and is hidden. On the command line it is never an argument. It is never stored.
  * **Guardian must never reset or reconfigure a security key.** The user depends on the key for many other things, and a reset destroys them for good. Guardian never sets or changes the PIN, never deletes or changes credentials, and stores nothing on the key.
  * Wrong PINs can block the key for everything it is used for. Guardian never retries a PIN by itself, and stops asking for one while the user still has attempts left.
* **USB memory stick:** Holds a canary record in a container that is much larger than the record and is filled with random data at enrollment. The container is either:
  * **A regular file**, for a stick that is also used for other things. Nothing has to be repartitioned, but the file is included when someone copies the contents of the stick, and the system must read a file system before login.
  * **A raw partition** without a file system, for a dedicated stick. The system reads it directly and mounts nothing.

  The format is the same in both cases. The current and the previous record are each stored in one encrypted block within it.
  * If a stick with a regular file is not used for anything else, the user can choose to have it ejected (unmounted) as soon as the file has been checked. It can then be pulled out at any time without harming the file system. The stick counts as connected until the device itself is gone. A device that has been inserted again has another sequence number from the kernel, and must be checked anew. The stick is ejected once each time it is inserted, so that the user can mount it again.
  * Copying files from the stick does not include a raw partition. A block-level copy of the whole device (e.g. with `dd`) does. The raw partition is therefore an obstacle to casual copying, not a security boundary.
  * **Position:** The position of a block is derived with a keyed hash (e.g. HMAC) from a secret held by the machine and the sequence number. It therefore changes at each login, and only the machine can predict it.
  * **Content:** Each block contains a format version, a sequence number and a random value. It is encrypted with authenticated encryption, using a key held by the machine and bound to the position and sequence number. Without the key, a block cannot be read, altered unnoticed, or distinguished from the surrounding random data.
  * The hidden position does not prevent copying of the whole container, and comparing two copies made at different times reveals which blocks have changed.
  * The random value is replaced at each login. If a copy has been used, the original is rejected at the next login, which reveals the copying.
  * The value is replaced only after the password has been approved. A key that is reinserted during a session is verified without being changed.
  * If the new value cannot be stored, the login is refused. Otherwise a write-protected copy could be used without being detected.
  * A login writes the new block to its new position, reads it back, and only then makes it current on the machine. Until this is confirmed, the machine accepts both the previous and the new value. An interrupted write therefore does not lock the user out.
  * **State on the machine:** The state must be readable before login, so it cannot be stored in the encrypted home directory. It belongs to the system service (e.g. in `/var/lib/guardian/`), and programs in the session ask the service whether the key is genuine. While the stick is used only for locking the screen, the state may be kept in the home directory.
  * **Independence from the home key:** Someone who can read the state can forge the stick. The key to the encrypted home directory must therefore never be derivable from the state. It must require the password, and preferably also something that exists only on the stick.
  * The state should be bound to the machine's TPM where one is available, so that it is useless elsewhere.
  * The new position must be far from the current one (e.g. several MiB). If the derived position is too close, the next one in the sequence is used. This is because the stick may internally rewrite a large area around the block being written.

### 2.3 Session modes
| Property | Face mode | Camera-less mode |
|---|---|---|
| **Entered by** | Key + PIN or PUK, with an enrolled face | PUK without a usable camera, or key + PIN when no camera is set up or the user has disabled it |
| **Session is held open by** | The user's face **or** the inserted key | Keyboard activity (enabled by default) and, if the user enables it, mouse activity (see section 2.9) |
| **Liveness test is passed by** | Gaze shift / liveness of the enrolled user | Click on the notice, or inserting a registered key |

### 2.4 Presence rules in face mode
* **Face present, key removed:** The session stays open. The user may need the key for other purposes.
* **Face absent, key inserted:** The key holds the session open for a limited time, e.g. while the user bends down to plug something in.
* **Another face appears while the user's face is absent:** The machine locks **immediately**, even if the key is inserted. This rule is essential.
* **Face and key are both absent:** The machine locks after `presence_grace_time` (Normal by default), counted from when the last of them disappeared. The order and the interval between them do not matter.
  * The session stays open if the face returns or the key is inserted within this time.
  * If another face appears during this time, the machine still locks immediately.
  * The system does not try to distinguish a user who removes the key and bends down from one who removes the key and leaves.
* **Input while the user's face is absent:** Input passes through as long as the key is inserted, since the user may be sitting outside the camera image. When both are absent, input is blocked until the key or the user's face has been verified.
* **Neither the key nor the face holds the session open indefinitely:** When the respective timer expires, the liveness test (section 3.2) starts. If it fails, the machine locks.

### 2.5 Hard and soft locking
* **Hard locking:** The system has good reason to believe that the user has left, e.g. the key and the face are both absent. The machine locks almost at once, after `presence_grace_time`, without a warning. If another face appears while the user's face is absent, there is no delay at all.
* **Soft locking:** The system is only uncertain, e.g. because of inactivity. The liveness test (section 3.2) comes first, with its notice, and the machine locks if it fails.
* **Choices:** The settings offer Fast, Normal and Slow for both hard locking and the time to answer. Fast is half of Normal, and Slow is twice as long. Normal is the default. What they are in seconds is only defined in the code (`src/daemon/settings.h`), and is not told to the user. Those who need something more specific can change how long Normal is from the command line, and Fast and Slow follow. This is a protected setting like the others, and not a GSettings key: any program in the session could change such a key without a password, and keep the screen unlocked.
* The two have separate settings. Hard locking has memory keys and security keys as its first triggers. More will follow. Soft locking applies when the screen has been unlocked without a key, i.e. with the recovery code, or with the password while this is being built. The service holds the deadline and locks even if the notice cannot be shown.
* **When to ask** follows from the desktop, and is not a setting of its own. The question is asked when the user has been inactive for the time before the screen blanks, minus the time to answer. The time to answer is then over when the desktop begins to dim the screen. The notice stays while the screen is dimmed, which takes 10 seconds in GNOME, and the screen is locked when it is black. To the user, this is one continuous process. If the screen never blanks, 5 minutes are used. If it blanks so soon that there is no time to answer first, the question is asked halfway.
* **Limits today:** Inactivity is measured by GNOME, which counts the keyboard and the mouse alike, so a jiggler prevents the question. The agent in the session must be running, since the service cannot see activity itself.
* **Several keys:** A user can register several keys of both kinds, each with a name of the user's choice. The session is held open as long as at least one of them is connected. When a key is removed while another is still connected, the user is warned in the message center, since the machine will then not be locked when the user leaves.
* **No switch for keys:** Keys are in use when at least one is registered.
* **Switches:** Guardian and the camera can be turned on and off from the quick settings of the desktop. The camera has a switch of its own, since it may be needed for video meetings. So far, it only decides whether the settings show the picture (section 2.6). An indicator is shown while Guardian is on.
* **Status:** Both the settings application and the quick settings tell what keeps the screen unlocked, in words the user knows, such as "Security key" or "Mouse", and not by the methods behind them. The settings list everything that contributes, right below the title, and the button in the quick settings shows only the most important one: a security key, a memory key, the keyboard, and then the mouse or other pointing devices. A hidden mouse jiggler therefore shows up as the mouse. The GNOME Shell extension tells which kinds of devices were used during the last minute. It gets this from the desktop, which tells it when the user goes from one device to another, and sees neither what is typed nor where the pointer goes. Without the extension, the status can only say "Keyboard or mouse".
* **When the service stops:** The screen is locked whenever the service stops while Guardian is on, whether it was stopped or crashed. systemd does this, so it does not depend on the service that failed. The session is then unlocked with the PUK, which must therefore be possible without the service. Until Guardian is part of the login, the account password is used instead. A service that keeps failing locks the screen only once, until it has run for 60 seconds without stopping. A service that hangs without stopping is not detected yet.
* **When the screen cannot be locked:** The service asks the desktop for up to 10 seconds, and then gives up, since a desktop that never confirms would otherwise shut the user out. The user is told why in the message center. If locking is turned off in the desktop, or the account has no password, the message says so. Otherwise, Guardian asks the session manager which programs keep the screen awake, and the message names them with the reasons they give. Many do it without a good reason, such as a web browser playing a video in the background. In GNOME 51, such programs only stop the desktop from locking by itself, so the message does not claim that they are the cause. If there are none, it says that the desktop did not respond. The message is withdrawn when the screen has been locked.
* **Every change locks the screen:** There are no exceptions for now, so there is no need to decide which changes, or combinations of them, are dangerous. The screen is locked 2 seconds after the last change. All changes take effect together when the user has unlocked the screen, so their order does not matter. If the lock cannot be confirmed, they are all discarded. The lock could only be skipped if every change in the set were safe without it, never for one of them by itself. Whoever finds an open session can therefore change nothing without the password. Settings such as names and times are different: they require the password when they are changed.
* **Notice when turned off:** Someone who finds an open session could turn Guardian off, and come back later when the screen is no longer locked automatically. When the user has unlocked the screen and Guardian is off, a message therefore says so. It stays until it is dismissed, and has a button that turns Guardian on again. The user is only told if they were absent when it happened. Without a camera, that is always assumed.
* **Lost keys:** A registered key can be deleted. The machine then discards what it knows about the key, which is then worthless here. Nothing is changed on a security key.
* **Raw partitions** are set up from the command line only, since repartitioning a stick is easy to get wrong. The settings application only creates keys in a regular file.

### 2.6 Camera removal and replacement
* If the camera is disconnected or fails during a face-mode session, the machine locks and the user must log in again. The session never continues in camera-less mode.
* A replacement camera must be allowlisted before it is accepted.
* **Allowlist:** The user registers the cameras that may be used, in the same way as the keys. A camera must be connected to be registered. The service never opens it. Cameras that are not registered are never used. Section 2.9 describes the same for keyboards and mice.
* **Recognition:** A camera is recognized by its USB vendor, product and serial number. All of these can be forged, and some cameras have no serial number, so that two of the same model look alike. The list makes an attack harder, but does not prove which camera it is. Virtual cameras have no USB device and cannot be registered. Neither can cameras with another connection, such as MIPI cameras in some laptops.
* **Picture in the settings:** The settings application shows the picture from the camera in use, which is the first one on the list that is connected. It lets the user verify that there is a picture, and that it is oriented correctly. It reads the camera itself, without privileges, in the smallest size from 320 x 180 and the slowest speed from 5 pictures per second that the camera has, to save power. Nothing is stored. The camera is only on while the picture can be seen: not when the window is minimized or covered, and not behind the lock screen. Only the uncompressed format YUYV is supported. Later, the picture will show what Guardian finds in it.
* **Privacy shutter:** A camera can be connected while its shutter is closed. Such a camera is not used. It counts as no usable camera at login, and closing the shutter during a face-mode session is the same as disconnecting the camera: the machine locks, and the session does not continue in camera-less mode. Some cameras report the shutter in the standard control for it (`V4L2_CID_PRIVACY`). Others, such as the Logitech MX Brio, do not, but send pictures that are black and exactly the same all over. This is only known while the camera is on. A picture of a dark room has noise, and a cover that is not part of the camera may let in some light, so those are not recognized as a closed shutter.
* **Today:** Nothing but this picture uses a camera yet. Whether a camera is good enough for the task is not checked.

### 2.7 Configurable times
All timers and time thresholds should be configurable where feasible. The values are security settings: they must be protected against modification by others.

### 2.8 After locking
* If no strong authentication follows within a time limit, the machine suspends or hibernates, and the key to the encrypted disk/home directory is discarded.
* **No input may extend this time limit.** Only key + PIN or PUK stops it. This prevents injected radio input (a "jiggler") from keeping the disk key in memory.
* Locking preserves the session. Logging out discards unsaved work.

### 2.9 Input activity as a fallback
Input activity holds the session open **only** in camera-less mode. An attacker cannot force an open session into this mode: it can only be entered through a new login (section 2.1). It is the last step of the fallback chain, and is not used while a better method is available.

**Allowlist:** The user registers the keyboards and mice that may count as sources of activity, in one list. Others still work, also for typing the password, but do not count. Only the user can judge which ones are safe: Guardian cannot see whether a wireless link is encrypted, and the quality varies from none to good. Devices that are parts of the same USB device, such as everything behind a wireless receiver, are one entry, since they cannot be told apart. A device is recognized by its connection, model, serial number or address, and by whether it is a keyboard, a mouse or both. If a mouse also becomes a keyboard, it is not recognized and must be registered again. All of this can be forged, so the list stops a device that turns up without being approved, and not one made to imitate an approved one. Devices made by programs are left out. The list exists, but has no effect yet: GNOME only tells when the user was last active, and not with which device.

**Receivers (not built yet):** A receiver that several devices share is no safer than the least safe of them. What is paired is also stored in the receiver and not in the machine, so an intruder can take it out, pair a mouse with it somewhere else, and put it back. It then looks the same to Guardian. Before the list has any effect, this is handled in two layers:
* **All devices:** If a registered device has been disconnected, it does not count again until the user has been verified, and the user is told that it was gone. This needs no knowledge of the manufacturer. While the machine is running, Linux gives a USB device a new number each time it is connected, so even a short interruption shows. What happened while the machine was turned off cannot be seen this way, and perhaps not what happened while it was suspended. Only a reader can then reveal a change, by comparing what is paired with what was paired before.
* **Known receivers:** A small reader for each manufacturer's protocol lists what is paired with the receiver, and whether each link is encrypted if that can be read. If a device has been added, the receiver does not count until the user has approved it again. The first reader is for Logitech (HID++), for both Bolt and Unifying. It only reads, and never pairs, unpairs or configures anything. Without a reader, the list says that Guardian cannot see what is behind the receiver.

If the system can tell the devices behind a receiver apart, as Linux does for Logitech Unifying, each of them should be an entry of its own. An encrypted keyboard can then be registered without an unencrypted mouse that shares the receiver. Devices connected by Bluetooth need no reader, since the system itself knows each of them.

Input can show that something is wrong, but never prove that the user is present: an attacker can type "Lorem ipsum", or an article in the right language. Input can therefore only postpone the liveness check, and only up to a maximum time (`input_max_time`, proposed default 30 minutes). After that the check is made no matter how good the input looks. Typing does not count as a response to it.

* **Keyboard (enabled by default):** The typed text is scored for how much it resembles natural language. The inactivity timer is reset only when the score reaches a configurable threshold (`typing_score_threshold`). A single key press is not enough. Scoring has two levels:
  * **General rules (baseline):** Simple rules that work for large groups of languages without a language-specific table. Examples are the alternation between vowels and consonants, and limits on runs of identical letters. The rules and their limits are defined per language group, since they do not apply unchanged to all languages.
  * **Specific models (optional):** Trigram tables for a language or written variety. Each trigram is weighted by its specificity: how much more likely it is in the language than in random typing. The user can enable several tables, and the best-scoring one counts.
  * **Scoring the stream:** The input is read as a stream of code points. Delimiters, such as spaces and punctuation, show where a word may begin. From there, the most probable n-gram that matches the stream is chosen, and then the most probable next one given what was found before. The accumulated probability tells whether the stream appears to be in the given language.
  * **When the score falls:** If the accumulated probability falls below a given level, Guardian waits for the time described in section 2.5 and then makes a liveness check. If the score recovers in the meantime, the check is not needed.
  * The first version supports languages written with the Latin alphabet only. Other writing systems are deferred until there is a demand for them.
  * A specific model is used where one is available and enabled. Otherwise the general rules apply.
  * Repeated sequences give little or no additional score, so that a repeated sequence cannot hold the session open.
  * Input with a low score does not extend the session, but does not lock the machine by itself. Shortcuts, code and passwords do not resemble ordinary words.
  * Keystrokes are never stored or logged. Only the last few characters needed to form a trigram, the score, and a limited record of recent trigrams for detecting repetition are held in RAM.
  * The check can reveal meaningless or automated input. It does not show *who* is typing. Section 2.10 describes a method for that.
* **Key removal:** If the user logged in with the key, the machine locks `presence_grace_time` (Normal by default) after the key is removed, unless it is reinserted. Input activity does not stop this. The rule does not apply after a PUK login.
* **Mouse (disabled by default):** The movements of the connected mouse can be tracked if the user enables it. The system must then try to detect whether the mouse has been cloned or is acting as a jiggler, based on its movement patterns. Suspicious movement does not extend the session.

### 2.10 Recognizing the user by typing
Status: concept, nothing is implemented. The discussion behind it is summarized in [a separate note](concept-keyboard-check.md). Section 2.9 asks whether the input looks like language. This section asks whether it looks like *this user*. Everyone has a particular way of typing, and a clear change from it, an **anomaly**, indicates that someone else has taken over. The method is not sufficient by itself. It is one of several measures that together decide whether to lock.

**What is measured**
* **Dwell time:** From key down to key up for one key.
* **Flight time:** From key up on the first key to key down on the second. It is negative when the keys overlap.
* **Trigram rhythm:** $(t_2 - t_1) / (t_3 - t_1)$ for three keys in a row, with all times taken from the same kind of event and sorted by time. The value is then always between 0 and 1, and does not depend on the typing speed. Sequences where $t_3 = t_1$ are skipped.
* **Personal slips:** Keys that often change places, such as "ikek" for "ikke", are typical of a user. They are a feature, not noise.
* Dwell and flight times are normalized, for example by the median of a recent window.
* **Starting over:** A sequence ends at separators and punctuation, and at whatever else breaks the flow, such as a long pause, a correction, a shortcut or a mouse click.

**The model**
* There is a model for each key and combination of keys, with the amount of data behind it. What is measured in short windows is compared with the model. Little data, in the window or in the model, gives little confidence.
* Rare combinations fall back on broader groups. The groups are not fixed zones of the keyboard, since many users do not use the same finger for the same key each time. They are clusters in time, found from the data, and one combination can belong to several.
* **Slow learning:** The model changes slowly, so that an attacker cannot retrain it in a short time. Only data from periods when the user is verified in another way is used. If there is reason to believe that the data is wrong, it is discarded.
* **No dialog:** The user is never asked to type anything to train the model, and is not disturbed by it.

**Keyboards**
* A model can be specific to a keyboard. When there is some data for a new keyboard, it can be combined with what is known from the others.
* A keyboard without a model gives no confidence that the user is present, and starts no model on its own. Otherwise an attacker could connect a new keyboard and train a model for themselves. Learning requires that the user is verified in another way.

**Combining the measures**
* The measures are combined with subjective logic (Audun Jøsang). Each mechanism gives an opinion with three parts that add up to one: *belief* that the user is present, *disbelief*, and *uncertainty*. This keeps "we do not know" apart from "this looks like someone else". The opinion is discounted by how much the mechanism is trusted.
* **Everything fades:** Opinions lose their weight over time and turn into uncertainty, so that a high value never becomes permanent.
* **Camera image without change:** The opinion from the camera fades while there is no significant change in the image, even if the face is recognized. This leads to a new liveness check, and is the same rule as for a stale face in section 3.2.
* **Movement must be tied to an event:** Blinking and small head movements can come from a recording. An intruder could roll a transparent screen in front of the camera while the user sits there, and then remove the user. Movement by itself can therefore only slow the fading down, and only up to a maximum time. Only a reaction to something a recording cannot predict restores the belief, such as a gaze shift towards a message that appears at a random time and place. The reaction must come within the time a human needs, neither too early nor too late.
* **Connected keys:** A machine without activity reaches a time limit even if a key is connected. This can be implemented by letting the opinion from the key fade while there is no activity. Whether a key should fade in any other way is not decided.
* **Too much uncertainty:** The humorous notice (section 3.2) is shown as a last check, and the machine locks if the response is not as expected.
* **Too much disbelief:** The user is *unknown* (section 2). The machine locks without a notice, since anyone can click on it, and the user must be verified again.
* **Movement towards the notice:** A real user hesitates and corrects the movement before clicking. A pointer that moves without this is probably automated. This shows that there is a human, not which one.

**Sensitive data**
* The user turns the method on, and it is off by default. The user is told that it stores biometric data. Nothing else is required of the user.
* The model is stored on disk, but only as statistics. Key sequences are not stored, and it must not be possible to recreate them. A password that is typed every day could stand out as rare combinations with high counts, so a combination is only stored after it has been seen in many different contexts.
* The keys are read, and the model is built, in a separate small process with as few privileges as possible. It hands over opinions only, never keys or times.

---

## 3. Face Tracking, Liveness and Stale Escalation

### 3.1 Tracking vs. recognition
* **Normal operation:** Lightweight face tracking runs continuously (high frequency, low CPU) and monitors position, blinking and small head movements.
* **Event-based re-verification:** Full face recognition (matching against the session embedding) + liveness detection is triggered only by:
  1. **Lost tracking:** The face leaves the camera image / reaches its outer edges.
  2. **Suspect tracking:** The outline/bounding box deforms unnaturally, jumps abruptly, or the number of faces drops from $\ge 2$ back to $1$.
  3. **Safety valve (drift check):** An optional, low-frequency embedding check (e.g. every 2–5 minutes) to catch a silent substitution (*slow drift*).
* **Lost face:** If the face disappears completely, the presence rules in section 2.4 apply.

### 3.2 Stale face escalation (humorous notice)
When the face is being tracked but appears static/passive beyond a defined threshold (or the key-hold timer or the camera-less inactivity timer has expired), the user is asked for a response:

1. **Humorous notice:**
   * A short, light-hearted text message is shown by an extension for GNOME Shell. It does not take the keyboard focus, so the user can keep working. The text varies to counteract *banner blindness*.
   * The texts come from a file of our own if there is one in the language of the user, and otherwise from the program `fortune` if it is installed. Our own files are for languages that have no package for `fortune`, and need a few hundred texts each. If there is neither, and in the message center, which has room for one line only, a few short texts of our own are used.
   * The message appears in the corner that is farthest from where the user looks, moved by a random distance, so that a reaction to it is a clear sign of life. Until there is eye tracking, the position of the pointer is used instead.
   * Earlier messages can be shown again from the settings application, in case the user did not finish reading. They are only kept in memory. This is not possible while there is a question.
   * If the extension is not running, the message is shown as a notification in the message center. It then always appears at the same place, and a click is the only possible response.
   * The extension only shows what it is told to over D-Bus, and reports whether the message was clicked, expired or was cancelled. The service holds the deadline, and locks even if the extension fails.
   * *Face mode:* If the system detects an involuntary gaze shift (a saccade towards the message), a micro-expression/smile (e.g. AU6/AU12) or another natural response, and it is tied in time to the message (section 2.10), the message quietly fades out and the timer is reset.
   * *Camera-less mode:* The user dismisses the notice by clicking it, or by taking the key out and inserting it again. Both confirm user presence: somebody is there, and is alive. Neither is user verification, since it does not show who it is. A user who leaves the machine with the key inserted has made a mistake that this check cannot correct. Once the session is open, only other methods can verify the user again, such as the face, the way of typing, or a security key with a fingerprint reader. This also applies when mouse activity is disabled as an activity source. Typing does not dismiss it (section 2.9). A jiggler only sends input and cannot see the screen, so it does not know where the message is. This does not hold in the message center, where a jiggler that clicks blindly at the right place could dismiss the message (see section 8). Random mouse movement (*wobbling* / *mouse jiggler*) does **not** dismiss the notice.
2. **Time to answer:**
   * When 20 % of the time has passed, a ring appears in the message. It empties in one round, and then the machine locks. The message center has no ring, since updating a notification makes it flicker.
   * The user has the time to answer (Normal by default) to give a clear response signal (gaze towards the notice / liveness in face mode, or a click on the notice or an inserted key in camera-less mode) before the machine locks.

---

## 4. Visual Privacy Protection (Two-Face Dimming / Shoulder Surfing)

*Applies in face mode. Several people may legitimately look at the screen together, and the user decides whether this is acceptable.*

* **Trigger:** The camera detects $\ge 2$ faces in the image.
  * *Noise filtering:* Ignore very small faces far away in the background, and use a short debounce (e.g. 0.5 s) or automatic recovery if person no. 2 merely passes by within 1–2 seconds.
* **Visual shielding:** A lightweight, almost or completely opaque dark overlay (curtain) fades in over 200–300 ms. Do **not** use heavy real-time blur.
* **Time-limited input buffer (transparent overlay):** To avoid abruptly interrupting ongoing work, the overlay lets input pass through to the active window underneath for a short period:
  * **Mouse events:** Pass through for **1–2 seconds**, then blocked.
  * **Keyboard events:** Pass through for **10–12 seconds**, then blocked.
  * **ABSOLUTE CONDITION:** Both input buffers are cut **immediately** (and the session is locked) if tracking of the primary user's face is lost or the face disappears while the other person is still in the image.
* **Removing the dimming:**
  * The user can give a physical **presence touch** on the security key to put the session in a temporary "sharing mode" (lasts until person no. 2 disappears or a maximum time limit is reached, provided that the primary user's face is still being tracked).
  * Alternatively, the dimming is removed automatically if person no. 2 leaves the image and the primary user's face is re-verified as the only face.

---

## 5. USB Security (BadUSB Protection)

* **Default policy:** Default-deny (`AuthorizedDefault=none` / `ImplicitPolicyTarget=block`) enabled as early as possible in the boot process (combined with a locked BIOS/UEFI without USB boot).
* **Allowlist:** Based on a combination of `Vendor ID`, `Product ID`, `Serial Number` and `Device Class / Interface` (so that an approved storage device can never register a HID keyboard).
  * **Hub rule:** A USB hub shall never confer blanket authorization on its downstream devices. All leaf devices must be validated individually.
* **Approval of unknown devices:**
  * Unknown devices are blocked at kernel level, and the user is notified of the device's reported class/type.
  * Temporary approval (for the current session only) requires the **security key with both touch and PIN (User Verification)**, to prevent someone from touching an inserted key while the user is inattentive.

* **Radio links:** USBGuard sees the receiver, not the radio link.
  * The keyboard link is assumed to be encrypted.
  * Mice with an encrypted link are recommended.
  * The user is warned if a mouse or its receiver also registers as a keyboard.
  * Beyond this, the project relies on USBGuard and the kernel.

---

## 6. Security Hardening (Anti-Spoofing and Architecture)

1. **Physical camera binding:** The tracking service must only read from verified, physical camera devices (approved via hardware ID/USB allowlist). Virtual video sources (e.g. `v4l2loopback` or virtual PipeWire streams) shall be rejected.
2. **Privilege separation and watchdog:** The monitoring logic itself, or an associated watchdog, shall run as a system service (root/system). If the user process for face tracking or the overlay freezes, is killed or is paused, the watchdog shall immediately lock the session (*fail-closed*).
3. **Settings:** The system service is the only program that reads and writes the protected files. The settings application runs without privileges and sends its requests over D-Bus. The service validates every value and requires a new authentication, through polkit, for every change. Otherwise someone who finds an open session could turn the protection off.
4. **PUK auditing:** Use of the PUK code for login should be clearly logged, since keyboard-based codes carry a higher exposure risk than FIDO2.

---

## 7. State Machine

"Key" means an enrolled security key or memory key, and "PIN" includes the account password. The first matching transition applies.

```text
[ANY UNLOCKED STATE]
  |-- (Manual lock)                                        --> [LOCKED]
  |-- (Crash, tampering or watchdog failure)               --> [LOCKED]
  |-- (Face mode & camera disconnected or failed)          --> [LOCKED]

[LOCKED] (delete RAM embedding on entry; start suspend timer)
  |-- (Key+PIN or PUK approved) & (1 face enrolled)        --> [ACTIVE_FACE] (store RAM embedding)
  |-- (PUK approved) & (no usable camera)                  --> [ACTIVE_NO_CAMERA]
  |-- (Key+PIN approved) & (no camera set up, or disabled) --> [ACTIVE_NO_CAMERA]
  |-- (Key+PIN approved) & (face not enrolled)             --> [LOCKED]
  |-- (Suspend timer expired; not extended by input)       --> [SUSPENDED]

[SUSPENDED] (disk key discarded)
  |-- (Resume)                                             --> [LOCKED] (strong authentication restores disk key)

[ACTIVE_FACE]
  |-- (User's face lost & another face present)            --> [LOCKED]
  |-- (User's face lost & key inserted)                    --> [KEY_HOLD]
  |-- (User's face lost & key out)                         --> [PRESENCE_LOST]
  |-- (Suspect tracking)                                   --> [REVERIFY_FACE]
  |-- (>= 2 faces detected)                                --> [PRIVACY_DIMMED]
  |-- (Face static > stale_threshold)                      --> [LIVENESS_NOTICE]

[KEY_HOLD] (Face absent, key inserted; key_hold_timer is reset only by [ACTIVE_FACE])
  |-- (Another face appears)                               --> [LOCKED]
  |-- (Key removed)                                        --> [PRESENCE_LOST]
  |-- (Face returns)                                       --> [REVERIFY_FACE]
  |-- (key_hold_timer expired)                             --> [LIVENESS_NOTICE]

[PRESENCE_LOST] (Face absent, key out; input blocked; presence_grace_time)
  |-- (Another face appears)                               --> [LOCKED]
  |-- (Key inserted and verified)                          --> [KEY_HOLD]
  |-- (Face returns)                                       --> [REVERIFY_FACE] (input stays blocked until verified)
  |-- (presence_grace_time expired)                        --> [LOCKED]

[REVERIFY_FACE]
  |-- (Embedding match + liveness OK)                      --> [ACTIVE_FACE]
  |-- (Another face / no match)                            --> [LOCKED]
  |-- (Face lost again & key inserted)                     --> [KEY_HOLD]
  |-- (Face lost again & key out)                          --> [PRESENCE_LOST] (grace timer not reset)

[LIVENESS_NOTICE] (Humorous notice; time to answer)
  |-- (Another face present & user's face absent)          --> [LOCKED]
  |-- (Neither face nor key present)                       --> [PRESENCE_LOST] (time to answer keeps running)
  |-- (>= 2 faces, including the user's)                   --> [PRIVACY_DIMMED]
  |-- (Gaze shift / liveness of enrolled user)             --> [ACTIVE_FACE]
  |-- (Time to answer expired)                             --> [LOCKED]

[PRIVACY_DIMMED] (Dark overlay; mouse buffer 1-2s, keyboard buffer 10-12s)
  |-- (User's face lost)                                   --> [LOCKED] (cut input immediately)
  |-- (FIDO presence touch)                                --> [SHARING_MODE]
  |-- (Only user's face left)                              --> [REVERIFY_FACE]

[SHARING_MODE]
  |-- (User's face lost)                                   --> [LOCKED]
  |-- (Only user's face left)                              --> [REVERIFY_FACE]
  |-- (Max sharing time expired & >= 2 faces)              --> [PRIVACY_DIMMED]

[ACTIVE_NO_CAMERA] (Keyboard activity; mouse activity only if enabled)
  |-- (Typing score reached, or approved mouse activity)   --> [ACTIVE_NO_CAMERA] (reset inactivity timer)
  |-- (Key login & key removed)                            --> [NO_CAMERA_KEY_OUT]
  |-- (Inactivity > blank delay - time to answer)          --> [NO_CAMERA_NOTICE]

[NO_CAMERA_KEY_OUT] (presence_grace_time; not stopped by input)
  |-- (Key inserted and verified)                          --> [ACTIVE_NO_CAMERA] (reset inactivity timer)
  |-- (presence_grace_time expired)                        --> [LOCKED]

[NO_CAMERA_NOTICE] (Humorous notice; time to answer)
  |-- (Key login & key removed)                            --> [NO_CAMERA_KEY_OUT] (time to answer keeps running)
  |-- (Click on notice, or key inserted and verified)      --> [ACTIVE_NO_CAMERA] (reset inactivity timer)
  |-- (Timer expired)                                      --> [LOCKED]
```

---

## 8. Open Questions

1. **Camera-less mode:** How is mouse cloning detected, and how reliable is the method?
   * **General rules:** Which language groups within the Latin alphabet are needed, and which rules apply to each?
   * **Trigram tables:** Sources and licenses for the text the tables are built from, the model of random typing they are compared with, the threshold, and how much text is needed for a reliable score. Should there be separate tables for source code?
   * **Maximum time:** Is 30 minutes a suitable default for `input_max_time`?
   * **Known keyboard:** Should only the keyboard that was connected at login count, so that a new one gives no sign of life?
   * **Receivers:** Can the paired devices be read from a Bolt receiver without disturbing its use, and can an intruder's device imitate the identity of one that is already paired?
   * **Accumulated probability:** How fast should older input lose its weight? Without this, a long text written by the user could hide meaningless input that follows it. How is the score made independent of the length of the text, and how are corrections with backspace handled?
2. **Verifying the key:** Silent authentication has been tested with one FIDO2 key (YubiKey firmware 5.2.7, registered both through CTAP1 and with its PIN, about 0.16 s). Other keys, and U2F-only keys in particular, have not been tested.
3. **USB memory stick as key:** Is the account password strong enough in practice, and how are failed attempts limited? What replaces the touch for sharing mode (section 4) and for approving unknown USB devices (section 5)? Will other operating systems offer to format the raw partition?
4. **Default timer values:** `stale_threshold`, `key_hold_timer`, the camera-less timers, the maximum sharing time and the suspend timer. Should upper limits prevent settings that disable the protection in practice?
   * **Programs that keep the screen awake:** Should soft locking ask the user even if a program does this, for example in the middle of a film? It does today. The screen is then not dimmed before it is locked.
5. **Discarding the disk key on suspend:** Feasibility, choice of encryption, and the handling of decrypted data that remains in RAM.
6. **Protected settings:** Where to store settings and secrets that are needed before login, such as the camera choice, allowlists and the memory stick secrets.
7. **PIN guessing on a stolen key:** FIDO2 keys block the PIN after a limited number of failed attempts (at most 8). The resulting recovery procedure is not defined.
   * **PUK without the service:** When the service has stopped, the session is unlocked with the PUK (section 2.5). The login must then check it, and limit the attempts, by itself. How is this done? A user without a valid PUK would be locked out, so should Guardian require one before it takes part in the login?
   * **The face at login:** Should the face be used to log in at all? If so, it would take the place of a memory key, together with the password of the account. There are two kinds of reference to compare the face with:
     * **The face seen when the machine was unlocked** is kept in RAM only. It shows that the person is still the one who was verified then, and reveals it if somebody else takes over. It cannot be used to log in, since there is nothing to compare with before that. This is what the rest of this document assumes, and how it works when "Store biometrics" is off.
     * **A stored face** could show who it is at login. It is biometric data on disk, which the user cannot replace if it leaks, and an ordinary camera may be deceived by a picture. It is only kept if the user turns on "Store biometrics". How would it be protected, and should it be used for login or only to recognize the user in an open session?
8. **Coercion:** What should happen if the user is forced to unlock the machine?
9. **Turning Guardian off with several sessions:** When several users are logged in, or the login screen is open in the background, which session has to be unlocked?
10. **Message center:** Notifications always appear at the same place. Is it a problem that a jiggler can click there without seeing the screen?
11. **Recognizing the user by typing (section 2.10):**
   * **Connected keys:** Should the opinion from a connected key fade only while there is no activity, or also in other ways?
   * **Other typists:** What is the model compared with? An estimate of how other people type is needed to tell an anomaly from ordinary variation.
   * **Dependent data:** Key presses that follow each other are not independent. How is overconfidence avoided?
   * **Speed and errors:** How many key presses are needed to detect another user, and how often is the right user locked out?
   * **Events without a notice:** Can ordinary work serve as the event, for example that the gaze follows a window that opens, or the pointer before a click? This would disturb the user less often.
   * **Screen in front of the camera:** Can the moment it is put in place be detected, as a sudden change in the image, and lock the machine?
   * **Language check:** Is the scoring in section 2.9 still needed, for example until there is a model?

## 9. Ideas

Notes on what may be worth trying later. Nothing here is planned or decided.

* **Phone as a key:** An app holds a key in the secure hardware of the phone, which can only be used after a fingerprint. The machine sends a random challenge, and the phone signs it. The fingerprint never leaves the phone.
  * Suitable for user verification at login. Bluetooth alone should not hold a session open, since the signal reaches through walls and can be relayed.
  * A USB cable gives a clear sign of removal, but is less convenient.
* **Security key with a fingerprint reader:** One touch gives both user presence and user verification.
* **Wristband:** A heartbeat picked up by a wristband that talks to the machine over a very short range, as a dead man's switch.
