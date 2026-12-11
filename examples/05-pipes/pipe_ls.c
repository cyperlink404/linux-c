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
    int pfd[2];
    if (pipe(pfd) == -1)
        die("pipe");

    /* 第一个子进程：ls -l /，stdout 重定向到管道写端。 */
    pid_t ls_pid = fork();
    if (ls_pid == -1)
        die("fork ls");

    if (ls_pid == 0) {
        if (dup2(pfd[1], STDOUT_FILENO) == -1)
            die("dup2 ls");
        close(pfd[0]);
        close(pfd[1]);
        execlp("ls", "ls", "-l", "/", (char *)NULL);
        perror("execlp ls");
        _exit(127);
    }

    /* 第二个子进程：wc -l，stdin 重定向到管道读端。 */
    pid_t wc_pid = fork();
    if (wc_pid == -1)
        die("fork wc");

    if (wc_pid == 0) {
        if (dup2(pfd[0], STDIN_FILENO) == -1)
            die("dup2 wc");
        close(pfd[0]);
        close(pfd[1]);
        execlp("wc", "wc", "-l", (char *)NULL);
        perror("execlp wc");
        _exit(127);
    }

    /* 父进程不参与数据流，两个管道 fd 都要关闭。 */
    close(pfd[0]);
    close(pfd[1]);

    int status;
    if (waitpid(ls_pid, &status, 0) == -1)
        die("waitpid ls");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fprintf(stderr, "ls failed\n");

    if (waitpid(wc_pid, &status, 0) == -1)
        die("waitpid wc");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fprintf(stderr, "wc failed\n");

    return EXIT_SUCCESS;
}
