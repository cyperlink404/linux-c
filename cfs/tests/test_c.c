#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cfs.h"

static int failures = 0;

static void check(int cond, const char *what)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s (last_error=%s)\n", what, cfs_last_error());
        failures++;
    } else {
        printf("ok: %s\n", what);
    }
}

int main(void)
{
    const char *base = "/tmp/cfs-abi-demo";
    cfs_status st;

    st = cfs_init();
    check(st == CFS_OK, "cfs_init");

    cfs_remove_all(base);
    st = cfs_create_dirs(base);
    check(st == CFS_OK, "cfs_create_dirs");
    st = cfs_create_dir("/tmp/cfs-abi-demo/sub");
    check(st == CFS_OK, "cfs_create_dir");

    const char *hello = "hello";
    st = cfs_write_file("/tmp/cfs-abi-demo/a.txt", hello, strlen(hello));
    check(st == CFS_OK, "cfs_write_file");

    st = cfs_append_file("/tmp/cfs-abi-demo/a.txt", " world", 6);
    check(st == CFS_OK, "cfs_append_file");

    cfs_buffer buf = {0};
    st = cfs_read_file("/tmp/cfs-abi-demo/a.txt", &buf);
    check(st == CFS_OK, "cfs_read_file");
    check(buf.len == 11 && memcmp(buf.data, "hello world", 11) == 0, "file contents");
    cfs_buffer_free(&buf);

    cfs_stat info;
    st = cfs_stat_path("/tmp/cfs-abi-demo/a.txt", &info);
    check(st == CFS_OK && info.type == CFS_TYPE_FILE && info.size == 11,
          "cfs_stat_path");

    int exists = 0;
    st = cfs_exists("/tmp/cfs-abi-demo/a.txt", &exists);
    check(st == CFS_OK && exists == 1, "cfs_exists yes");
    st = cfs_exists("/tmp/cfs-abi-demo/missing.txt", &exists);
    check(st == CFS_OK && exists == 0, "cfs_exists no");

    st = cfs_copy_file("/tmp/cfs-abi-demo/a.txt", "/tmp/cfs-abi-demo/sub/b.txt", 0);
    check(st == CFS_OK, "cfs_copy_file");
    st = cfs_copy_file("/tmp/cfs-abi-demo/a.txt", "/tmp/cfs-abi-demo/sub/b.txt", 0);
    check(st == CFS_ERR_ALREADY_EXISTS, "copy without overwrite fails");
    st = cfs_copy_file("/tmp/cfs-abi-demo/a.txt", "/tmp/cfs-abi-demo/sub/b.txt", 1);
    check(st == CFS_OK, "copy overwrite");

    st = cfs_rename("/tmp/cfs-abi-demo/sub/b.txt", "/tmp/cfs-abi-demo/sub/c.txt");
    check(st == CFS_OK, "cfs_rename");

    cfs_dir *dir = NULL;
    st = cfs_dir_open("/tmp/cfs-abi-demo/sub", &dir);
    check(st == CFS_OK, "cfs_dir_open");

    int found = 0;
    cfs_dirent ent;
    while ((st = cfs_dir_next(dir, &ent)) == CFS_OK) {
        printf("  entry: %s (type=%d)\n", ent.name, (int)ent.type);
        if (strcmp(ent.name, "c.txt") == 0)
            found = 1;
    }
    check(st == CFS_END, "cfs_dir_next end");
    check(found, "directory contains renamed file");
    cfs_dir_close(dir);

    cfs_buffer joined = {0};
    st = cfs_path_join("/tmp", "cfs-abi-demo/a.txt", &joined);
    check(st == CFS_OK && strcmp((char *)joined.data, "/tmp/cfs-abi-demo/a.txt") == 0,
          "cfs_path_join");
    cfs_buffer_free(&joined);

    st = cfs_remove("/tmp/cfs-abi-demo/a.txt");
    check(st == CFS_OK, "cfs_remove file");
    st = cfs_remove_all(base);
    check(st == CFS_OK, "cfs_remove_all");

    cfs_deinit();
    printf("%s\n", failures ? "C ABI TEST FAILED" : "C ABI TEST OK");
    return failures ? 1 : 0;
}
