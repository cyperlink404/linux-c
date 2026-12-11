#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static volatile sig_atomic_t g_got = 0;

static void on_usr1(int sig)
{
    int saved = errno;
    (void)sig;
    g_got++;
    if (write(STDOUT_FILENO, "handler: delivered SIGUSR1\n", 27) == -1) {
    }
    errno = saved;
}

int main(void)
{
    sigset_t block, oldmask, pending;
    struct sigaction sa;

    /* 1. 先阻塞 SIGUSR1。 */
    sigemptyset(&block);
    sigaddset(&block, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &block, &oldmask) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    /* 2. 安装处理器。 */
    sa.sa_handler = on_usr1;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGUSR1, &sa, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    /* 3. 给自己发信号：被阻塞，所以不会立即递送。 */
    if (raise(SIGUSR1) != 0) {
        perror("raise");
        return EXIT_FAILURE;
    }

    printf("after raise: got=%d\n", (int)g_got);
    fflush(stdout);

    /* 4. 查看未决信号集合。 */
    if (sigpending(&pending) == -1) {
        perror("sigpending");
        return EXIT_FAILURE;
    }
    printf("SIGUSR1 pending: %s\n",
           sigismember(&pending, SIGUSR1) == 1 ? "yes" : "no");
    fflush(stdout);

    /* 5. 解除阻塞，处理器在这里（或稍后）执行。 */
    if (sigprocmask(SIG_SETMASK, &oldmask, NULL) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    printf("after unblock: got=%d\n", (int)g_got);
    return EXIT_SUCCESS;
}
