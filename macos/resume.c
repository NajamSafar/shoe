#include "resume.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <libproc.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#else
#include <sys/random.h>
#include <sys/stat.h>
#endif

#include "base64.h"
#include "terminal.h"
#include "wayland.h"
#include "xmalloc.h"

/*
 * Protocol limits (OSC 7577 spec minimums: 2048 bytes total, 64 argv elements).
 */
#define MAX_REPORT_LEN 16384
#define MAX_ARGV 64
#define MAX_RECORDS 32
#define MAX_ANCESTORS 32
#define TIME_WINDOW_SECS 60
#define EXIT_GRACE_SECS 2

void
resume_wipe(void *buf, size_t len)
{
    if (buf == NULL || len == 0)
        return;
    volatile unsigned char *p = buf;
    while (len--)
        *p++ = 0;
}

/*
 * Minimal self-contained SHA-256 (FIPS 180-4) so shoed has zero external
 * crypto library dependencies on macOS and static Linux builds.
 */
struct sha256_ctx {
    uint32_t state[8];
    uint64_t count;
    uint8_t buf[64];
};

static inline uint32_t
rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static void
sha256_transform(uint32_t state[8], const uint8_t block[64])
{
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffa,  0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };

    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

static void
sha256_init(struct sha256_ctx *ctx)
{
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->count = 0;
}

static void
sha256_update(struct sha256_ctx *ctx, const uint8_t *data, size_t len)
{
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += len;

    if (idx > 0 && idx + len >= 64) {
        size_t take = 64 - idx;
        memcpy(ctx->buf + idx, data, take);
        sha256_transform(ctx->state, ctx->buf);
        data += take;
        len -= take;
        idx = 0;
    }
    while (len >= 64) {
        sha256_transform(ctx->state, data);
        data += 64;
        len -= 64;
    }
    if (len > 0)
        memcpy(ctx->buf + idx, data, len);
}

static void
sha256_final_hex(struct sha256_ctx *ctx, char out[65])
{
    uint64_t bits = ctx->count * 8u;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->buf[idx++] = 0x80u;
    if (idx > 56) {
        memset(ctx->buf + idx, 0, 64 - idx);
        sha256_transform(ctx->state, ctx->buf);
        idx = 0;
    }
    memset(ctx->buf + idx, 0, 56 - idx);
    for (int i = 0; i < 8; i++)
        ctx->buf[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_transform(ctx->state, ctx->buf);

    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        uint32_t v = ctx->state[i];
        for (int j = 0; j < 8; j++)
            out[i * 8 + j] = hex[(v >> (28 - j * 4)) & 0xfu];
    }
    out[64] = '\0';
}

static bool
ct_eq_64(const char *a, const char *b)
{
    unsigned char diff = 0;
    for (size_t i = 0; i < 64; i++)
        diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    return diff == 0;
}

bool
resume_token_generate(char out[static RESUME_TOKEN_LEN + 1])
{
    uint8_t raw[32];

#if defined(__APPLE__)
    arc4random_buf(raw, sizeof(raw));
#else
    size_t got = 0;
    while (got < sizeof(raw)) {
        ssize_t n = getrandom(raw + got, sizeof(raw) - got, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
            if (fd < 0)
                return false;
            while (got < sizeof(raw)) {
                ssize_t r = read(fd, raw + got, sizeof(raw) - got);
                if (r < 0 && errno == EINTR)
                    continue;
                if (r <= 0) {
                    close(fd);
                    return false;
                }
                got += (size_t)r;
            }
            close(fd);
            break;
        }
        got += (size_t)n;
    }
#endif

    static const char b64url[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    size_t j = 0;
    for (size_t i = 0; i < 30; i += 3) {
        uint32_t v = ((uint32_t)raw[i] << 16) | ((uint32_t)raw[i + 1] << 8) | raw[i + 2];
        out[j++] = b64url[(v >> 18) & 63u];
        out[j++] = b64url[(v >> 12) & 63u];
        out[j++] = b64url[(v >> 6) & 63u];
        out[j++] = b64url[v & 63u];
    }
    /* Remaining 2 bytes (30, 31) -> 3 base64url chars, no padding */
    uint32_t tail = ((uint32_t)raw[30] << 16) | ((uint32_t)raw[31] << 8);
    out[j++] = b64url[(tail >> 18) & 63u];
    out[j++] = b64url[(tail >> 12) & 63u];
    out[j++] = b64url[(tail >> 6) & 63u];
    out[j] = '\0';
    return true;
}

/*
 * Process inspection (macOS libproc / Linux /proc)
 */
struct proc_meta {
    uid_t uid;
    pid_t ppid;
    uint64_t start_id;  /* Unique start timestamp to detect PID reuse */
};

static bool test_pid_check = true;
static int64_t (*test_clock_fn)(void) = NULL;
static bool (*test_ancestor_fn)(pid_t ancestor, pid_t descendant) = NULL;

static int64_t
clock_now(void)
{
    return test_clock_fn != NULL ? test_clock_fn() : (int64_t)time(NULL);
}

void
resume_test_set_clock(int64_t (*now_fn)(void))
{
    test_clock_fn = now_fn;
}

void
resume_test_set_pid_check(bool enabled)
{
    test_pid_check = enabled;
}

void
resume_test_set_ancestor_fn(bool (*fn)(pid_t ancestor, pid_t descendant))
{
    test_ancestor_fn = fn;
}

static bool
proc_read_meta(pid_t pid, struct proc_meta *meta)
{
    if (pid <= 0)
        return false;

#if defined(__APPLE__)
    struct proc_bsdinfo info;
    if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info))
        return false;
    if (info.pbi_status == SZOMB)
        return false;
    meta->uid = info.pbi_uid;
    meta->ppid = (pid_t)info.pbi_ppid;
    meta->start_id = ((uint64_t)info.pbi_start_tvsec << 20) ^ (uint64_t)info.pbi_start_tvusec;
    return true;
#else
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d", (int)pid);
    int dirfd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0)
        return false;

    int stat_fd = openat(dirfd, "stat", O_RDONLY | O_CLOEXEC);
    if (stat_fd < 0) {
        close(dirfd);
        return false;
    }
    char buf[1024];
    ssize_t n = read(stat_fd, buf, sizeof(buf) - 1);
    close(stat_fd);
    if (n <= 0) {
        close(dirfd);
        return false;
    }
    buf[n] = '\0';

    /* Fields after comm "(name)": field 3=state, 4=ppid, ..., 22=starttime */
    const char *rparen = strrchr(buf, ')');
    if (rparen == NULL || rparen[1] != ' ') {
        close(dirfd);
        return false;
    }

    const char *p = rparen + 2;
    int field = 3;
    char state = '\0';
    pid_t ppid = 0;
    uint64_t starttime = 0;
    while (*p != '\0' && field <= 22) {
        while (*p == ' ')
            p++;
        const char *end = p;
        while (*end != '\0' && *end != ' ')
            end++;
        if (field == 3)
            state = *p;
        else if (field == 4)
            ppid = (pid_t)strtol(p, NULL, 10);
        else if (field == 22)
            starttime = strtoull(p, NULL, 10);
        p = end;
        field++;
    }
    if (field <= 22 || state == 'Z' || state == 'X' || state == 'x') {
        close(dirfd);
        return false;
    }

    /* Effective UID from /proc/<pid>/status (handles non-dumpable processes) */
    uid_t euid = (uid_t)-1;
    bool got_uid = false;
    int status_fd = openat(dirfd, "status", O_RDONLY | O_CLOEXEC);
    if (status_fd >= 0) {
        char sbuf[4096];
        ssize_t sn = read(status_fd, sbuf, sizeof(sbuf) - 1);
        close(status_fd);
        if (sn > 0) {
            sbuf[sn] = '\0';
            const char *line = sbuf;
            while (*line != '\0') {
                if (strncmp(line, "Uid:", 4) == 0) {
                    unsigned long ruid = 0, eff = 0;
                    if (sscanf(line + 4, "%lu %lu", &ruid, &eff) == 2) {
                        euid = (uid_t)eff;
                        got_uid = true;
                    }
                    break;
                }
                const char *nl = strchr(line, '\n');
                if (nl == NULL)
                    break;
                line = nl + 1;
            }
        }
    }
    if (!got_uid) {
        struct stat st;
        if (fstat(dirfd, &st) != 0) {
            close(dirfd);
            return false;
        }
        euid = st.st_uid;
    }
    close(dirfd);

    meta->uid = euid;
    meta->ppid = ppid;
    meta->start_id = starttime;
    return true;
#endif
}

static char *
proc_read_cwd(pid_t pid)
{
    if (pid <= 0)
        return NULL;

#if defined(__APPLE__)
    struct proc_vnodepathinfo info;
    if (proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &info, sizeof(info)) != sizeof(info))
        return NULL;
    return info.pvi_cdir.vip_path[0] == '/' ? xstrdup(info.pvi_cdir.vip_path) : NULL;
#else
    char link[64];
    char buf[PATH_MAX];
    snprintf(link, sizeof(link), "/proc/%d/cwd", (int)pid);
    ssize_t len = readlink(link, buf, sizeof(buf) - 1);
    if (len <= 0 || buf[0] != '/')
        return NULL;
    buf[len] = '\0';
    return xstrdup(buf);
#endif
}

/* True if 'ancestor' is an ancestor of 'descendant' (walking up ppid chain). */
static bool
pid_is_ancestor(pid_t ancestor, pid_t descendant)
{
    if (!test_pid_check || ancestor <= 0 || descendant <= 0 || ancestor == descendant)
        return false;

    pid_t cur = descendant;
    for (int depth = 0; depth < 32; depth++) {
        struct proc_meta meta;
        if (!proc_read_meta(cur, &meta) || meta.ppid <= 1 || meta.ppid == cur)
            return false;
        if (meta.ppid == ancestor)
            return true;
        cur = meta.ppid;
    }
    return false;
}

/*
 * Per-terminal resume state
 */
struct ancestor_entry {
    pid_t pid;
    uint64_t start_id;
};

struct resume_record {
    pid_t pid;
    uint64_t start_id;
    bool has_start_id;
    struct ancestor_entry ancestors[MAX_ANCESTORS];
    size_t ancestor_count;
    int64_t reported_at;
    int64_t exited_at;      /* 0 while alive or not yet observed dead */
    uint64_t serial;
    uid_t uid;

    char **argv;
    size_t argc;
    char *cwd;
    bool cwd_explicit;
};

/*
 * Snapshot the ancestor chain of `pid` (starting at `ppid`) and check whether
 * `pid` is `root_pid` or a descendant of `root_pid`.
 */
static void
proc_collect_ancestors(pid_t pid, pid_t ppid, pid_t root_pid,
                       struct ancestor_entry out[static MAX_ANCESTORS],
                       size_t *out_count, bool *under_root)
{
    *out_count = 0;
    *under_root = (root_pid > 0 && pid == root_pid);

    pid_t cur = ppid;
    for (size_t depth = 0; depth < MAX_ANCESTORS && cur > 1 && cur != pid; depth++) {
        struct proc_meta ameta;
        if (!proc_read_meta(cur, &ameta))
            break;
        out[(*out_count)++] = (struct ancestor_entry){
            .pid = cur,
            .start_id = ameta.start_id,
        };
        if (root_pid > 0 && cur == root_pid)
            *under_root = true;
        if (ameta.ppid <= 1 || ameta.ppid == cur)
            break;
        cur = ameta.ppid;
    }
}

/* True if record `a` is an ancestor of record `b`. */
static bool
record_is_ancestor(const struct resume_record *a, const struct resume_record *b)
{
    if (a == NULL || b == NULL || a->pid == b->pid)
        return false;
    if (test_ancestor_fn != NULL)
        return test_ancestor_fn(a->pid, b->pid);

    for (size_t i = 0; i < b->ancestor_count; i++) {
        if (b->ancestors[i].pid == a->pid &&
            (!a->has_start_id || b->ancestors[i].start_id == a->start_id))
        {
            return true;
        }
    }
    return pid_is_ancestor(a->pid, b->pid);
}

struct pid_watermark {
    pid_t pid;
    int64_t last_time;
};

struct resume {
    char *token;
    struct resume_record *records;
    size_t count;
    struct pid_watermark *watermarks;
    size_t watermark_count;
    uint64_t serial;
};

static struct resume *
resume_of(const struct terminal *term, bool create)
{
    struct wl_window *win = term->window;
    if (win == NULL)
        return NULL;
    if (win->resume == NULL && create)
        win->resume = xcalloc(1, sizeof(*win->resume));
    return win->resume;
}

static void
record_free(struct resume_record *r)
{
    if (r->argv != NULL) {
        for (size_t i = 0; i < r->argc; i++)
            free(r->argv[i]);
        free(r->argv);
    }
    free(r->cwd);
}

void
resume_free(struct resume *resume)
{
    if (resume == NULL)
        return;
    if (resume->token != NULL) {
        resume_wipe(resume->token, strlen(resume->token));
        free(resume->token);
    }
    for (size_t i = 0; i < resume->count; i++)
        record_free(&resume->records[i]);
    free(resume->records);
    free(resume->watermarks);
    free(resume);
}

void
resume_command_free(struct resume_command *cmd)
{
    if (cmd == NULL)
        return;
    if (cmd->argv != NULL) {
        for (size_t i = 0; i < cmd->argc; i++)
            free(cmd->argv[i]);
        free(cmd->argv);
    }
    free(cmd->cwd);
    *cmd = (struct resume_command){0};
}

void
resume_set_token(struct terminal *term, const char *token)
{
    if (term == NULL || token == NULL || token[0] == '\0')
        return;
    struct resume *r = resume_of(term, true);
    if (r == NULL)
        return;
    if (r->token != NULL) {
        resume_wipe(r->token, strlen(r->token));
        free(r->token);
    }
    r->token = xstrdup(token);
}

static void
remove_record_at(struct resume *r, size_t idx)
{
    record_free(&r->records[idx]);
    memmove(&r->records[idx], &r->records[idx + 1],
            (r->count - idx - 1) * sizeof(r->records[0]));
    r->count--;
}

static void
remove_by_pid(struct resume *r, pid_t pid)
{
    for (size_t i = r->count; i-- > 0;) {
        if (r->records[i].pid == pid)
            remove_record_at(r, i);
    }
}

static int64_t
watermark_get(const struct resume *r, pid_t pid)
{
    for (size_t i = 0; i < r->watermark_count; i++) {
        if (r->watermarks[i].pid == pid)
            return r->watermarks[i].last_time;
    }
    return 0;
}

static bool
has_record_for_pid(const struct resume *r, pid_t pid)
{
    for (size_t i = 0; i < r->count; i++) {
        if (r->records[i].pid == pid)
            return true;
    }
    return false;
}

static void
watermark_set(struct resume *r, pid_t pid, int64_t t, int64_t now)
{
    for (size_t i = 0; i < r->watermark_count; i++) {
        if (r->watermarks[i].pid == pid) {
            if (t > r->watermarks[i].last_time)
                r->watermarks[i].last_time = t;
            return;
        }
    }

    /* Prune watermarks outside the time window (already rejected by window check) */
    for (size_t i = r->watermark_count; i-- > 0;) {
        if (now - r->watermarks[i].last_time > TIME_WINDOW_SECS) {
            memmove(&r->watermarks[i], &r->watermarks[i + 1],
                    (r->watermark_count - i - 1) * sizeof(r->watermarks[0]));
            r->watermark_count--;
        }
    }

    if (r->watermark_count >= MAX_RECORDS * 2) {
        /* Prefer evicting an inactive PID's oldest watermark */
        size_t victim = 0;
        bool victim_active = has_record_for_pid(r, r->watermarks[0].pid);
        for (size_t i = 1; i < r->watermark_count; i++) {
            bool active = has_record_for_pid(r, r->watermarks[i].pid);
            if ((!active && victim_active) ||
                (active == victim_active &&
                 r->watermarks[i].last_time < r->watermarks[victim].last_time))
            {
                victim = i;
                victim_active = active;
            }
        }
        memmove(&r->watermarks[victim], &r->watermarks[victim + 1],
                (r->watermark_count - victim - 1) * sizeof(r->watermarks[0]));
        r->watermark_count--;
    }
    r->watermarks = xreallocarray(
        r->watermarks, r->watermark_count + 1, sizeof(r->watermarks[0]));
    r->watermarks[r->watermark_count++] = (struct pid_watermark){.pid = pid, .last_time = t};
}

static void
evict_one_record(struct resume *r)
{
    if (r->count == 0)
        return;

    /* 1. Evict dead record with oldest exited_at */
    size_t victim = SIZE_MAX;
    for (size_t i = 0; i < r->count; i++) {
        if (r->records[i].exited_at != 0) {
            if (victim == SIZE_MAX || r->records[i].exited_at < r->records[victim].exited_at)
                victim = i;
        }
    }
    if (victim != SIZE_MAX) {
        remove_record_at(r, victim);
        return;
    }

    /* 2. Evict a descendant (whose ancestor is also tracked) with oldest serial */
    for (size_t i = 0; i < r->count; i++) {
        bool has_anc = false;
        for (size_t j = 0; j < r->count; j++) {
            if (i != j && record_is_ancestor(&r->records[j], &r->records[i])) {
                has_anc = true;
                break;
            }
        }
        if (has_anc && (victim == SIZE_MAX || r->records[i].serial < r->records[victim].serial))
            victim = i;
    }
    if (victim != SIZE_MAX) {
        remove_record_at(r, victim);
        return;
    }

    /* 3. Fallback: oldest serial */
    victim = 0;
    for (size_t i = 1; i < r->count; i++) {
        if (r->records[i].serial < r->records[victim].serial)
            victim = i;
    }
    remove_record_at(r, victim);
}

/*
 * Strict OSC 7577 validation helpers
 */
static bool
is_valid_key(const char *s, size_t len)
{
    if (len == 0)
        return false;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < 'a' || s[i] > 'z')
            return false;
    }
    return true;
}

static bool
is_valid_value(const char *s, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && strchr("_.,+/=-", c) == NULL)
            return false;
    }
    return true;
}

static bool
is_lower_hex64(const char *s)
{
    for (size_t i = 0; i < 64; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    }
    return s[64] == '\0';
}

/* Positive decimal integer [1-9][0-9]* fitting in int64_t */
static bool
parse_pos_int64(const char *s, size_t len, int64_t *out)
{
    if (len == 0 || s[0] < '1' || s[0] > '9')
        return false;
    int64_t v = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        int d = s[i] - '0';
        if (v > (INT64_MAX - d) / 10)
            return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

/* Valid UTF-8 without control characters (U+0000..001F, U+007F, U+0080..009F) */
static bool
is_valid_utf8_no_ctrl(const uint8_t *s, size_t len)
{
    for (size_t i = 0; i < len;) {
        uint8_t c = s[i];
        size_t more;
        uint32_t cp;

        if (c < 0x80) {
            more = 0;
            cp = c;
        } else if ((c & 0xe0) == 0xc0) {
            more = 1;
            cp = c & 0x1f;
        } else if ((c & 0xf0) == 0xe0) {
            more = 2;
            cp = c & 0x0f;
        } else if ((c & 0xf8) == 0xf0) {
            more = 3;
            cp = c & 0x07;
        } else {
            return false;
        }

        if (more > len - i - 1)
            return false;
        for (size_t j = 1; j <= more; j++) {
            if ((s[i + j] & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (s[i + j] & 0x3f);
        }

        static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
        if (cp < least[more] || (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff)
            return false;
        if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f))
            return false;

        i += more + 1;
    }
    return true;
}

/* Strict standard base64 decode (optional padding, strict if '=' present) + UTF-8 check */
static bool
decode_b64_utf8(const char *val, size_t len, char **out)
{
    *out = NULL;
    if (len == 0) {
        *out = xstrdup("");
        return true;
    }

    size_t pad_count = 0;
    bool seen_pad = false;
    for (size_t i = 0; i < len; i++) {
        char c = val[i];
        if (c == '=') {
            seen_pad = true;
            pad_count++;
        } else {
            if (seen_pad)
                return false;
            bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '+' || c == '/';
            if (!ok)
                return false;
        }
    }

    if (seen_pad) {
        if (len % 4 != 0 || pad_count > 2)
            return false;
    } else if (len % 4 == 1) {
        return false;
    }

    size_t padded_len = (len + 3) & ~(size_t)3;
    char *padded = xmalloc(padded_len + 1);
    memcpy(padded, val, len);
    for (size_t i = len; i < padded_len; i++)
        padded[i] = '=';
    padded[padded_len] = '\0';

    size_t decoded_len = 0;
    char *decoded = base64_decode(padded, &decoded_len);
    free(padded);
    if (decoded == NULL)
        return false;

    if (!is_valid_utf8_no_ctrl((const uint8_t *)decoded, decoded_len)) {
        free(decoded);
        return false;
    }

    char *str = xmalloc(decoded_len + 1);
    memcpy(str, decoded, decoded_len);
    str[decoded_len] = '\0';
    free(decoded);

    *out = str;
    return true;
}

static bool
is_supported_key(const char *s, size_t len)
{
    static const char *const known[] = {"pid", "time", "mac", "argv", "cwd", "clear", "need"};
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (strlen(known[i]) == len && memcmp(s, known[i], len) == 0)
            return true;
    }
    return false;
}

/*
 * Check whether an argv[0] is either an absolute POSIX path ("/...")
 * or a bare command name (non-empty, no '/', no '\', does not start with '-').
 */
static bool
valid_program_name(const char *arg0)
{
    if (arg0[0] == '\0')
        return false;
    if (arg0[0] == '/')
        return true;
    if (arg0[0] == '-')
        return false;
    if (strchr(arg0, '/') != NULL || strchr(arg0, '\\') != NULL)
        return false;
    return true;
}

void
wayl_program_resume(struct terminal *term, const char *body)
{
    if (term == NULL || body == NULL || body[0] == '\0')
        return;

    /* Reserved query body "?" MUST be ignored */
    if (strcmp(body, "?") == 0)
        return;

    /* Do not accept reports when running as root */
    if (test_pid_check && geteuid() == 0)
        return;

    struct resume *r = resume_of(term, false);
    if (r == NULL || r->token == NULL || r->token[0] == '\0')
        return;

    const size_t body_len = strlen(body);
    if (body_len > MAX_REPORT_LEN)
        return;

    /*
     * Step 1: Verify trailing `:mac=<64 hex>` BEFORE decoding anything else.
     * Failure -> IGNORE (never modifies existing records).
     */
    const char *mac_marker = strstr(body, ":mac=");
    if (mac_marker == NULL)
        return;
    /* Must be the final pair (no further ':' after ":mac=") */
    const char *mac_hex = mac_marker + 5;
    if (!is_lower_hex64(mac_hex))
        return;

    const size_t prefix_len = (size_t)(mac_marker - body);
    if (prefix_len == 0)
        return;

    struct sha256_ctx sha;
    sha256_init(&sha);
    sha256_update(&sha, (const uint8_t *)body, prefix_len);
    sha256_update(&sha, (const uint8_t *)":", 1);
    sha256_update(&sha, (const uint8_t *)r->token, strlen(r->token));
    char expected_hex[65];
    sha256_final_hex(&sha, expected_hex);
    if (!ct_eq_64(expected_hex, mac_hex))
        return;

    /*
     * Step 2: Pre-scan pairs for `time` and `pid` (still ignore-only phase for
     * missing/invalid time or out-of-window time, and check duplicates).
     */
    struct kv {
        const char *key;
        size_t key_len;
        const char *val;
        size_t val_len;
    };
    struct kv pairs[32];
    size_t pair_count = 0;

    bool malformed = false;
    bool seen_time = false, seen_pid = false;
    int64_t report_time = 0;
    int64_t report_pid_i64 = 0;

    const char *p = body;
    const char *prefix_end = body + prefix_len;
    while (p <= prefix_end) {
        const char *colon = memchr(p, ':', (size_t)(prefix_end - p));
        const char *end = colon != NULL ? colon : prefix_end;
        const char *eq = memchr(p, '=', (size_t)(end - p));

        if (eq == NULL || pair_count >= 32) {
            malformed = true;
        } else {
            size_t klen = (size_t)(eq - p);
            const char *val = eq + 1;
            size_t vlen = (size_t)(end - val);

            if (!is_valid_key(p, klen) || !is_valid_value(val, vlen)) {
                malformed = true;
            } else {
                for (size_t i = 0; i < pair_count; i++) {
                    if (pairs[i].key_len == klen && memcmp(pairs[i].key, p, klen) == 0)
                        malformed = true;
                }
                if (klen == 3 && memcmp(p, "mac", 3) == 0)
                    malformed = true;

                pairs[pair_count++] = (struct kv){p, klen, val, vlen};

                if (klen == 4 && memcmp(p, "time", 4) == 0) {
                    if (seen_time || !parse_pos_int64(val, vlen, &report_time))
                        return; /* Ignore invalid/duplicate time */
                    seen_time = true;
                } else if (klen == 3 && memcmp(p, "pid", 3) == 0) {
                    if (seen_pid || !parse_pos_int64(val, vlen, &report_pid_i64) ||
                        report_pid_i64 > (int64_t)INT_MAX)
                    {
                        /* No usable pid -> cannot identify owner -> ignore */
                        seen_pid = false;
                        malformed = true;
                    } else {
                        seen_pid = true;
                    }
                }
            }
        }

        if (colon == NULL)
            break;
        p = colon + 1;
    }

    /* Missing or out-of-window time -> IGNORE */
    if (!seen_time)
        return;
    const int64_t now = clock_now();
    const int64_t delta = report_time >= now ? (report_time - now) : (now - report_time);
    if (delta > TIME_WINDOW_SECS)
        return;

    /* No usable pid -> no owner to remove -> ignore */
    if (!seen_pid)
        return;
    const pid_t pid = (pid_t)report_pid_i64;

    /* Monotonic time check per pid -> IGNORE earlier reports */
    if (report_time < watermark_get(r, pid))
        return;

    /*
     * From here on, `mac` and `time` are verified and `pid` is known:
     * any error REJECTS the report and removes existing records for `pid`.
     */
    if (malformed) {
        remove_by_pid(r, pid);
        return;
    }

    const struct kv *kv_argv = NULL;
    const struct kv *kv_cwd = NULL;
    const struct kv *kv_clear = NULL;
    const struct kv *kv_need = NULL;

    for (size_t i = 0; i < pair_count; i++) {
        if (pairs[i].key_len == 4 && memcmp(pairs[i].key, "argv", 4) == 0)
            kv_argv = &pairs[i];
        else if (pairs[i].key_len == 3 && memcmp(pairs[i].key, "cwd", 3) == 0)
            kv_cwd = &pairs[i];
        else if (pairs[i].key_len == 5 && memcmp(pairs[i].key, "clear", 5) == 0)
            kv_clear = &pairs[i];
        else if (pairs[i].key_len == 4 && memcmp(pairs[i].key, "need", 4) == 0)
            kv_need = &pairs[i];
    }

    /* Check `need=` keys */
    if (kv_need != NULL) {
        if (kv_need->val_len == 0) {
            remove_by_pid(r, pid);
            return;
        }
        const char *np = kv_need->val;
        const char *nend = kv_need->val + kv_need->val_len;
        while (np <= nend) {
            const char *comma = memchr(np, ',', (size_t)(nend - np));
            const char *e = comma != NULL ? comma : nend;
            if (!is_valid_key(np, (size_t)(e - np)) || !is_supported_key(np, (size_t)(e - np))) {
                remove_by_pid(r, pid);
                return;
            }
            if (comma == NULL)
                break;
            np = comma + 1;
        }
    }

    /* Report must have exactly one of `argv` and `clear` */
    if ((kv_argv != NULL) == (kv_clear != NULL)) {
        remove_by_pid(r, pid);
        return;
    }

    if (kv_clear != NULL) {
        if (kv_clear->val_len != 1 || kv_clear->val[0] != '1') {
            remove_by_pid(r, pid);
            return;
        }
        watermark_set(r, pid, report_time, now);
        remove_by_pid(r, pid);
        return;
    }

    /* Decode `argv` (at least 1 element, at most MAX_ARGV) */
    if (kv_argv->val_len == 0) {
        remove_by_pid(r, pid);
        return;
    }

    char *argv_buf[MAX_ARGV];
    size_t argc = 0;
    bool argv_ok = true;

    const char *ap = kv_argv->val;
    const char *aend = kv_argv->val + kv_argv->val_len;
    while (ap <= aend) {
        if (argc >= MAX_ARGV) {
            argv_ok = false;
            break;
        }
        const char *comma = memchr(ap, ',', (size_t)(aend - ap));
        const char *e = comma != NULL ? comma : aend;
        char *elem = NULL;
        if (!decode_b64_utf8(ap, (size_t)(e - ap), &elem)) {
            argv_ok = false;
            break;
        }
        argv_buf[argc++] = elem;
        if (comma == NULL)
            break;
        ap = comma + 1;
    }

    if (!argv_ok || argc == 0 || !valid_program_name(argv_buf[0])) {
        for (size_t i = 0; i < argc; i++)
            free(argv_buf[i]);
        remove_by_pid(r, pid);
        return;
    }

    /* Optional `cwd` (must be absolute POSIX path) */
    char *cwd = NULL;
    bool cwd_explicit = false;
    if (kv_cwd != NULL) {
        if (kv_cwd->val_len == 0 ||
            !decode_b64_utf8(kv_cwd->val, kv_cwd->val_len, &cwd) ||
            cwd[0] != '/')
        {
            free(cwd);
            for (size_t i = 0; i < argc; i++)
                free(argv_buf[i]);
            remove_by_pid(r, pid);
            return;
        }
        cwd_explicit = true;
    }

    /* Validate PID against OS and session process tree when live */
    struct proc_meta meta = {0};
    struct ancestor_entry ancestors[MAX_ANCESTORS];
    size_t ancestor_count = 0;
    bool has_start_id = false;
    if (test_pid_check) {
        bool under_session = false;
        if (term->slave <= 0 || !proc_read_meta(pid, &meta) || meta.uid != geteuid()) {
            free(cwd);
            for (size_t i = 0; i < argc; i++)
                free(argv_buf[i]);
            remove_by_pid(r, pid);
            return;
        }
        proc_collect_ancestors(pid, meta.ppid, term->slave, ancestors,
                               &ancestor_count, &under_session);
        if (!under_session) {
            free(cwd);
            for (size_t i = 0; i < argc; i++)
                free(argv_buf[i]);
            remove_by_pid(r, pid);
            return;
        }
        has_start_id = true;
        if (cwd == NULL)
            cwd = proc_read_cwd(pid);
    }

    /* Accept report: update watermark, replace any prior record for `pid` */
    watermark_set(r, pid, report_time, now);
    remove_by_pid(r, pid);

    /* Opportunistically prune dead records from other PIDs */
    resume_prune(term);

    if (r->count >= MAX_RECORDS)
        evict_one_record(r);

    char **argv_heap = xmalloc((argc + 1) * sizeof(argv_heap[0]));
    for (size_t i = 0; i < argc; i++)
        argv_heap[i] = argv_buf[i];
    argv_heap[argc] = NULL;

    r->records = xreallocarray(r->records, r->count + 1, sizeof(r->records[0]));
    struct resume_record *slot = &r->records[r->count++];
    *slot = (struct resume_record){
        .pid = pid,
        .start_id = meta.start_id,
        .has_start_id = has_start_id,
        .ancestor_count = ancestor_count,
        .reported_at = report_time,
        .exited_at = 0,
        .serial = ++r->serial,
        .uid = geteuid(),
        .argv = argv_heap,
        .argc = argc,
        .cwd = cwd,
        .cwd_explicit = cwd_explicit,
    };
    if (ancestor_count > 0)
        memcpy(slot->ancestors, ancestors, ancestor_count * sizeof(ancestors[0]));
}

void
resume_prune(struct terminal *term)
{
    if (!test_pid_check || term == NULL)
        return;

    struct resume *r = resume_of(term, false);
    if (r == NULL || r->count == 0)
        return;

    const int64_t now = clock_now();
    for (size_t i = r->count; i-- > 0;) {
        struct resume_record *rec = &r->records[i];
        struct proc_meta meta;
        const bool alive = proc_read_meta(rec->pid, &meta) &&
            meta.uid == rec->uid &&
            (!rec->has_start_id || meta.start_id == rec->start_id);

        if (alive) {
            rec->exited_at = 0;
        } else if (rec->exited_at == 0) {
            rec->exited_at = now;
        } else if (now - rec->exited_at > EXIT_GRACE_SECS) {
            remove_record_at(r, i);
        }
    }
}

bool
resume_choose(struct terminal *term, struct resume_command *out)
{
    *out = (struct resume_command){0};
    if (term == NULL)
        return false;
    if (test_pid_check && geteuid() == 0)
        return false;

    struct resume *r = resume_of(term, false);
    if (r == NULL || r->count == 0)
        return false;

    const int64_t now = clock_now();

    /*
     * Partition records into live vs recently-dead (grace period for logout/
     * shutdown races). Always prefer live records over dead ones so a child
     * that exited earlier without clearing never overrides a still-running
     * parent program.
     */
    const struct resume_record *live[MAX_RECORDS];
    size_t live_count = 0;
    const struct resume_record *dead[MAX_RECORDS];
    size_t dead_count = 0;

    for (size_t i = 0; i < r->count && i < MAX_RECORDS; i++) {
        const struct resume_record *rec = &r->records[i];
        if (!test_pid_check) {
            live[live_count++] = rec;
            continue;
        }

        struct proc_meta meta;
        const bool exists = proc_read_meta(rec->pid, &meta);
        const bool alive = exists && meta.uid == rec->uid &&
            (!rec->has_start_id || meta.start_id == rec->start_id);

        if (alive) {
            live[live_count++] = rec;
        } else {
            if (rec->exited_at != 0 && now - rec->exited_at > EXIT_GRACE_SECS)
                continue;
            /* If another process took over the same PID, it died earlier */
            if (exists && rec->has_start_id && meta.start_id != rec->start_id)
                continue;
            dead[dead_count++] = rec;
        }
    }

    const struct resume_record *const *cand = live_count > 0 ? live : dead;
    const size_t cand_count = live_count > 0 ? live_count : dead_count;
    if (cand_count == 0)
        return false;

    /*
     * Order-independent ancestor preference: drop any candidate that has an
     * ancestor among the candidates, then pick the remaining record with the
     * highest serial.
     */
    const struct resume_record *best = NULL;
    for (size_t i = 0; i < cand_count; i++) {
        bool has_ancestor = false;
        for (size_t j = 0; j < cand_count; j++) {
            if (i != j && record_is_ancestor(cand[j], cand[i])) {
                has_ancestor = true;
                break;
            }
        }
        if (has_ancestor)
            continue;
        if (best == NULL || cand[i]->serial > best->serial)
            best = cand[i];
    }

    if (best == NULL)
        return false;

    out->argc = best->argc;
    out->argv = xmalloc((best->argc + 1) * sizeof(out->argv[0]));
    for (size_t i = 0; i < best->argc; i++)
        out->argv[i] = xstrdup(best->argv[i]);
    out->argv[best->argc] = NULL;
    out->cwd = best->cwd != NULL ? xstrdup(best->cwd) : NULL;
    out->cwd_explicit = best->cwd_explicit;
    out->uid = best->uid;
    return true;
}

bool
resume_command_valid(const struct resume_command *cmd)
{
    if (cmd == NULL || cmd->argv == NULL || cmd->argc == 0 || cmd->argc > MAX_ARGV)
        return false;
    if (cmd->argv[0] == NULL || !valid_program_name(cmd->argv[0]))
        return false;
    for (size_t i = 0; i < cmd->argc; i++) {
        if (cmd->argv[i] == NULL)
            return false;
        if (!is_valid_utf8_no_ctrl((const uint8_t *)cmd->argv[i], strlen(cmd->argv[i])))
            return false;
    }
    if (cmd->cwd != NULL) {
        if (cmd->cwd[0] != '/' ||
            !is_valid_utf8_no_ctrl((const uint8_t *)cmd->cwd, strlen(cmd->cwd)))
        {
            return false;
        }
    }
    return true;
}

char *
resume_escape_display(const char *s)
{
    if (s == NULL)
        return xstrdup("");

    size_t len = strlen(s);
    char *out = xmalloc(len + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        /* Keep printable ASCII; drop control chars and non-ASCII bidi overrides */
        if (c >= 0x20 && c < 0x7f)
            out[j++] = (char)c;
        else
            out[j++] = '?';
    }
    out[j] = '\0';
    return out;
}
