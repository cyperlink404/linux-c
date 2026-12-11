#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

int main(void)
{
    int pfd[2];
    if (pipe(pfd) == -1)
        die("pipe");

    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        /* 子进程：只保留读端。 */
        if (close(pfd[1]) == -1)
            die("child close write");

        char buf[256];
        ssize_t n;
        while ((n = read(pfd[0], buf, sizeof buf)) > 0) {
            if (write_all(STDOUT_FILENO, buf, (size_t)n) == -1)
                die("child write stdout");
        }
        if (n == -1)
            die("child read");

        if (close(pfd[0]) == -1)
            die("child close read");
        _exit(EXIT_SUCCESS);
    }

    /* 父进程：只保留写端，写完关闭以产生 EOF。 */
    if (close(pfd[0]) == -1)
        die("parent close read");

    const char *msg = "hello through the pipe\n";
    if (write_all(pfd[1], msg, strlen(msg)) == -1)
        die("parent write");

    if (close(pfd[1]) == -1)
        die("parent close write");

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "child failed\n");
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
