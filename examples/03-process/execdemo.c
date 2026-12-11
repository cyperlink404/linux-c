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

int main(void)
{
    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        /* 子进程：用 ls 替换自己。成功则永不返回。 */
        execlp("ls", "ls", "-l", "/", (char *)NULL);
        perror("execlp");
        _exit(127);            /* 127 是 shell 表示“命令未找到”的约定 */
    }

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    if (WIFEXITED(status))
        printf("ls exited with %d\n", WEXITSTATUS(status));
    else if (WIFSIGNALED(status))
        printf("ls killed by signal %d (%s)\n",
               WTERMSIG(status), strsignal(WTERMSIG(status)));

    return EXIT_SUCCESS;
}
