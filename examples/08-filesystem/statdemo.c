#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

static char type_char(mode_t mode)
{
    if (S_ISREG(mode))  return '-';
    if (S_ISDIR(mode))  return 'd';
    if (S_ISLNK(mode))  return 'l';
    if (S_ISCHR(mode))  return 'c';
    if (S_ISBLK(mode))  return 'b';
    if (S_ISFIFO(mode)) return 'p';
    if (S_ISSOCK(mode)) return 's';
    return '?';
}

static void mode_string(mode_t mode, char out[11])
{
    out[0] = type_char(mode);

    out[1] = (mode & S_IRUSR) ? 'r' : '-';
    out[2] = (mode & S_IWUSR) ? 'w' : '-';
    out[3] = (mode & S_IXUSR)
                 ? ((mode & S_ISUID) ? 's' : 'x')
                 : ((mode & S_ISUID) ? 'S' : '-');
    out[4] = (mode & S_IRGRP) ? 'r' : '-';
    out[5] = (mode & S_IWGRP) ? 'w' : '-';
    out[6] = (mode & S_IXGRP)
                 ? ((mode & S_ISGID) ? 's' : 'x')
                 : ((mode & S_ISGID) ? 'S' : '-');
    out[7] = (mode & S_IROTH) ? 'r' : '-';
    out[8] = (mode & S_IWOTH) ? 'w' : '-';
    out[9] = (mode & S_IXOTH)
                 ? ((mode & S_ISVTX) ? 't' : 'x')
                 : ((mode & S_ISVTX) ? 'T' : '-');
    out[10] = '\0';
}

static void format_time(time_t t, char *buf, size_t size)
{
    struct tm tm;

    if (localtime_r(&t, &tm) == NULL) {
        snprintf(buf, size, "?");
        return;
    }
    if (strftime(buf, size, "%Y-%m-%d %H:%M:%S", &tm) == 0)
        snprintf(buf, size, "?");
}

int main(int argc, char *argv[])
{
    const char *path = argc > 1 ? argv[1] : ".";

    struct stat st;
    /* lstat 不跟随符号链接；想跟随目标请改用 stat。 */
    if (lstat(path, &st) == -1)
        die("lstat");

    char mode[11];
    mode_string(st.st_mode, mode);

    char atime[32], mtime[32], ctime[32];
    format_time(st.st_atime, atime, sizeof atime);
    format_time(st.st_mtime, mtime, sizeof mtime);
    format_time(st.st_ctime, ctime, sizeof ctime);

    printf("path       : %s\n", path);
    printf("type/mode  : %s  (0%o)\n", mode, st.st_mode & 07777);
    printf("inode      : %llu\n", (unsigned long long)st.st_ino);
    printf("device     : %llu\n", (unsigned long long)st.st_dev);
    printf("links      : %llu\n", (unsigned long long)st.st_nlink);
    printf("owner      : uid=%u gid=%u\n",
           (unsigned int)st.st_uid, (unsigned int)st.st_gid);
    printf("size       : %lld bytes\n", (long long)st.st_size);
    printf("blocks     : %lld (disk %lld bytes)\n",
           (long long)st.st_blocks, (long long)st.st_blocks * 512);
    printf("atime      : %s\n", atime);
    printf("mtime      : %s\n", mtime);
    printf("ctime      : %s\n", ctime);

    if (S_ISLNK(st.st_mode)) {
        char target[4096];
        ssize_t n = readlink(path, target, sizeof target - 1);
        if (n != -1) {
            target[n] = '\0';
            printf("symlink    : -> %s\n", target);
        }
    } else if (S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode)) {
        printf("rdev       : major=%u minor=%u\n",
               major(st.st_rdev), minor(st.st_rdev));
    }

    return EXIT_SUCCESS;
}
