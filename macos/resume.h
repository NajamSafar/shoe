#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct terminal;
struct resume;

/*
 * Program Resume Protocol (OSC 7577):
 *
 * Each persistent session gets a random token in OSC7577_TOKEN. Programs
 * report a resume command (argv, optional cwd) authenticated with a SHA-256
 * MAC over the report body and the token. When shoed saves state on exit,
 * it persists the chosen resume record so the next shoed can restore the
 * program inside the user's interactive shell.
 */

/* Length of generated base64url token (32 random bytes = 43 chars, + NUL) */
#define RESUME_TOKEN_LEN 43

/* Generate a cryptographically random base64url token into out[RESUME_TOKEN_LEN + 1]. */
bool resume_token_generate(char out[static RESUME_TOKEN_LEN + 1]);

/* Attach a session's OSC7577_TOKEN to a terminal so it accepts OSC 7577 reports. */
void resume_set_token(struct terminal *term, const char *token);

/* Free a terminal's resume state (called when wl_window is destroyed). */
void resume_free(struct resume *resume);

/*
 * Check stored records for exited PIDs (called opportunistically, e.g. at a
 * new shell prompt, with zero polling). Records whose owning process died
 * more than 2 seconds ago are discarded.
 */
void resume_prune(struct terminal *term);

/* Chosen resume command for saving/restoring */
struct resume_command {
    char **argv;        /* NULL-terminated array of strings (owned, free with resume_command_free) */
    size_t argc;
    char *cwd;          /* Working directory (may be NULL) */
    bool cwd_explicit;  /* True when cwd came from the report's cwd= key */
    uid_t uid;          /* User ID that accepted the report */
};

/*
 * Choose the best live resume record for saving when shoed exits.
 * Prefers ancestors over descendants. Returns true and populates *out if
 * a valid record exists.
 */
bool resume_choose(struct terminal *term, struct resume_command *out);

void resume_command_free(struct resume_command *cmd);

/* Escape a command name for safe terminal display (strips control/bidi chars). */
char *resume_escape_display(const char *s);

/* Validate a loaded resume_command (argv bounds, program name, UTF-8, no control chars). */
bool resume_command_valid(const struct resume_command *cmd);

/* Zero sensitive memory without the compiler optimizing it away. */
void resume_wipe(void *buf, size_t len);

/* Test hooks (used by macos/test-sessions.c for deterministic spec vectors) */
void resume_test_set_clock(int64_t (*now_fn)(void));
void resume_test_set_pid_check(bool enabled);
void resume_test_set_ancestor_fn(bool (*fn)(pid_t ancestor, pid_t descendant));
