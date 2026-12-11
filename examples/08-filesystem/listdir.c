#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

int main(int argc, char *argv[])
{
    const char *dirpath = argc > 1 ? argv[1] : ".";

    DIR *dir = opendir(dirpath);
    if (dir == NULL)
        die("opendir");

    int count = 0;
    struct dirent *ent;

    for (;;) {
        errno = 0;                  /* readdir 只在出错时设置 errno */
        ent = readdir(dir);
        if (ent == NULL) {
            if (errno != 0)
                perror("readdir");
            break;
        }

        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;

        char *path = NULL;
        if (asprintf(&path, "%s/%s", dirpath, ent->d_name) == -1)
            die("asprintf");

        struct stat st;
        char type = '?';
        if (lstat(path, &st) == 0)
            type = type_char(st.st_mode);
        else
            fprintf(stderr, "listdir: %s: %s\n", path, strerror(errno));

        printf("%c %s\n", type, ent->d_name);
        free(path);
        count++;
    }

    if (closedir(dir) == -1)
        die("closedir");

    printf("\n%d entries\n", count);
    return EXIT_SUCCESS;
}
