/* test_path.c - Unit tests for path_join and path_resolve (POSIX & Amiga ':') */
#include "ir4.h"
#include "path.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ir4_die(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static void expect_str(const char *label, const char *got, const char *want) {
    if (strcmp(got, want) == 0)
        return;
    fprintf(stderr, "FAIL %s:\n  got : \"%s\"\n  want: \"%s\"\n", label, got, want);
    exit(1);
}

static void test_path_join(void) {
    expect_str("join posix", path_join("lib/amiga", "file.ir4"), "lib/amiga/file.ir4");
    expect_str("join trailing slash", path_join("lib/amiga/", "file.ir4"), "lib/amiga/file.ir4");
    expect_str("join amiga drive", path_join("DH0:", "fibo.ir4"), "DH0:fibo.ir4");
    expect_str("join amiga subdir", path_join("DH0:lib", "file.ir4"), "DH0:lib/file.ir4");
    expect_str("join empty base", path_join("", "file.ir4"), "file.ir4");
}

static void test_path_resolve(void) {
    expect_str("resolve posix", path_resolve("src/main.ir4", "util.ir4"), "src/util.ir4");
    expect_str("resolve dot slash", path_resolve("src/main.ir4", "./util.ir4"), "src/util.ir4");
    expect_str("resolve posix abs", path_resolve("src/main.ir4", "/abs.ir4"), "/abs.ir4");
    expect_str("resolve amiga drive", path_resolve("DH0:fibo.ir4", "rtl.ir4"), "DH0:rtl.ir4");
    expect_str("resolve amiga subdir", path_resolve("DH0:src/main.ir4", "util.ir4"), "DH0:src/util.ir4");
    expect_str("resolve amiga rel colon", path_resolve("DH0:main.ir4", "RAM:tmp.ir4"), "RAM:tmp.ir4");
    expect_str("resolve null base", path_resolve(NULL, "./main.ir4"), "main.ir4");
}

static const char **mock_args;
static int mock_neg_idx = -1;
static int mock_overrun_idx = -1;

static int mock_sysargv(int idx, char *buf, int max) {
    const char *s = mock_args[idx];
    int len = (int)strlen(s);
    int copy_len = len < max ? len : max;
    if (idx == mock_neg_idx)
        return -1;
    memcpy(buf, s, (size_t)copy_len);
    if (idx == mock_overrun_idx)
        return max + 10;
    return copy_len;
}

static void test_collect_sysargv(void) {
    char *argv[5];
    char buf[64];
    const char *normal[] = {"ir4c", "-t", "amiga", "hello.ir4"};
    const char *many[] = {"ir4c", "a", "b", "c", "d", "e"};
    const char *long_args[] = {"ir4c", "12345678901234567890", "extra"};
    int argc;

    mock_neg_idx = -1;
    mock_overrun_idx = -1;

    mock_args = normal;
    argc = path_collect_sysargv(4, mock_sysargv, argv, 5, buf, 64);
    if (argc != 4 || argv[4] != NULL) {
        fprintf(stderr, "FAIL sysargv normal argc=%d\n", argc);
        exit(1);
    }
    expect_str("sysargv[0]", argv[0], "ir4c");
    expect_str("sysargv[1]", argv[1], "-t");
    expect_str("sysargv[2]", argv[2], "amiga");
    expect_str("sysargv[3]", argv[3], "hello.ir4");

    /* raw_argc < 1 clamps to 1 */
    argc = path_collect_sysargv(0, mock_sysargv, argv, 5, buf, 64);
    if (argc != 1 || argv[1] != NULL) {
        fprintf(stderr, "FAIL sysargv argc<1\n");
        exit(1);
    }
    expect_str("sysargv[0] min", argv[0], "ir4c");

    /* raw_argc >= max_args clamps to max_args - 1 */
    mock_args = many;
    argc = path_collect_sysargv(6, mock_sysargv, argv, 5, buf, 64);
    if (argc != 4 || argv[4] != NULL) {
        fprintf(stderr, "FAIL sysargv max_args clamp argc=%d\n", argc);
        exit(1);
    }
    expect_str("sysargv[3] clamp", argv[3], "c");

    /* negative sysargv return yields empty string; buffer exhaustion stops cleanly */
    mock_args = long_args;
    mock_neg_idx = 0;
    mock_overrun_idx = 1;
    argc = path_collect_sysargv(3, mock_sysargv, argv, 5, buf, 16);
    if (argc != 2 || argv[2] != NULL) {
        fprintf(stderr, "FAIL sysargv buf limit argc=%d\n", argc);
        exit(1);
    }
    expect_str("sysargv neg", argv[0], "");
    expect_str("sysargv clamped", argv[1], "12345678901234");
}

int main(void) {
    test_path_join();
    test_path_resolve();
    test_collect_sysargv();
    printf("test_path: all tests passed\n");
    return 0;
}
