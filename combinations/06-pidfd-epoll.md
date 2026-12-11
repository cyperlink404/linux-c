# 06 · pidfd + epoll + waitpid

> [返回组合目录](README.md)

## 问题

父进程要等待子进程退出，并可能需要：

- 超时后杀死子进程；
- 同时管理很多子进程；
- 避免 PID 复用竞态。

传统 `kill(pid, sig)` 的问题是：拿到 PID 后子进程退出、PID 被系统复用，信号可能发给新进程。**pidfd** 用 fd 稳定引用一个进程。

## API 拼图

| API | 作用 |
|-----|------|
| `pidfd_open(pid, flags)` | 获取进程的 fd |
| `epoll_ctl(ADD, pidfd, EPOLLIN)` | 等进程退出 |
| `pidfd_send_signal(pidfd, sig, ...)` | 安全发信号 |
| `waitpid(pid, &status, ...)` | 回收僵尸、拿退出状态 |
| `close(pidfd)` | 释放引用 |
| `fcntl(F_SETFD, FD_CLOEXEC)` / `PIDFD_NONBLOCK` | 可选标志 |

## 代码骨架

仓库示例：[`examples/14-process/pidfd_demo.c`](../examples/14-process/pidfd_demo.c)。

```c
pid_t pid = fork();
if (pid == 0) {
    sleep(2);
    _exit(0);
}

int pidfd = syscall(SYS_pidfd_open, pid, 0);
if (pidfd == -1)
    die("pidfd_open");

struct epoll_event ev = {
    .events = EPOLLIN,
    .data.fd = pidfd,
};
epoll_ctl(epfd, EPOLL_CTL_ADD, pidfd, &ev);

/* 其他事件 ...... */

if (events[i].data.fd == pidfd) {
    /* 进程已退出 */
    int status;
    waitpid(pid, &status, 0);
    close(pidfd);
}
```

超时后杀进程：

```c
syscall(SYS_pidfd_send_signal, pidfd, SIGKILL, NULL, 0);
```

## 关键交互

### 1. pidfd 不是僵尸回收器

`pidfd` 可读只表示“进程状态变化（退出）”，**不回收僵尸**。仍然要 `waitpid`。

顺序：

1. epoll 报告 pidfd 可读；
2. `waitpid(pid, &status, 0)` 回收；
3. `close(pidfd)`。

如果先 close pidfd，再 waitpid，也能回收，但会失去“用 fd 标识进程”的意义。

### 2. pidfd 避免 PID 复用

`kill(pid, SIGTERM)` 在 PID 被复用后可能打到新进程；`pidfd_send_signal(pidfd, ...)` 绑定的是当初的进程/打开文件描述，不会打到复用的 PID。

### 3. 与 SIGCHLD 的分工

`SIGCHLD` 适合“有子进程状态变化”的通知，但不携带是哪一个（除非用 `siginfo`），多子进程时容易乱。

pidfd 适合：

- 每个子进程一个 fd，事件循环里精确等待；
- 超时/取消；
- supervisor/进程管理器。

两者可以混用，但不要重复回收同一个子进程。

### 4. pidfd 也可以 poll

`poll`/`epoll` 都支持 pidfd。如果不方便加进 epoll：

```c
struct pollfd pfd = { .fd = pidfd, .events = POLLIN };
poll(&pfd, 1, timeout_ms);
```

### 5. 生命周期

- `pidfd_open` 增加对进程的引用；进程退出后 fd 仍可读；
- `close` 释放；
- 进程退出后，pidfd 不会自动关闭；
- 不要对已 close 的 pidfd 再 `epoll_ctl`。

## 常见坑

| 现象 | 原因 |
|------|------|
| 僵尸进程 | 只等 pidfd，没有 waitpid |
| 信号打错进程 | 用 PID 而不是 pidfd |
| epoll 不触发 | pidfd 没有加入 epoll，或进程还没退出 |
| `pidfd_open` 失败 | 内核版本低/权限不足/PID 不存在 |
| 多次 wait | pidfd 和 SIGCHLD 都回收同一个子进程 |

## 小实验

```sh
./bin/14-process/pidfd_demo
strace -f -e trace=pidfd_open,pidfd_send_signal,wait4,epoll_ctl,epoll_wait ./bin/14-process/pidfd_demo
```

## 练习

1. 用 epoll 管理 10 个子进程，全部退出后打印各自状态。
2. 给每个子进程加超时：到期用 `pidfd_send_signal` 杀，再 waitpid。
3. 用 pidfd 实现一个简易 supervisor：子进程崩溃自动重启。
4. 比较 `SIGCHLD` + waitpid 和 pidfd + waitpid 的代码复杂度。
5. 用 `PIDFD_NONBLOCK` 打开 pidfd，配合 `EPOLLET` 使用。

---

下一篇：[07 · sendfile/splice + 非阻塞 + EPOLLOUT](07-sendfile-splice-epoll.md)
