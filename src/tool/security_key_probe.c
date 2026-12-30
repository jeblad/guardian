/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* A development tool that finds out whether a security key can confirm its
 * identity without being touched.
 *
 * It stores nothing on the key, and changes nothing there: the credential is
 * non-discoverable, which means that the key hands it to us and forgets it. The
 * PIN is sent once. A wrong PIN uses one attempt; the program then stops.
 *
 * With --no-pin, the key is registered with the older U2F protocol, which only
 * requires a touch. No PIN is asked for or sent. */

#include "core/process.h"

#include <fido.h>
#include <fido/es256.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define RELYING_PARTY "guardian.invalid"
#define MIN_PIN_ATTEMPTS 5
#define ROUNDS 5
#define TOUCH_TIMEOUT_MS 30000

static bool check(const char *step, int result)
{
    if (result != FIDO_OK) {
        fprintf(stderr, "%s: %s\n", step, fido_strerr(result));
    }
    return result == FIDO_OK;
}

static bool read_pin(char *pin, size_t size)
{
    struct termios shown, hidden;

    if (tcgetattr(STDIN_FILENO, &shown) != 0) {
        return false; /* Not a terminal. */
    }
    hidden = shown;
    hidden.c_lflag &= ~(tcflag_t)ECHO;
    fputs("PIN (empty to cancel): ", stdout);
    fflush(stdout);
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden) != 0) {
        return false;
    }
    const bool ok = fgets(pin, (int)size, stdin) != NULL;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &shown);
    putchar('\n');
    pin[strcspn(pin, "\n")] = '\0';
    return ok && pin[0] != '\0';
}

static bool register_key(const char *path, bool use_pin,
                         fido_cred_t *credential)
{
    unsigned char challenge[32], user[32];
    char pin[64] = "";
    int attempts = 0;
    bool ok = false;
    fido_dev_t *key = fido_dev_new();

    if (key == NULL || !check("open", fido_dev_open(key, path))) {
        fido_dev_free(&key);
        return false;
    }
    randombytes_buf(challenge, sizeof challenge);
    randombytes_buf(user, sizeof user);
    if (!use_pin) {
        /* Only selects how this program talks to the key. */
        fido_dev_force_u2f(key);
    } else if (fido_dev_has_pin(key)) {
        if (!check("PIN attempts", fido_dev_get_retry_count(key, &attempts))) {
            goto done;
        }
        printf("PIN attempts left: %d\n", attempts);
        if (attempts < MIN_PIN_ATTEMPTS) {
            fputs("Too few PIN attempts left. Stopping.\n", stderr);
            goto done;
        }
        if (!read_pin(pin, sizeof pin)) {
            fputs("Cancelled.\n", stderr);
            goto done;
        }
    }
    puts("Touch the key when it blinks.");
    fido_dev_set_timeout(key, TOUCH_TIMEOUT_MS);
    ok = check("type", fido_cred_set_type(credential, COSE_ES256))
        && check("challenge", fido_cred_set_clientdata(credential, challenge,
                                                       sizeof challenge))
        && check("name", fido_cred_set_rp(credential, RELYING_PARTY,
                                          "Guardian test"))
        && check("user", fido_cred_set_user(credential, user, sizeof user,
                                            "test", NULL, NULL))
        /* Never store anything on the key. */
        && check("storage", fido_cred_set_rk(credential, FIDO_OPT_FALSE))
        && check("register",
                 fido_dev_make_cred(key, credential,
                                    pin[0] != '\0' ? pin : NULL));
done:
    sodium_memzero(pin, sizeof pin);
    fido_dev_close(key);
    fido_dev_free(&key);
    return ok;
}

static double milliseconds(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec * 1e3 + (double)now.tv_nsec / 1e6;
}

/* Asks the key to sign a random challenge without being touched, and without a
 * PIN, and checks the signature. */
static bool confirm(const char *path, const fido_cred_t *credential,
                    const es256_pk_t *public_key)
{
    unsigned char challenge[32];
    const double start = milliseconds();
    fido_dev_t *key = fido_dev_new();
    fido_assert_t *assertion = fido_assert_new();
    bool ok = false;

    randombytes_buf(challenge, sizeof challenge);
    if (key != NULL && assertion != NULL
        && check("open", fido_dev_open(key, path))) {
        fido_dev_set_timeout(key, 3000);
        ok = check("challenge", fido_assert_set_clientdata(
                                    assertion, challenge, sizeof challenge))
            && check("name", fido_assert_set_rp(assertion, RELYING_PARTY))
            && check("credential", fido_assert_allow_cred(
                                       assertion, fido_cred_id_ptr(credential),
                                       fido_cred_id_len(credential)))
            && check("no touch", fido_assert_set_up(assertion, FIDO_OPT_FALSE))
            && check("confirm", fido_dev_get_assert(key, assertion, NULL))
            && check("signature", fido_assert_verify(assertion, 0, COSE_ES256,
                                                     public_key));
        fido_dev_close(key);
    }
    fido_assert_free(&assertion);
    fido_dev_free(&key);
    if (ok) {
        printf("Confirmed without touch in %.0f ms\n", milliseconds() - start);
    }
    return ok;
}

int main(int argc, char **argv)
{
    fido_cred_t *credential = NULL;
    es256_pk_t *public_key = NULL;
    bool ok = false;

    const bool use_pin = argc == 2;
    if (!use_pin && !(argc == 3 && strcmp(argv[1], "--no-pin") == 0)) {
        fprintf(stderr, "Usage: %s [--no-pin] /dev/hidrawN\n", argv[0]);
        return EXIT_FAILURE;
    }
    if (!guardian_process_restrict() || sodium_init() < 0) {
        return EXIT_FAILURE;
    }
    const char *path = argv[argc - 1];
    fido_init(0);
    credential = fido_cred_new();
    public_key = es256_pk_new();
    if (credential != NULL && public_key != NULL
        && register_key(path, use_pin, credential)
        && check("public key",
                 es256_pk_from_ptr(public_key, fido_cred_pubkey_ptr(credential),
                                   fido_cred_pubkey_len(credential)))) {
        puts("Registered. Do not touch the key now.");
        ok = true;
        for (int i = 0; i < ROUNDS && ok; i++) {
            ok = confirm(path, credential, public_key);
        }
    }
    if (ok) {
        puts("Remove the key, insert it again, and press Return.");
        (void)getchar();
        ok = confirm(path, credential, public_key);
    }
    es256_pk_free(&public_key);
    fido_cred_free(&credential);
    puts(ok ? "Result: yes, the key can be checked without touch."
            : "Result: no, or the test was not completed.");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
