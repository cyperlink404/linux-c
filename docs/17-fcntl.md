# 第 17 章 · fcntl：文件描述符的控制面

> [← 上一章](16-memory-performance.md) · [返回目录](../README.md) · [速查表](cheatsheet.md)

`read/write` 负责数据，`fcntl` 负责**控制**：改 fd 标志、改打开文件状态、复制 fd、加文件锁、设置异步通知、调整管道容量。它不像 `open/read/write` 那样天天出现在教程里，但排查“为什么这个 fd 没关闭”“为什么锁没释放”“为什么非阻塞没生效”时，最后往往都会落到 `fcntl`。

本章按“命令族”讲，不按 man page 顺序堆砌。

## 17.1 原型与返回值

```c
#include <fcntl.h>

int fcntl(int fd, int op, ... /* arg */);
```

`fcntl` 是可变参数函数，第三个参数的类型取决于 `op`：

| 命令族 | 第三个参数 |
|--------|------------|
| `F_GETFD`/`F_SETFD` | `int`（fd 标志） |
| `F_GETFL`/`F_SETFL` | `int`（状态标志） |
| `F_DUPFD`/`F_DUPFD_CLOEXEC` | `int`（最小 fd 号） |
| `F_GETLK`/`F_SETLK`/`F_SETLKW` | `struct flock *` |
| `F_OFD_GETLK`/`F_OFD_SETLK`/`F_OFD_SETLKW` | `struct flock *` |
| `F_GETOWN`/`F_SETOWN` | `pid_t`/`int` |
| `F_GETSIG`/`F_SETSIG` | `int` |
| `F_GETPIPE_SZ`/`F_SETPIPE_SZ` | `int` |
| `F_ADD_SEALS`/`F_GET_SEALS` | `int` |

返回值也随命令变化：

- `F_GETFD`/`F_GETFL`/`F_GETOWN`/`F_GETSIG`/`F_GETPIPE_SZ` 等返回查询结果；
- `F_SETFD`/`F_SETFL`/`F_SETLK` 等成功返回 0；
- `F_DUPFD`/`F_DUPFD_CLOEXEC` 返回新的 fd；
- 失败统一返回 `-1` 并设置 `errno`。

常见错误：

| errno | 场景 |
|-------|------|
| `EBADF` | fd 无效，或锁类型与打开模式不匹配 |
| `EINVAL` | 命令不支持、参数非法、fd 类型不支持 |
| `EACCES`/`EAGAIN` | `F_SETLK` 遇到冲突 |
| `EINTR` | `F_SETLKW` 被信号打断 |
| `EPERM` | 管道扩容、lease 等权限不足 |
| `ENOLCK` | 内核锁表耗尽 |

## 17.2 两类完全不同的标志

这是 `fcntl` 最容易混淆的地方：

| 类别 | 命令 | 作用范围 | 例子 |
|------|------|----------|------|
| **fd 标志** | `F_GETFD`/`F_SETFD` | 单个 fd | `FD_CLOEXEC` |
| **文件状态标志** | `F_GETFL`/`F_SETFL` | 打开文件描述（open file description） | `O_APPEND`、`O_NONBLOCK`、`O_ASYNC` |

几个关键结论：

- `dup`/`fork` 后，多个 fd 共享同一个打开文件描述，所以 `O_APPEND`/`O_NONBLOCK` 等状态标志是共享的；
- `FD_CLOEXEC` 是每个 fd 自己的，`dup` 出来的新 fd 默认不带（除非用 `F_DUPFD_CLOEXEC`）；
- `open(..., O_CLOEXEC)` 设置的是 fd 的 `FD_CLOEXEC`，它**不会**出现在 `F_GETFL` 里；
- `F_GETFL` 的返回值包含访问模式位，`O_RDONLY` 的值是 0，所以判断访问模式要用 `flags & O_ACCMODE`，不能直接比较。

```c
int flags = fcntl(fd, F_GETFL);
if (flags == -1) { /* 错误 */ }

switch (flags & O_ACCMODE) {
case O_RDONLY: /* 只读 */ break;
case O_WRONLY: /* 只写 */ break;
case O_RDWR:   /* 读写 */ break;
}
```

## 17.3 FD_CLOEXEC：exec 时自动关闭

`FD_CLOEXEC` 解决的是“父进程打开了一堆 fd，`exec` 子进程后这些 fd 泄漏到新程序”的问题。

```c
int fd = open("log.txt", O_WRONLY | O_APPEND | O_CLOEXEC);
```

`O_CLOEXEC` 是原子设置，推荐优先使用。等价的 `fcntl` 写法是：

```c
int fd = open("log.txt", O_WRONLY | O_APPEND);
int flags = fcntl(fd, F_GETFD);
fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
```

但后一种写法在**多线程程序**里有竞态：`open` 和 `fcntl` 之间，另一个线程可能 `fork` + `exec`，导致 fd 泄漏。正确做法是使用原子接口：

| 场景 | 原子接口 |
|------|----------|
| 打开文件 | `open(..., O_CLOEXEC)` |
| 创建 socket | `socket(..., SOCK_CLOEXEC)` |
| 接受连接 | `accept4(..., SOCK_CLOEXEC)` |
| 创建管道 | `pipe2(..., O_CLOEXEC)` |
| 复制 fd | `F_DUPFD_CLOEXEC` 或 `dup3(..., O_CLOEXEC)` |

`FD_CLOEXEC` 只在 `exec` 时生效，不影响 `fork`。

完整示例：[`examples/17-fcntl/fd_flags.c`](../examples/17-fcntl/fd_flags.c)。

```sh
./bin/17-fcntl/fd_flags
```

## 17.4 状态标志：O_APPEND、O_NONBLOCK、O_ASYNC、O_DIRECT

`F_SETFL` 只能修改一部分标志，不能改变访问模式（只读/只写/读写）。常见可修改项：

| 标志 | 作用 | 注意 |
|------|------|------|
| `O_APPEND` | 每次写前原子定位到文件末尾 | 多进程追加日志的关键；NFS 等网络文件系统语义可能不同 |
| `O_NONBLOCK` | 非阻塞 I/O | 对管道、socket、终端有效；普通文件通常忽略 |
| `O_ASYNC` | 启用 SIGIO 异步通知 | 需要 `F_SETOWN` 指定接收者 |
| `O_DIRECT` | 绕过页缓存 | 对齐要求严格，通常更慢 |
| `O_NOATIME` | 读取不更新 atime | 需要文件所有者或 `CAP_FOWNER` |

### O_APPEND 的原子性

错误的多进程追加：

```c
lseek(fd, 0, SEEK_END);   /* 进程 A 定位到末尾 */
write(fd, buf, len);      /* 进程 B 可能也定位到同一位置 */
```

正确方式：

```c
int flags = fcntl(fd, F_GETFL);
fcntl(fd, F_SETFL, flags | O_APPEND);
write(fd, buf, len);      /* 内核保证“定位 + 写”原子 */
```

### O_NONBLOCK

非阻塞模式下，没有数据时 `read` 返回 `-1`/`EAGAIN`，缓冲区满时 `write` 返回 `-1`/`EAGAIN`。这不是错误，是“现在做不了”。

```c
int flags = fcntl(fd, F_GETFL);
fcntl(fd, F_SETFL, flags | O_NONBLOCK);

ssize_t n = read(fd, buf, sizeof buf);
if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
    /* 等下一次可读事件 */
}
```

### O_DIRECT

`O_DIRECT` 可以 `open` 时设置，也可以在支持的文件系统上用 `F_SETFL` 打开/关闭。它要求缓冲区、偏移、长度通常按逻辑块大小对齐；`tmpfs` 往往不支持。第 13 章有完整示例。

## 17.5 复制 fd：F_DUPFD 与 F_DUPFD_CLOEXEC

```c
int newfd = fcntl(fd, F_DUPFD, 10);          /* 新 fd >= 10，不带 CLOEXEC */
int newfd2 = fcntl(fd, F_DUPFD_CLOEXEC, 10); /* 新 fd >= 10，带 CLOEXEC */
```

对比：

| 接口 | 最小 fd | CLOEXEC | 关闭目标 fd |
|------|---------|---------|-------------|
| `dup(fd)` | 系统选择 | 否 | — |
| `dup2(old, new)` | 指定 new | 新 fd 的 CLOEXEC 被清除 | 是 |
| `dup3(old, new, O_CLOEXEC)` | 指定 new | 可选 | 是 |
| `F_DUPFD` | 指定最小值 | 否 | — |
| `F_DUPFD_CLOEXEC` | 指定最小值 | 是 | — |

复制出来的 fd 和原 fd 共享同一个打开文件描述：**文件偏移、状态标志共享**，但 **fd 标志（CLOEXEC）独立**。

```c
int a = open("f", O_RDWR);
int b = fcntl(a, F_DUPFD, 0);

write(a, "x", 1);       /* 偏移变成 1 */
lseek(b, 0, SEEK_CUR);  /* 也是 1：共享偏移 */
```

## 17.6 文件锁：F_SETLK、F_SETLKW、F_GETLK

`fcntl` 的锁是 **POSIX record lock**（字节范围锁），不是互斥锁，也不是 `flock`。

```c
struct flock {
    short l_type;    /* F_RDLCK / F_WRLCK / F_UNLCK */
    short l_whence;  /* SEEK_SET / SEEK_CUR / SEEK_END */
    off_t l_start;   /* 起始偏移 */
    off_t l_len;     /* 长度，0 表示到文件末尾 */
    pid_t l_pid;     /* F_GETLK 返回持锁进程 */
};
```

三个命令：

| 命令 | 行为 |
|------|------|
| `F_SETLK` | 尝试加锁，冲突立即失败（`EACCES`/`EAGAIN`） |
| `F_SETLKW` | 冲突时阻塞等待，可能被信号打断（`EINTR`） |
| `F_GETLK` | 查询第一个冲突锁，不修改锁表 |

加 `F_RDLCK` 要求 fd 以可读方式打开，加 `F_WRLCK` 要求可写；否则会得到 `EBADF`。

示例：

```c
struct flock lock = {
    .l_type = F_WRLCK,
    .l_whence = SEEK_SET,
    .l_start = 0,
    .l_len = 0,
};

if (fcntl(fd, F_SETLK, &lock) == -1) {
    if (errno == EACCES || errno == EAGAIN)
        printf("locked by another process\n");
}
```

完整示例：[`examples/17-fcntl/lock_file.c`](../examples/17-fcntl/lock_file.c)。

```sh
# 终端 A：持锁 5 秒
./bin/17-fcntl/lock_file /tmp/demo.lock 5

# 终端 B：立即失败，并打印持锁 PID
./bin/17-fcntl/lock_file /tmp/demo.lock 1

# 终端 B：阻塞等待，A 释放后成功
./bin/17-fcntl/lock_file /tmp/demo.lock 1 --wait
```

### POSIX 锁的四个关键语义

1. **咨询锁**：内核只记录，不阻止其他进程 `read/write`；所有参与者必须自觉检查锁。
2. **按进程持有**：同一进程内的多个线程不会互相冲突；一个线程加的锁，另一个线程可以覆盖/解锁。
3. **关闭任意 fd 就释放**：进程关闭该文件的任意一个 fd，会释放该进程在该文件上的所有 POSIX 锁。这是最常见的坑。
4. **fork 不继承，exec 保留**：子进程不会继承父进程的锁；`exec` 后锁仍然属于原进程。

### OFD 锁：更符合直觉的现代选择

Linux 3.15+ 提供 **open file description locks**：

| 命令 | 行为 |
|------|------|
| `F_OFD_SETLK` | 非阻塞加锁 |
| `F_OFD_SETLKW` | 阻塞加锁 |
| `F_OFD_GETLK` | 查询冲突 |

区别：

- 锁关联到 **打开文件描述**，不是进程；
- `fork` 后子进程继承锁（因为共享打开文件描述）；
- 同一进程用两次 `open` 打开同一文件，两个 fd 之间也会冲突；
- 只有最后一个引用该打开文件描述的 fd 关闭时才释放；
- 更适合多线程/多进程混合场景。

### fcntl 锁 vs flock

| | `fcntl` POSIX 锁 | `flock` |
|--|------------------|---------|
| 粒度 | 字节范围 | 整个文件 |
| 关联 | 进程 + inode | 打开文件描述 |
| fork | 不继承 | 继承（共享描述） |
| 关闭 fd | 关闭任意 fd 释放该文件所有锁 | 关闭该描述的最后 fd 才释放 |
| NFS | 依赖实现 | 依赖实现 |

在 Linux 上两者是独立的锁机制，不要混用。

### 调试锁

```sh
cat /proc/locks
lslocks
strace -e trace=fcntl,fcntl64 ./your-program
```

`/proc/locks` 显示锁类型、inode、起止范围、持有者 PID。程序卡住时，先看它是不是在等 `F_SETLKW`。

## 17.7 异步通知：F_SETOWN、F_SETSIG、O_ASYNC

让内核在 fd 可读/可写时发信号：

```c
fcntl(fd, F_SETOWN, getpid());       /* 信号接收者 */
fcntl(fd, F_SETSIG, SIGIO);          /* Linux 扩展：指定信号 */
int flags = fcntl(fd, F_GETFL);
fcntl(fd, F_SETFL, flags | O_ASYNC); /* 启用异步通知 */
```

注意：

- `O_ASYNC` 在 socket、pipe、终端等支持；普通文件通常不支持；
- `F_SETOWN` 的接收者可以是进程或进程组（负值）；`F_SETOWN_EX` 可以指定线程；
- 信号可能合并、丢失，不适合计数；
- 多线程下信号递送目标不确定；
- 现代代码更推荐 `signalfd`/`epoll`（第 15 章），而不是 SIGIO。

## 17.8 Linux 扩展命令

`fcntl` 在 Linux 上还承担了一些“其他系统放 ioctl”的功能：

### 管道容量：F_GETPIPE_SZ / F_SETPIPE_SZ

```c
int size = fcntl(fd, F_GETPIPE_SZ);
int new_size = fcntl(fd, F_SETPIPE_SZ, 1 << 20);
```

- 默认管道容量通常是 64 KiB（16 页）；
- 设置值会向上取整到页大小；
- 不能超过 `/proc/sys/fs/pipe-max-size`（默认 1 MiB），超过需要 `CAP_SYS_RESOURCE`；
- 只影响该管道，不影响其他管道。

完整示例：[`examples/17-fcntl/pipe_size.c`](../examples/17-fcntl/pipe_size.c)。

```sh
./bin/17-fcntl/pipe_size
cat /proc/sys/fs/pipe-max-size
```

### memfd 密封：F_ADD_SEALS / F_GET_SEALS

对 `memfd_create()` 创建的文件增加密封，防止被修改/缩小/增长：

```c
fcntl(memfd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE);
```

常见 seal：`F_SEAL_SEAL`、`F_SEAL_SHRINK`、`F_SEAL_GROW`、`F_SEAL_WRITE`、`F_SEAL_FUTURE_WRITE`。常用于沙箱/共享内存传递。

### 文件 lease：F_SETLEASE / F_GETLEASE

```c
fcntl(fd, F_SETLEASE, F_WRLCK);
```

当其他进程打开/截断该文件时，内核向 lease 持有者发信号。需要 `CAP_LEASE` 或文件所有者权限。它适合实现“缓存失效/文件正在使用”的通知，不适合普通互斥。

### 目录通知：F_NOTIFY

dnotify 通过 `F_NOTIFY` 注册目录变化信号，已被 inotify 取代（第 8 章）。新代码不建议使用。

### 读写寿命提示：F_SET_RW_HINT

给 SSDs 等设备提示写入寿命（`RWH_WRITE_LIFE_SHORT/MEDIUM/LONG/EXTREME`）。属于性能提示，不影响正确性。

## 17.9 fcntl 与 ioctl 的区别

| | `fcntl` | `ioctl` |
|--|---------|---------|
| 范围 | POSIX 通用 fd 操作 | 设备/驱动特定 |
| 命令号 | 固定 `F_*` | 驱动定义，常用 `_IOR/_IOW` 编码 |
| 可移植性 | 较好 | 差，依赖设备和内核 |
| 典型用途 | 标志、锁、dup、管道大小 | 终端、网卡、DRM、摄像头 |

原则：能用 `fcntl` 或专用系统调用（`open` 标志、`pipe2`、`accept4`）解决的，不要用 `ioctl`。

## 17.10 调试与常见错误

```sh
strace -e trace=fcntl,fcntl64 ./prog
cat /proc/locks
cat /proc/<pid>/fdinfo/<fd>
ls -l /proc/<pid>/fd
```

常见错误：

| 现象 | 原因 |
|------|------|
| `F_GETFL` 看不到 `O_CLOEXEC` | CLOEXEC 是 fd 标志，不在状态标志里 |
| `F_SETFL` 改了访问模式 | 访问模式不可变；只改 `O_APPEND/O_NONBLOCK/O_ASYNC` 等 |
| 锁莫名释放 | 关闭了该文件的某个 fd，POSIX 锁全部释放 |
| 多线程锁互相干扰 | POSIX 锁按进程持有；考虑 OFD 锁或线程互斥量 |
| `F_SETLK` 返回 `EACCES` | 有冲突锁；用 `F_GETLK` 查持有者 |
| 非阻塞没生效 | 设置到了错误的 fd，或 fd 类型不支持 |
| `F_SETPIPE_SZ` 返回 `EPERM` | 超过 `pipe-max-size` 或权限不足 |

## 17.11 命令速查

| 命令 | 用途 |
|------|------|
| `F_GETFD` / `F_SETFD` | 读写 fd 标志（`FD_CLOEXEC`） |
| `F_GETFL` / `F_SETFL` | 读写状态标志（`O_APPEND`/`O_NONBLOCK`/`O_ASYNC`） |
| `F_DUPFD` / `F_DUPFD_CLOEXEC` | 复制 fd 到指定最小值 |
| `F_GETLK` / `F_SETLK` / `F_SETLKW` | POSIX 记录锁 |
| `F_OFD_GETLK` / `F_OFD_SETLK` / `F_OFD_SETLKW` | OFD 记录锁（Linux 3.15+） |
| `F_GETOWN` / `F_SETOWN` | SIGIO/SIGURG 接收者 |
| `F_GETSIG` / `F_SETSIG` | 指定异步通知信号（Linux） |
| `F_GETPIPE_SZ` / `F_SETPIPE_SZ` | 管道容量（Linux） |
| `F_ADD_SEALS` / `F_GET_SEALS` | memfd 密封（Linux） |
| `F_GETLEASE` / `F_SETLEASE` | 文件 lease（Linux） |
| `F_NOTIFY` | dnotify（已过时） |
| `F_GET_RW_HINT` / `F_SET_RW_HINT` | 读写寿命提示（Linux） |

## 17.12 练习

1. 用 `F_GETFD`/`F_SETFD` 实现一个 `set_cloexec(fd)`，再用 `exec` 验证 fd 是否关闭。
2. 写一个程序，用两个 `open` 打开同一文件，分别加 `F_OFD_SETLK`，验证同一进程内也会冲突。
3. 用 `F_GETLK` 打印持锁进程的 PID，并在持锁者退出后重试。
4. 验证“关闭任意 fd 释放 POSIX 锁”：打开同一文件两次，加锁后关闭其中一个 fd，再从另一个进程尝试加锁。
5. 用 `F_SETPIPE_SZ` 把管道扩到 1 MiB，测量写满管道需要多少数据、`write` 何时阻塞。
6. 用 `O_ASYNC` + `F_SETOWN` 接收 SIGIO，再用 `signalfd` 改写，比较两者。
7. 用 `fcntl` 实现一个简单的文件锁命令行工具，支持 `lock`、`unlock`、`status` 三个子命令。

---

## 小结

记住三句话：

1. **fd 标志和状态标志不是一回事**：`F_GETFD` 管 `FD_CLOEXEC`，`F_GETFL` 管 `O_APPEND/O_NONBLOCK/...`；
2. **锁的语义取决于类型**：POSIX 锁按进程、关闭任意 fd 释放；OFD 锁按打开文件描述、fork 继承；
3. **能用原子接口就别用 fcntl 补**：`O_CLOEXEC`、`accept4`、`pipe2`、`F_DUPFD_CLOEXEC` 比“先 open 再 fcntl”安全。

`fcntl` 是 Linux 系统编程里典型的“小而杂”接口：命令多、参数类型不统一、语义藏在 man page 的 NOTES 里。把它按“标志、复制、锁、通知、Linux 扩展”五类整理，就不会被它吓到。
