#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static volatile sig_atomic_t g_int_count = 0;
static volatile sig_atomic_t g_term_count = 0;
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    int saved = errno;

    switch (sig) {
    case SIGINT:
        g_int_count++;
        /* write 是 async-signal-safe 的；printf 不是。 */
        if (write(STDOUT_FILENO, "caught SIGINT\n", 14) == -1) {
            /* 处理器里不要 exit，忽略写错误即可 */
        }
        break;
    case SIGTERM:
        g_term_count++;
        if (write(STDOUT_FILENO, "caught SIGTERM, stopping\n", 25) == -1) {
        }
        g_stop = 1;
        break;
    case SIGQUIT:
        if (write(STDOUT_FILENO, "caught SIGQUIT, stopping\n", 25) == -1) {
        }
        g_stop = 1;
        break;
    default:
        break;
    }

    errno = saved;
}

static void install(int sig)
{
    struct sigaction sa;

    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGINT);
    sigaddset(&sa.sa_mask, SIGTERM);
    sigaddset(&sa.sa_mask, SIGQUIT);
    sa.sa_flags = 0;            /* 不用 SA_RESTART，靠 sigsuspend */

    if (sigaction(sig, &sa, NULL) == -1) {
        perror("sigaction");
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    sigset_t block, oldmask;

    /* 先全部阻塞，避免安装处理器和进入等待之间的竞态。 */
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGQUIT);
    if (sigprocmask(SIG_BLOCK, &block, &oldmask) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    install(SIGINT);
    install(SIGTERM);
    install(SIGQUIT);

    printf("pid=%d. Send SIGINT to count, SIGTERM/SIGQUIT to stop.\n",
           (int)getpid());
    fflush(stdout);

    while (!g_stop) {
        /* 原子地解除阻塞并睡眠，信号到达后处理器先执行。 */
        if (sigsuspend(&oldmask) == -1 && errno != EINTR) {
            perror("sigsuspend");
            break;
        }
        printf("SIGINT=%d SIGTERM=%d\n",
               (int)g_int_count, (int)g_term_count);
    }

    printf("done: SIGINT=%d SIGTERM=%d\n",
           (int)g_int_count, (int)g_term_count);
    return EXIT_SUCCESS;
}
