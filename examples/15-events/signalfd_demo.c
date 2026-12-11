#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>

int main(void)
{
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);

    if (sigprocmask(SIG_BLOCK, &mask, NULL) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    int sfd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    if (sfd == -1) {
        perror("signalfd");
        return EXIT_FAILURE;
    }

    printf("pid=%d, send SIGINT/SIGTERM to test signalfd\n", (int)getpid());
    fflush(stdout);

    struct pollfd pfd = { .fd = sfd, .events = POLLIN };

    for (;;) {
        int ret = poll(&pfd, 1, -1);
        if (ret == -1) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }

        struct signalfd_siginfo si;
        ssize_t n = read(sfd, &si, sizeof si);
        if (n != (ssize_t)sizeof si) {
            if (n == -1 && (errno == EAGAIN || errno == EINTR))
                continue;
            perror("read signalfd");
            break;
        }

        printf("got signal %u from pid %u, code=%u\n",
               si.ssi_signo, si.ssi_pid, si.ssi_code);

        if (si.ssi_signo == SIGTERM)
            break;
    }

    close(sfd);
    return EXIT_SUCCESS;
}
