#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MSGSZ 256

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

int main(void)
{
    char name[64];
    snprintf(name, sizeof name, "/lcs_mq_%d", (int)getpid());

    struct mq_attr attr = {
        .mq_maxmsg = 10,
        .mq_msgsize = MSGSZ,
    };

    mqd_t q = mq_open(name, O_CREAT | O_RDWR | O_EXCL, 0600, &attr);
    if (q == (mqd_t)-1)
        die("mq_open");

    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        for (int i = 0; i < 3; i++) {
            char msg[MSGSZ];
            int len = snprintf(msg, sizeof msg, "message #%d", i);
            /* 优先级 0..31（MQ_PRIO_MAX-1），这里用 i+1 让后发的先被优先取走。 */
            if (mq_send(q, msg, (size_t)len, (unsigned int)(i + 1)) == -1)
                die("mq_send");
            printf("child sent: %s (priority %d)\n", msg, i + 1);
        }
        fflush(stdout);
        mq_close(q);
        _exit(EXIT_SUCCESS);
    }

    /* 先等子进程把所有消息发完，保证优先级顺序可预测。 */
    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    for (int i = 0; i < 3; i++) {
        char buf[MSGSZ];
        unsigned int prio;
        ssize_t n = mq_receive(q, buf, sizeof buf, &prio);
        if (n == -1)
            die("mq_receive");
        buf[n] = '\0';
        printf("parent received: %s (priority %u)\n", buf, prio);
    }

    mq_close(q);
    mq_unlink(name);

    return WIFEXITED(status) && WEXITSTATUS(status) == 0
               ? EXIT_SUCCESS : EXIT_FAILURE;
}
