#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define N 1000000L

static double now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

int main(void)
{
    volatile long sink = 0;
    double t0, t1;

    t0 = now_ns();
    for (long i = 0; i < N; i++)
        sink += getpid();
    t1 = now_ns();
    printf("getpid()                 : %8.1f ns/call\n", (t1 - t0) / N);

    t0 = now_ns();
    for (long i = 0; i < N; i++)
        sink += syscall(SYS_getpid);
    t1 = now_ns();
    printf("syscall(SYS_getpid)      : %8.1f ns/call\n", (t1 - t0) / N);

    struct timespec ts;
    t0 = now_ns();
    for (long i = 0; i < N; i++)
        sink += clock_gettime(CLOCK_MONOTONIC, &ts);
    t1 = now_ns();
    printf("clock_gettime() (vDSO?)  : %8.1f ns/call\n", (t1 - t0) / N);

    t0 = now_ns();
    for (long i = 0; i < N; i++)
        sink += syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
    t1 = now_ns();
    printf("syscall(clock_gettime)   : %8.1f ns/call\n", (t1 - t0) / N);

    return sink == 12345 ? 1 : 0;   /* 防止循环被优化掉 */
}
