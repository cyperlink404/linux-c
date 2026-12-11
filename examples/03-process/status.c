#include <signal.h>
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

static void print_status(pid_t pid, int status)
{
    printf("child %d: ", (int)pid);

    if (WIFEXITED(status)) {
        printf("exited normally, code=%d\n", WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        printf("killed by signal %d (%s)%s\n",
               WTERMSIG(status), strsignal(WTERMSIG(status)),
               WCOREDUMP(status) ? ", core dumped" : "");
    } else if (WIFSTOPPED(status)) {
        printf("stopped by signal %d\n", WSTOPSIG(status));
    } else {
        printf("other status 0x%x\n", status);
    }
}

int main(void)
{
    enum { NCHILDREN = 4 };
    pid_t pids[NCHILDREN];

    for (int i = 0; i < NCHILDREN; i++) {
        pid_t pid = fork();
        if (pid == -1)
            die("fork");

        if (pid == 0) {
            switch (i) {
            case 0:
                _exit(0);
            case 1:
                _exit(42);
            case 2:
                raise(SIGSEGV);     /* 故意制造段错误 */
                _exit(1);           /* 如果信号被忽略才会到这里 */
            case 3:
                abort();            /* 发送 SIGABRT */
            }
        }
        pids[i] = pid;
    }

    for (int i = 0; i < NCHILDREN; i++) {
        int status;
        pid_t done = waitpid(pids[i], &status, 0);
        if (done == -1)
            die("waitpid");
        print_status(done, status);
    }

    return EXIT_SUCCESS;
}
