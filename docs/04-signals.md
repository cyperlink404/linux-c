# 第 4 章 · 信号：异步事件的优雅处理

> [← 上一章](03-process.md) · [返回目录](../README.md) · [下一章：管道 →](05-pipes.md)

信号是内核（或其他进程）发给进程的异步通知。它像软件中断：程序正在执行任何代码，都可能被信号打断，转去执行信号处理函数，然后再回来。

你每天都在用它：`Ctrl-C` 发 `SIGINT`，`kill` 发 `SIGTERM`，除零触发 `SIGFPE`，非法内存访问触发 `SIGSEGV`。

## 4.1 常见信号

| 信号 | 编号* | 默认动作 | 典型来源 |
|------|-------|----------|----------|
| `SIGHUP` | 1 | 终止 | 终端挂断、守护进程重载配置的约定 |
| `SIGINT` | 2 | 终止 | `Ctrl-C` |
| `SIGQUIT` | 3 | 终止 + core | `Ctrl-\` |
| `SIGKILL` | 9 | 终止 | **不可捕获、不可忽略、不可阻塞** |
| `SIGSEGV` | 11 | 终止 + core | 非法内存访问 |
| `SIGPIPE` | 13 | 终止 | 向已关闭的管道/socket 写 |
| `SIGALRM` | 14 | 终止 | `alarm`/`setitimer` 到期 |
| `SIGTERM` | 15 | 终止 | `kill`、关机，**可捕获**，用于优雅退出 |
| `SIGCHLD` | 17** | 忽略 | 子进程退出/停止 |
| `SIGSTOP` | 19** | 停止 | 不可捕获，作业控制 |
| `SIGUSR1/2` | 10/12** | 终止 | 用户自定义 |

\* 信号编号与架构有关，代码里永远用宏名。  
\** `SIGCHLD`、`SIGSTOP`、`SIGUSR1` 的编号在 x86-64 上是 17、19、10。

每个信号有三种处置方式：

1. **默认动作**：终止、终止+core、忽略、停止、继续；
2. **忽略**：`SIG_IGN`；
3. **捕获**：注册处理函数。

## 4.2 注册处理函数：用 sigaction，而不是 signal

```c
#include <signal.h>

struct sigaction {
    void     (*sa_handler)(int);
    void     (*sa_sigaction)(int, siginfo_t *, void *);
    sigset_t   sa_mask;
    int        sa_flags;
    /* ... */
};

int sigaction(int signum, const struct sigaction *act,
              struct sigaction *oldact);
```

示例：

```c
static void on_int(int sig)
{
    (void)sig;
    /* 只能调用 async-signal-safe 函数 */
}

struct sigaction sa;
memset(&sa, 0, sizeof sa);
sa.sa_handler = on_int;
sigemptyset(&sa.sa_mask);
sigaddset(&sa.sa_mask, SIGTERM);   /* 处理 SIGINT 时顺带屏蔽 SIGTERM */
sa.sa_flags = SA_RESTART;

if (sigaction(SIGINT, &sa, NULL) == -1)
    perror("sigaction");
```

为什么不用 `signal()`？

- `signal` 在不同 UNIX/历史版本中语义不一致（是否重启系统调用、是否重置处置）；
- `sigaction` 能精确控制屏蔽字和标志；
- 想要 `SA_SIGINFO` 拿到发送者 PID、附加数据，只能用 `sigaction`。

常用 `sa_flags`：

| 标志 | 作用 |
|------|------|
| `SA_RESTART` | 自动重启被中断的部分系统调用（`read`、`wait` 等） |
| `SA_NOCLDSTOP` | 子进程停止/继续时不发 `SIGCHLD` |
| `SA_SIGINFO` | 使用三参数处理器 `sa_sigaction` |
| `SA_NODEFER` | 处理本信号时不自动屏蔽它（可重入，慎用） |
| `SA_RESETHAND` | 进入处理器后恢复默认动作 |
| `SA_ONSTACK` | 在备用信号栈上执行（配合 `sigaltstack`） |

进入处理器时，内核自动把 **当前信号** 加入屏蔽字（除非 `SA_NODEFER`），`sa_mask` 里的信号也一起屏蔽，防止嵌套重入。处理器返回后恢复原屏蔽字。

## 4.3 处理器里什么能写

信号可能打断 `malloc`、`printf`、甚至 `dlopen` 的内部状态。如果处理器再调用这些非可重入函数，就可能死锁或破坏数据结构。

POSIX 定义了 **async-signal-safe** 函数清单（`man 7 signal-safety`），包括：

- `write`、`read`（对已打开 fd）、`close`
- `_exit`、`kill`、`raise`
- `sigaction`、`sigprocmask`
- `waitpid`
- `sem_post`

**不** 安全：`printf`、`malloc`/`free`、`strerror`、`syslog`、`pthread_mutex_lock`、`exit`。

实用规则：

- 处理器只设置 `volatile sig_atomic_t` 标志，或往 pipe 写一个字节；
- 真正的逻辑放在主循环；
- 需要打印时用 `write(STDERR_FILENO, ...)` 写固定字符串。

```c
static volatile sig_atomic_t g_stop = 0;

static void on_term(int sig)
{
    (void)sig;
    g_stop = 1;
}
```

`volatile sig_atomic_t` 保证读写不会被优化掉，且在信号层面是原子的。它不能保证多线程间的同步，线程要用 `atomic` 或互斥锁。

处理器还可能破坏主程序刚设置的 `errno`。严谨的写法是保存再恢复：

```c
static void on_usr1(int sig)
{
    int saved = errno;
    (void)sig;
    /* ... */
    errno = saved;
}
```

## 4.4 阻塞、未决与 sigsuspend

信号可以处于三种状态：

- **产生**（generated）：已经发出；
- **未决**（pending）：已产生但被阻塞，尚未递送；
- **递送**（delivered）：执行处理函数或默认动作。

```c
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset);
int sigpending(sigset_t *set);
```

`how` 取 `SIG_BLOCK`、`SIG_UNBLOCK`、`SIG_SETMASK`。多线程程序中应使用 `pthread_sigmask`，信号屏蔽字是每线程独立的。

### 经典竞态

```c
/* 错误写法 */
if (!g_stop)
    pause();      /* 如果信号恰好在判断后、pause 前到达，pause 会永远睡眠 */
```

`pause()` 返回时处理器已经执行完，信号不会被“记住”。正确做法是 `sigsuspend`：**原子地** 替换屏蔽字并睡眠，直到信号递送：

```c
sigset_t mask, oldmask;

sigemptyset(&mask);
sigaddset(&mask, SIGINT);
sigprocmask(SIG_BLOCK, &mask, &oldmask);

/* 安装处理器 ... */

while (!g_stop) {
    /* 临时解除屏蔽并等待；处理器返回后 sigsuspend 返回 */
    sigsuspend(&oldmask);
}
```

`sigsuspend` 返回时总是 `-1`/`EINTR`，这是正常的。示例 [`examples/04-signals/sigdemo.c`](../examples/04-signals/sigdemo.c) 用这个模式统计 `SIGINT`，收到 `SIGTERM`/`SIGQUIT` 时退出：

```sh
./bin/04-signals/sigdemo
# 另开终端：kill -INT <pid>，观察计数；kill -TERM <pid> 退出
```

### sigpending 演示

[`examples/04-signals/sigmask.c`](../examples/04-signals/sigmask.c) 展示了：

1. 阻塞 `SIGUSR1`；
2. `raise(SIGUSR1)`；
3. `sigpending` 能看到它处于未决状态；
4. 解除阻塞后处理器才运行。

```sh
./bin/04-signals/sigmask
```

## 4.5 EINTR：系统调用被信号打断

当一个阻塞中的系统调用（如 `read`、`wait`、`accept`）被信号打断，并且处理器返回后，调用通常返回 `-1`，`errno = EINTR`。

两种处理：

1. 安装处理器时加 `SA_RESTART`，内核自动重启 **部分** 调用（`read`、`write`、`wait` 等）。注意不是所有调用都支持，`poll`、`select`、`nanosleep` 等有各自语义，超时参数也可能需要重算。
2. 在代码里显式判断 `EINTR` 并重试。教程中的 I/O 循环采用这种方式，最可控。

不要把 `EINTR` 当真正的错误打印并退出，这是新手常见 bug：

```c
ssize_t n;
do {
    n = read(fd, buf, sizeof buf);
} while (n == -1 && errno == EINTR);
```

## 4.6 发送信号与定时器

```c
int kill(pid_t pid, int sig);        /* 给进程/进程组发信号 */
int raise(int sig);                  /* 给自己发 */
unsigned int alarm(unsigned int sec);/* 一次性定时器，SIGALRM */
```

`kill` 的 `pid` 参数：

| 值 | 目标 |
|----|------|
| `> 0` | 指定进程 |
| `0` | 与调用者同一进程组的所有进程 |
| `-1` | 所有有权限发送的进程（**危险**） |
| `< -1` | 进程组 `-pid` |

`kill -0 pid` 不发送信号，只做存在性/权限检查。

`alarm(5)` 在 5 秒后发 `SIGALRM`，返回旧定时器剩余秒数。需要更高精度或周期定时用 `setitimer`/`timer_create`（POSIX per-process timer）。

端口扫描、超时控制常用 `alarm` + 信号，但更推荐 `poll` 的超时参数或 `timerfd`，避免全局定时器冲突。

## 4.7 SIGCHLD 与回收子进程

子进程状态变化时，内核给父进程发 `SIGCHLD`。常见写法是在处理器里只设置标志：

```c
static volatile sig_atomic_t g_child_event = 0;

static void on_sigchld(int sig)
{
    int saved = errno;
    (void)sig;
    g_child_event = 1;
    errno = saved;
}
```

主循环里：

```c
while (waitpid(-1, &status, WNOHANG) > 0)
    handle_child(status);
```

为什么不在处理器里 `while (waitpid(...))`？可以，`waitpid` 是 async-signal-safe；但要小心多个子进程、`SA_RESTART`、以及处理器被再次打断。更现代的方案是 **self-pipe trick** 或 `signalfd`：把信号变成 fd 上的可读事件，统一进 `poll`/`epoll` 主循环。

`SA_NOCLDSTOP` 可避免子进程被 `SIGSTOP` 时也收到通知。若显式把 `SIGCHLD` 设为 `SIG_IGN`，子进程会自动被回收、不产生僵尸，但之后就 `waitpid` 不到状态了。

## 4.8 信号与进程组

终端驱动的 `Ctrl-C` 并不是给“某个程序”发信号，而是给 **前台进程组** 的所有进程发 `SIGINT`。所以管道 `a | b` 中两个进程都会收到。

shell 做作业控制时：

- 前台作业放在独立进程组，终端的前台进程组设为它；
- `Ctrl-Z` 发 `SIGTSTP`，进程组停止；
- `fg`/`bg` 发 `SIGCONT` 并切换终端控制权。

自己写 shell 时不做作业控制也能用，但 `Ctrl-C` 会同时打到 shell 和子进程；可以在等待子进程时临时忽略 `SIGINT`（第 11 章会讨论）。

## 4.9 本章示例

```sh
make
./bin/04-signals/sigdemo      # Ctrl-C 计数，kill -TERM 退出
./bin/04-signals/sigmask      # 观察未决信号
```

用一个终端运行 `sigdemo`，另一个终端执行：

```sh
kill -INT $(pgrep -n sigdemo)
kill -TERM $(pgrep -n sigdemo)
```

## 4.10 练习

1. 给 `sigdemo` 加一个 `SIGHUP` 处理：收到后重新打开一个日志文件（重载配置的雏形）。
2. 实现带超时的 `read`：用 `alarm(5)` 和 `SIGALRM` 打断阻塞读，超时后打印提示。注意 `SA_RESTART` 与 `EINTR` 的配合。
3. 写一个 `SIGCHLD` 回收器：父进程循环创建短命子进程，处理器设置标志，主循环 `waitpid(-1, ..., WNOHANG)`，用 `ps` 确认没有僵尸。
4. 用 self-pipe 改写第 3 题：处理器只 `write(pipefd[1], "x", 1)`，主循环用 `poll` 监听 pipefd 和标准输入。这是事件驱动服务器处理信号的常用模式。
5. 解释为什么 `SIGKILL` 不能捕获，为什么 `kill -9` 可能导致数据丢失。

---

想继续深入 `signalfd`、`timerfd`、`eventfd` 和统一事件循环，见[第 15 章](15-event-notification.md)。

下一章：管道如何把两个进程连起来？为什么 `ls | wc -l` 里两个进程能同时运行，而我们只看到一份输出？
