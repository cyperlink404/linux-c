#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

int main(void)
{
    int x = 1;

    /* fork 前刷新，避免缓冲区被复制到子进程。 */
    printf("before fork: pid=%d x=%d\n", (int)getpid(), x);
    fflush(stdout);

    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        x = 2;
        printf("child : pid=%d ppid=%d x=%d\n",
               (int)getpid(), (int)getppid(), x);
        fflush(stdout);         /* _exit 不会刷新 stdio 缓冲区 */
        _exit(EXIT_SUCCESS);   /* 不要用 exit：会刷新继承的缓冲区 */
    }

    printf("parent: pid=%d child=%d x=%d\n",
           (int)getpid(), (int)pid, x);   /* x 仍是 1 */

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    if (WIFEXITED(status))
        printf("child exited with %d\n", WEXITSTATUS(status));

    return EXIT_SUCCESS;
}
