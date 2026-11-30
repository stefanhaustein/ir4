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

int main(void) {
    test_path_join();
    test_path_resolve();
    printf("test_path: all tests passed\n");
    return 0;
}
