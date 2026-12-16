/* rt_posix.c - Portable POSIX C runtime shims for IR4th ARM64 (macOS & Linux) */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif

#include <dirent.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifdef IR4_JIT_EMBED
static const char *rt_prog_name = NULL;
static int rt_user_argc = 0;
static char **rt_user_argv = NULL;

void ir4_jit_set_args(const char *prog, int argc, char **argv) {
    rt_prog_name = prog;
    rt_user_argc = (argc > 0 && argv) ? argc : 0;
    rt_user_argv = rt_user_argc ? argv : NULL;
}

int64_t __ir4_rt_argc(void) { return rt_prog_name ? (int64_t)(1 + rt_user_argc) : 0; }

const char *__ir4_rt_argv(int64_t idx) {
    if (idx == 0)
        return rt_prog_name;
    if (idx > 0 && idx <= (int64_t)rt_user_argc)
        return rt_user_argv[idx - 1];
    return NULL;
}
#else
static int rt_argc = 0;
static char **rt_argv = NULL;

int64_t __ir4_rt_argc(void) { return (int64_t)rt_argc; }

const char *__ir4_rt_argv(int64_t idx) {
    if (idx >= 0 && idx < (int64_t)rt_argc && rt_argv)
        return rt_argv[idx];
    return NULL;
}
#endif

int64_t __ir4_rt_winsize(int64_t *cols, int64_t *rows) {
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        if (cols)
            *cols = (int64_t)ws.ws_col;
        if (rows)
            *rows = (int64_t)ws.ws_row;
        return 0;
    }
    return -1;
}

int64_t __ir4_rt_millis(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

static int rt_tty_state = 0;
static struct termios rt_orig_tty;

int64_t __ir4_rt_rawmode(int64_t on) {
    if (on) {
        struct termios raw;
        if (rt_tty_state != 0)
            return (int64_t)rt_tty_state;
        if (!isatty(0) || tcgetattr(0, &rt_orig_tty) != 0) {
            rt_tty_state = -1;
            return -1;
        }
        raw = rt_orig_tty;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &raw);
        rt_tty_state = 1;
        return 1;
    }
    if (rt_tty_state == 1) {
        tcsetattr(0, TCSANOW, &rt_orig_tty);
        rt_tty_state = 0;
    }
    return 0;
}

int64_t __ir4_rt_keyavail(int64_t timeout_ms) {
    struct pollfd pfd;
    pfd.fd = 0;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, (int)timeout_ms) > 0 && (pfd.revents & POLLIN))
        return 1;
    return 0;
}

int64_t __ir4_rt_stat(const char *path, int64_t *out_size, int64_t *out_mtime, int64_t *out_flags) {
    struct stat st;
    int64_t is_dir;
    int64_t sz;
    int64_t flags;
    if (!path || stat(path, &st) != 0)
        return -1;
    is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
    sz = is_dir ? 0 : (st.st_size > 2147483647LL ? 2147483647LL : (int64_t)st.st_size);
    flags = is_dir | ((st.st_mode & S_IWUSR) ? 0 : 2);
    if (out_size)
        *out_size = sz;
    if (out_mtime)
        *out_mtime = (int64_t)st.st_mtime;
    if (out_flags)
        *out_flags = flags;
    return 0;
}

int64_t __ir4_rt_dirread(void *dirp, char *name_buf, int64_t max_len, int64_t *out_is_dir) {
    struct dirent *ent;
    if (!dirp || !name_buf || max_len < 0)
        return -1;
    while ((ent = readdir((DIR *)dirp)) != NULL) {
        size_t len;
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        len = strlen(ent->d_name);
        if ((int64_t)len > max_len)
            return -1;
        if (len > 0)
            memcpy(name_buf, ent->d_name, len);
        if ((int64_t)len < max_len)
            name_buf[len] = '\0';
        if (out_is_dir) {
#ifdef DT_DIR
            *out_is_dir = (ent->d_type == DT_DIR) ? 1 : 0;
#else
            *out_is_dir = 0;
#endif
        }
        return (int64_t)len;
    }
    return 0;
}

#ifndef IR4_JIT_EMBED
extern int64_t __ir4_entry(void);

int main(int argc, char **argv) {
    rt_argc = argc;
    rt_argv = argv;
    return (int)__ir4_entry();
}
#endif
