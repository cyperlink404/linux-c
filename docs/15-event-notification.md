# 第 15 章 · 事件通知深入：signalfd、timerfd、eventfd 与 epoll

> [← 上一章](14-process-scheduler.md) · [返回目录](../README.md) · [下一章：内存与性能 →](16-memory-performance.md)

第 4 章讲了信号，第 9 章讲了 `poll`。这一章把“异步事件”统一成文件描述符：信号、定时器、跨线程唤醒都可以变成可读事件，塞进同一个 `epoll` 事件循环。

## 15.1 为什么不用信号处理函数

信号处理函数的限制很多：

- 只能调用 async-signal-safe 函数；
- 可能打断 `malloc`、`printf`、锁；
- 多线程下信号会递送给任意一个未屏蔽它的线程；
- `EINTR` 会渗透到所有阻塞系统调用；
- 处理器与主循环共享数据需要极小心。

把信号变成 fd，可以：

- 在正常控制流里处理事件；
- 和 socket、timer、eventfd 一起 `epoll_wait`；
- 避免在处理器里做复杂逻辑；
- 统一做超时、退出、错误处理。

## 15.2 signalfd：把信号变成可读 fd

```c
#include <sys/signalfd.h>
#include <signal.h>

sigset_t mask;
sigemptyset(&mask);
sigaddset(&mask, SIGINT);
sigaddset(&mask, SIGTERM);

/* 先阻塞，再创建 signalfd */
sigprocmask(SIG_BLOCK, &mask, NULL);

int sfd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
```

关键点：

- **必须先阻塞信号**，否则默认动作（终止进程）会先发生；
- 多线程程序中，所有线程都要阻塞这些信号，否则可能被其他线程取走；
- `signalfd` 只是“读取待处理信号”，不会改变信号处置；
- 每次 `read` 得到一个 `struct signalfd_siginfo`，包含 `ssi_signo`、`ssi_pid`、`ssi_uid`、`ssi_code` 等；
- 队列中的标准信号会合并，实时信号会排队。

读取：

```c
struct signalfd_siginfo si;
ssize_t n = read(sfd, &si, sizeof si);
if (n == sizeof si) {
    printf("signal %u from pid %u\n", si.ssi_signo, si.ssi_pid);
}
```

完整示例：[`examples/15-events/signalfd_demo.c`](../examples/15-events/signalfd_demo.c)。

```sh
./bin/15-events/signalfd_demo
# 另开终端：kill -INT <pid>；kill -TERM <pid> 退出
```

## 15.3 timerfd：定时器也是 fd

```c
#include <sys/timerfd.h>

int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);

struct itimerspec its = {
    .it_interval = { .tv_sec = 0, .tv_nsec = 500 * 1000 * 1000 },
    .it_value    = { .tv_sec = 0, .tv_nsec = 500 * 1000 * 1000 },
};
timerfd_settime(tfd, 0, &its, NULL);
```

- `it_value` 是首次到期时间，`it_interval` 是周期；把 `it_interval` 设为 0 就是一次性定时器；
- 默认是相对时间；`TFD_TIMER_ABSTIME` 表示绝对时间；
- 到期后 fd 可读，`read` 返回一个 `uint64_t`，表示自上次读取以来到期的次数；
- **必须 read**，否则下一次不会再次触发（level-triggered 会一直可读）；
- `timerfd_gettime` 可以查询剩余时间；
- 时钟选择：`CLOCK_MONOTONIC` 不受系统时间调整影响，适合超时/周期任务；`CLOCK_REALTIME` 适合“每天 9 点”这类墙上时间。

完整示例：[`examples/15-events/timerfd_demo.c`](../examples/15-events/timerfd_demo.c)。

```sh
./bin/15-events/timerfd_demo
```

## 15.4 eventfd：轻量级唤醒计数器

```c
#include <sys/eventfd.h>

int efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
```

- 内核维护一个 64 位无符号计数器；
- `write` 加一个值（通常写 1）；
- `read` 返回当前值并清零；如果创建时加 `EFD_SEMAPHORE`，每次 `read` 减 1；
- 计数器大于 0 时 fd 可读；
- 常用于线程/进程间唤醒、事件循环通知、生产者-消费者信号；
- 写入 `0xffffffffffffffff` 会 `EINVAL`；计数值接近上限时写会阻塞或 `EAGAIN`。

完整示例：[`examples/15-events/eventfd_demo.c`](../examples/15-events/eventfd_demo.c)。

```sh
./bin/15-events/eventfd_demo
```

eventfd 和 pipe 的区别：

- eventfd 只有一个 64 位计数器，没有数据缓冲；
- 更轻量，创建开销小；
- 适合“有事件”而不是“传数据”；
- 需要传数据时用 pipe/socketpair。

## 15.5 把三者接入 epoll

`signalfd`、`timerfd`、`eventfd` 都是 fd，可以直接 `epoll_ctl(EPOLL_CTL_ADD)`。一个典型事件循环：

```c
int epfd = epoll_create1(EPOLL_CLOEXEC);

add_fd(epfd, listen_fd, EPOLLIN, &listener_tag);
add_fd(epfd, signal_fd, EPOLLIN, &signal_tag);
add_fd(epfd, timer_fd,  EPOLLIN, &timer_tag);

for (;;) {
    struct epoll_event evs[64];
    int n = epoll_wait(epfd, evs, 64, -1);
    for (int i = 0; i < n; i++) {
        if (evs[i].data.ptr == &listener_tag)
            accept_clients();
        else if (evs[i].data.ptr == &signal_tag)
            handle_signals();
        else if (evs[i].data.ptr == &timer_tag)
            handle_timer();
        else
            handle_client(evs[i].data.ptr, evs[i].events);
    }
}
```

这样主循环只有一个阻塞点，退出、超时、网络事件都在同一套状态机里处理。

## 15.6 综合示例：epoll echo 服务器

[`examples/15-events/epoll_echo_server.c`](../examples/15-events/epoll_echo_server.c) 把本章内容串起来：

- 非阻塞监听 socket + `accept4`；
- 每个客户端独立输入/输出缓冲区；
- `EPOLLIN` 读、`EPOLLOUT` 写，处理部分发送；
- `EPOLLRDHUP` 处理半关闭；
- `signalfd` 接收 `SIGINT`/`SIGTERM`，优雅退出；
- `timerfd` 每 5 秒检查空闲连接，30 秒无活动就关闭；
- 客户端数量上限、输出缓冲区上限，防止慢客户端拖垮服务器。

运行：

```sh
make
./bin/15-events/epoll_echo_server 9200
# 另开终端
./bin/09-sockets/tcp_client 127.0.0.1 9200 "hello epoll"
printf 'line1\nline2\n' | nc 127.0.0.1 9200
# Ctrl-C 或 kill -TERM <pid> 退出
```

这个服务器仍然是教学实现，生产环境还要考虑：

- TLS、协议解析、请求大小限制；
- 更精细的超时和限流；
- `EPOLLET` + 一次性读空；
- 多线程/多 reactor；
- 日志、指标、崩溃恢复。

## 15.7 常见坑

| 现象 | 原因 |
|------|------|
| `signalfd` 不触发 | 信号没有阻塞，默认动作先执行了 |
| 定时器只触发一次 | 没有 `read` timerfd，或 `it_interval` 为 0 |
| `eventfd` 永远可读 | 计数器没有清零，或忘记 read |
| 客户端卡住 | 只监听 `EPOLLIN`，输出缓冲区满时没有监听 `EPOLLOUT` |
| CPU 100% | 非阻塞 fd 返回 `EAGAIN` 后没有正确等待，或 epoll 水平触发下没有读空 |
| 信号丢失 | 标准信号会合并，实时信号才排队；不要用标准信号计数 |

## 15.8 本章示例

```sh
make
./bin/15-events/signalfd_demo
./bin/15-events/timerfd_demo
./bin/15-events/eventfd_demo
./bin/15-events/epoll_echo_server 9200
```

## 15.9 练习

1. 把 `signalfd_demo` 改成同时处理 `SIGCHLD`，在事件循环里 `waitpid(-1, ..., WNOHANG)` 回收子进程。
2. 用 `timerfd` 实现一个带超时的 `read`：5 秒没有输入就退出。
3. 用 `eventfd` 实现主线程与工作线程之间的唤醒，替代条件变量（注意配合互斥锁保护队列）。
4. 给 epoll 服务器加 `EPOLLET` 边缘触发模式，确保每次事件都把 fd 读到 `EAGAIN`。
5. 给服务器加请求长度上限和空闲超时，观察慢客户端对内存的影响。
6. 用 `strace -f -e trace=epoll_wait,epoll_ctl,accept4,recvfrom,sendto` 观察服务器状态机。

---

下一章：虚拟内存的页表、缺页、THP、malloc 内部结构，以及如何用 `perf`、eBPF 和 sanitizer 找到真正的性能/内存问题。
