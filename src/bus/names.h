/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_BUS_NAMES_H
#define GUARDIAN_BUS_NAMES_H

/* The D-Bus interface between the service and the programs that control it. */
#define GUARDIAN_BUS_NAME "io.github.jeblad.Guardian"
#define GUARDIAN_BUS_PATH "/io/github/jeblad/Guardian"
#define GUARDIAN_BUS_INTERFACE "io.github.jeblad.Guardian"

#define GUARDIAN_ERROR_INVALID "io.github.jeblad.Guardian.Error.Invalid"
#define GUARDIAN_ERROR_WRONG_PIN "io.github.jeblad.Guardian.Error.WrongPin"
/* The PIN cannot be told from a password: it is too long, or the minimum length
 * of a password is not known. */
#define GUARDIAN_ERROR_LONG_PIN "io.github.jeblad.Guardian.Error.LongPin"
#define GUARDIAN_ERROR_UNKNOWN_LENGTH \
    "io.github.jeblad.Guardian.Error.UnknownLength"
#define GUARDIAN_ERROR_NOT_AUTHORIZED \
    "io.github.jeblad.Guardian.Error.NotAuthorized"
#define GUARDIAN_ERROR_FAILED "io.github.jeblad.Guardian.Error.Failed"

/* The kinds of keys, and other devices that can be registered. */
#define GUARDIAN_KIND_MEMORY "memory"
#define GUARDIAN_KIND_SECURITY "security"
#define GUARDIAN_KIND_CAMERA "camera"
#define GUARDIAN_KIND_INPUT "input"

/* The type of the property Keys: kind, ID, name, details about the device, last
 * used, connected, registered with a PIN, only used as a key. */
#define GUARDIAN_KEYS_TYPE "a(ssssxbbb)"
/* The type of the property Cameras, which lists the cameras that may be used: ID,
 * name, details about the device, connected, video device. The last one is empty if
 * the camera is not connected. */
#define GUARDIAN_CAMERAS_TYPE "a(sssbs)"
/* The type of the property Inputs, which lists the keyboards and mice that may be
 * used: ID, name, details about the device, connected, is a keyboard, is a mouse. */
#define GUARDIAN_INPUTS_TYPE "a(sssbbb)"
/* The type of the property Devices, which lists what can be registered: kind,
 * path, label, details, whether it has a PIN. */
#define GUARDIAN_DEVICES_TYPE "a(ssssb)"

/* The values of the properties HardLock and AnswerTime. Fast is half as long as the
 * normal time, and slow is twice as long. */
enum guardian_pace {
    GUARDIAN_FAST,
    GUARDIAN_NORMAL,
    GUARDIAN_SLOW,
    GUARDIAN_PACES
};
#define GUARDIAN_PACE_NAMES \
    {[GUARDIAN_FAST] = "fast", [GUARDIAN_NORMAL] = "normal", \
     [GUARDIAN_SLOW] = "slow"}

/* The type of the property Question: when the user was asked for a response, and
 * when the screen will be locked. Milliseconds of CLOCK_BOOTTIME, or 0 if there
 * is no question. */
#define GUARDIAN_QUESTION_TYPE "(tt)"

/* The GNOME Shell extension, on the session bus. */
#define GUARDIAN_NOTICE_NAME "io.github.jeblad.Guardian.Notice"
#define GUARDIAN_NOTICE_PATH "/io/github/jeblad/Guardian/Notice"

/* The agent, on the session bus. It shows earlier messages again. */
#define GUARDIAN_AGENT_NAME "io.github.jeblad.Guardian.Agent"
#define GUARDIAN_AGENT_PATH "/io/github/jeblad/Guardian/Agent"

/* The application ID of the settings application, and its desktop file. */
#define GUARDIAN_SETTINGS_ID "io.github.jeblad.Guardian.Settings"

/* The polkit action that every change requires. */
#define GUARDIAN_ACTION_CONFIGURE "io.github.jeblad.guardian.configure"
/* Turning Guardian or the camera on or off. This needs no password, since the
 * screen is locked before it takes effect. It must come from the user at the
 * screen. */
#define GUARDIAN_ACTION_SWITCH "io.github.jeblad.guardian.switch"

#endif
