/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "token/io.h"
#include "token/token.h"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BLOCKS GUARDIAN_TOKEN_MIN_BLOCKS

/* All files are created in a new directory below the build directory. */
static void copy_file(const char *from, const char *to)
{
    static uint8_t buffer[1U << 20];
    const int in = open(from, O_RDONLY);
    const int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ssize_t n;

    CHECK(in >= 0 && out >= 0);
    while ((n = read(in, buffer, sizeof buffer)) > 0) {
        CHECK(write(out, buffer, (size_t)n) == n);
    }
    CHECK(n == 0);
    CHECK(close(in) == 0 && close(out) == 0);
}

static void damage(const char *path, uint64_t offset)
{
    uint8_t byte;
    const int fd = open(path, O_RDWR);

    CHECK(fd >= 0 && guardian_read_at(fd, &byte, 1, offset));
    byte ^= 1U;
    CHECK(guardian_write_at(fd, &byte, 1, offset) && close(fd) == 0);
}

static void damage_record(const char *token,
                          const struct guardian_token_state *state,
                          uint64_t sequence)
{
    uint64_t position;

    CHECK(guardian_token_position(state, sequence, &position));
    damage(token, position * GUARDIAN_TOKEN_BLOCK_SIZE + 100);
}

static void test_normal_use(void)
{
    struct guardian_token_state before, after;

    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    for (int i = 0; i < 20; i++) {
        CHECK(guardian_token_state_load("state", &before));
        CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
        CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
        CHECK(guardian_token_state_load("state", &after));
        CHECK(after.current.sequence > before.current.sequence);
        CHECK(memcmp(after.current.value, before.current.value,
                     sizeof after.current.value) != 0);
        CHECK(after.pending.sequence == 0);
    }
}

static void test_enroll_does_not_overwrite(void)
{
    CHECK(!guardian_token_enroll("token", "new-state", BLOCKS));
    CHECK(!guardian_token_enroll("new-token", "state", BLOCKS));
    CHECK(access("new-state", F_OK) != 0 && access("new-token", F_OK) != 0);
    CHECK(!guardian_token_enroll("new-token", "new-state", BLOCKS - 1));
    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
}

/* A copy works until either of the two is used. Then the other is outdated. */
static void test_copy_is_detected(void)
{
    copy_file("token", "copy");
    copy_file("state", "saved-state");
    CHECK(guardian_token_rotate("copy", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_STALE);
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_STALE);
    CHECK(guardian_token_rotate("copy", "state") == GUARDIAN_TOKEN_ACCEPTED);

    CHECK(rename("saved-state", "state") == 0);
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_rotate("copy", "state") == GUARDIAN_TOKEN_STALE);
}

/* The stick was pulled out after the machine had saved the pending value. */
static void test_interrupted_before_write(void)
{
    struct guardian_token_state state;

    CHECK(guardian_token_state_load("state", &state));
    CHECK(guardian_token_next_sequence(&state, state.current.sequence,
                                       state.current.sequence,
                                       &state.pending.sequence));
    memset(state.pending.value, 0x5a, sizeof state.pending.value);
    CHECK(guardian_token_state_save("state", &state, true));

    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
}

/* The machine stopped after the token was written, but before the new value
 * became current. The old block is damaged, so that only the new one counts. */
static void test_interrupted_after_write(void)
{
    struct guardian_token_state old, state;

    CHECK(guardian_token_state_load("state", &old));
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_state_load("state", &state));
    state.pending = state.current;
    state.current = old.current;
    CHECK(guardian_token_state_save("state", &state, true));
    damage_record("token", &state, old.current.sequence);

    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
}

/* The value cannot be replaced, so the token must not be accepted for login. */
static void test_write_protected(void)
{
    CHECK(chmod("token", 0400) == 0);
    if (access("token", W_OK) != 0) { /* Not true for root. */
        CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
        CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ERROR);
    }
    CHECK(chmod("token", 0600) == 0);
    CHECK(guardian_token_rotate("token", "state") == GUARDIAN_TOKEN_ACCEPTED);
}

static void test_unusable_files(void)
{
    CHECK(guardian_token_verify("missing", "state") == GUARDIAN_TOKEN_ERROR);
    CHECK(guardian_token_verify("token", "missing") == GUARDIAN_TOKEN_ERROR);
    CHECK(symlink("token", "link") == 0);
    CHECK(guardian_token_verify("link", "state") == GUARDIAN_TOKEN_ERROR);
    CHECK(mkfifo("fifo", 0600) == 0);
    CHECK(guardian_token_verify("fifo", "state") == GUARDIAN_TOKEN_ERROR);

    copy_file("token", "short");
    CHECK(truncate("short", 4096) == 0);
    CHECK(guardian_token_verify("short", "state") == GUARDIAN_TOKEN_ERROR);

    /* Others can read the state. */
    CHECK(chmod("state", 0644) == 0);
    CHECK(guardian_token_verify("token", "state") == GUARDIAN_TOKEN_ERROR);
    CHECK(chmod("state", 0600) == 0);

    copy_file("state", "damaged-state");
    damage("damaged-state", 50);
    CHECK(guardian_token_verify("token", "damaged-state") == GUARDIAN_TOKEN_ERROR);
}

static void test_other_or_damaged_token(void)
{
    struct guardian_token_state state;

    CHECK(guardian_token_enroll("other", "other-state", BLOCKS));
    CHECK(guardian_token_verify("other", "state") == GUARDIAN_TOKEN_REJECTED);
    CHECK(guardian_token_rotate("other", "state") == GUARDIAN_TOKEN_REJECTED);

    CHECK(guardian_token_state_load("other-state", &state));
    damage_record("other", &state, state.current.sequence);
    CHECK(guardian_token_verify("other", "other-state") == GUARDIAN_TOKEN_REJECTED);
}

static void test_positions(void)
{
    struct guardian_token_state state;
    uint64_t sequence = 1, next, here, there;

    CHECK(guardian_token_state_load("state", &state));
    for (int i = 0; i < 1000; i++) {
        CHECK(guardian_token_next_sequence(&state, sequence, sequence, &next));
        CHECK(guardian_token_position(&state, sequence, &here));
        CHECK(guardian_token_position(&state, next, &there));
        CHECK(next > sequence && here < BLOCKS && there < BLOCKS);
        CHECK((here > there ? here - there : there - here)
              >= GUARDIAN_TOKEN_MIN_DISTANCE);
        sequence = next;
    }
}

int main(void)
{
    static const char *const files[] = {
        "token", "state", "copy", "link", "fifo", "short", "damaged-state",
        "other", "other-state"
    };
    char directory[] = "token-test-XXXXXX";

    CHECK(mkdtemp(directory) != NULL && chdir(directory) == 0);
    CHECK(guardian_token_init());
    CHECK(guardian_token_enroll("token", "state", BLOCKS));

    test_normal_use();
    test_enroll_does_not_overwrite();
    test_copy_is_detected();
    test_interrupted_before_write();
    test_interrupted_after_write();
    test_write_protected();
    test_unusable_files();
    test_other_or_damaged_token();
    test_positions();

    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        CHECK(unlink(files[i]) == 0);
    }
    /* Fails if a temporary file was left behind. */
    CHECK(chdir("..") == 0 && rmdir(directory) == 0);
    return EXIT_SUCCESS;
}
