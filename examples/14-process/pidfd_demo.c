#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        return EXIT_FAILURE;
    }

    if (pid == 0) {
        usleep(500 * 1000);
        _exit(7);
    }

    int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
    if (pidfd == -1) {
        perror("pidfd_open");
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        return EXIT_FAILURE;
    }

    struct pollfd pfd = {
        .fd = pidfd,
        .events = POLLIN,
    };

    printf("waiting for child %d via pidfd...\n", (int)pid);
    int ret = poll(&pfd, 1, 5000);
    if (ret == -1) {
        perror("poll");
    } else if (ret == 0) {
        printf("timeout, killing child\n");
        syscall(SYS_pidfd_send_signal, pidfd, SIGKILL, NULL, 0);
    } else {
        printf("pidfd became readable (child exited)\n");
    }

    int status;
    if (waitpid(pid, &status, 0) == -1) {
        perror("waitpid");
        close(pidfd);
        return EXIT_FAILURE;
    }
    close(pidfd);

    if (WIFEXITED(status))
        printf("child exit code = %d\n", WEXITSTATUS(status));
    else if (WIFSIGNALED(status))
        printf("child killed by signal %d\n", WTERMSIG(status));

    return EXIT_SUCCESS;
}
