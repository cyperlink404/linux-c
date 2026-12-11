#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void describe_conflict(int fd, const struct flock *lock)
{
    struct flock probe = *lock;
    if (fcntl(fd, F_GETLK, &probe) == -1) {
        perror("F_GETLK");
        return;
    }

    if (probe.l_type == F_UNLCK) {
        printf("no conflicting lock reported\n");
        return;
    }

    printf("conflict: type=%s pid=%d range=%lld..%lld\n",
           probe.l_type == F_RDLCK ? "read" : "write",
           (int)probe.l_pid,
           (long long)probe.l_start,
           probe.l_len == 0 ? -1LL : (long long)(probe.l_start + probe.l_len));
}

int main(int argc, char *argv[])
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s PATH [SECONDS] [--wait]\n", argv[0]);
        return EXIT_FAILURE;
    }

    const char *path = argv[1];
    int seconds = argc > 2 ? atoi(argv[2]) : 3;
    int wait_lock = argc > 3 && strcmp(argv[3], "--wait") == 0;

    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd == -1) {
        perror("open");
        return EXIT_FAILURE;
    }

    struct flock lock = {
        .l_type = F_WRLCK,
        .l_whence = SEEK_SET,
        .l_start = 0,
        .l_len = 0,             /* 0 表示到文件末尾 */
    };

    int cmd = wait_lock ? F_SETLKW : F_SETLK;
    int ret;
    do {
        ret = fcntl(fd, cmd, &lock);
    } while (ret == -1 && errno == EINTR && wait_lock);

    if (ret == -1) {
        if (errno == EACCES || errno == EAGAIN) {
            printf("lock busy: another process holds a conflicting lock\n");
            describe_conflict(fd, &lock);
        } else {
            perror("F_SETLK");
        }
        close(fd);
        return EXIT_FAILURE;
    }

    printf("pid %d holds write lock on %s for %d second(s)\n",
           (int)getpid(), path, seconds);
    fflush(stdout);
    sleep((unsigned int)seconds);

    lock.l_type = F_UNLCK;
    if (fcntl(fd, F_SETLK, &lock) == -1)
        perror("unlock");

    close(fd);
    return EXIT_SUCCESS;
}
