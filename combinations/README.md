# 系统调用组合设计

单个系统调用很容易查 man page；难的是**把多个调用组合成一个正确、可维护的系统**。比如：

- 只用 `epoll` 不够，fd 必须是非阻塞的，否则一个慢客户端会卡死整个循环；
- 只用 `pipe` 不够，还要 `fork`、`dup2`、`exec`、`waitpid`，并处理 `SIGPIPE`；
- 只用 `fcntl` 加锁不够，还要考虑 `fork`、`close`、`fsync`、`rename` 的语义；
- `signalfd`、`timerfd`、`eventfd` 单独都简单，组合进一个 `epoll` 才有价值。

这一篇不复述 API，而是分析这些“组合技”的约束和设计取舍。每个模式都对应仓库里可运行的示例。

## 模式总览

| 模式 | 核心组合 | 解决的问题 |
|------|----------|------------|
| [01](01-epoll-fcntl.md) | `fcntl(O_NONBLOCK)` + `accept4` + `epoll` | 单线程/多路复用网络服务 |
| [02](02-pipe-fork-exec.md) | `pipe` + `dup2` + `fork` + `exec` + `waitpid` | shell 管道、重定向、子进程 |
| [03](03-signalfd-timerfd-eventfd.md) | `signalfd` + `timerfd` + `eventfd` + `epoll` | 统一事件循环、优雅退出、唤醒 |
| [04](04-locks-fsync-rename.md) | `fcntl` 锁 + `fsync` + `rename` + `mmap` | 多进程安全、原子持久化更新 |
| [05](05-shm-semaphore.md) | `shm_open` + `ftruncate` + `mmap` + `sem_open` | 跨进程共享大块数据 |
| [06](06-pidfd-epoll.md) | `pidfd_open` + `epoll` + `waitpid` | 无 PID 复用竞态的子进程管理 |
| [07](07-sendfile-splice-epoll.md) | `sendfile`/`splice` + 非阻塞 socket + `EPOLLOUT` | 零拷贝与背压 |
| [08](08-inotify-epoll.md) | `inotify` + `epoll` + `fcntl` | 文件事件接入统一事件循环 |

## 组合的第一原则：fd 的生命周期

所有组合最终都落到 fd 上。先问四个问题：

1. **谁创建 fd？** `open`/`socket`/`pipe`/`eventfd`/`timerfd`/`signalfd`/`inotify_init`/`memfd_create`；
2. **谁拥有 fd？** 创建者负责 `close`；`dup` 后引用计数增加；
3. **fd 在 `exec` 后是否保留？** 默认保留；不想保留就设 `FD_CLOEXEC`/用 `O_CLOEXEC`/`accept4`/`pipe2`；
4. **fd 是阻塞还是非阻塞？** 要放进 `epoll` 的 fd 通常必须非阻塞，否则回调里一次 `read/write` 就可能卡住整个循环。

`fcntl` 在这四个问题里出现两次：

```c
/* 修改打开文件描述的状态：O_NONBLOCK/O_APPEND/... */
int flags = fcntl(fd, F_GETFL);
fcntl(fd, F_SETFL, flags | O_NONBLOCK);

/* 修改单个 fd 的标志：exec 时关闭 */
int fdflags = fcntl(fd, F_GETFD);
fcntl(fd, F_SETFD, fdflags | FD_CLOEXEC);
```

## 组合的第二原则：错误是状态机的一部分

组合调用会产生组合错误：

- `epoll_wait` 返回可读，但 `read` 返回 `EAGAIN`（水平触发下正常）；
- `send` 只写了一部分，剩下要等 `EPOLLOUT`；
- `waitpid` 被信号打断，要重试；
- `fsync` 失败，前面的 `write` 也不能当作已提交；
- `sem_wait` 被 `EINTR` 打断，要重试；
- `fork` 后子进程继承了锁/缓冲区/信号处置，必须清理。

每篇都会列出“这个组合特有的坑”。

## 组合的第三原则：先画 fd/进程/事件图

写代码前画三张图：

```text
fd 图：  0/1/2、listen fd、client fd、pipe 两端、epoll fd、signal/timer/event fd
进程图：父进程、子进程、谁 wait 谁、谁继承哪些 fd
事件图：哪些 fd 注册到哪个 epoll、读/写/错误事件分别怎么处理
```

图清楚了，代码基本就出来了。图不清楚，调试时会不断出现“为什么读不到 EOF”“为什么 epoll 不触发”“为什么子进程卡住”。

## 与教程的关系

这些组合不是新知识，而是把前面章节拼起来：

- 第 2 章：fd、`O_NONBLOCK`、`FD_CLOEXEC`、`dup`；
- 第 3 章：`fork/exec/wait`；
- 第 4 章：信号与 `sigprocmask`；
- 第 5 章：`pipe`/`dup2`；
- 第 6 章：共享内存/信号量；
- 第 9 章：socket/`poll`；
- 第 15 章：`signalfd/timerfd/eventfd/epoll`；
- 第 17 章：`fcntl` 锁与标志。

如果你还没有读这些章节，建议先看对应基础，再回来读组合。

---

下一篇：[01 · epoll + fcntl：非阻塞事件循环](01-epoll-fcntl.md)
