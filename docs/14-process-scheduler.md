# 第 14 章 · 进程、线程、调度与隔离

> [← 上一章](13-file-io-advanced.md) · [返回目录](../README.md) · [下一章：事件通知 →](15-event-notification.md)

第 3 章和第 7 章分别讲了 `fork` 和 pthread。但在内核眼里，它们都只是 `clone` 的不同参数组合。这一章把进程/线程放回内核与系统的视角：调度器怎么选下一个任务？进程组和会话是什么？namespace 和 cgroup 如何组成容器？

## 14.1 fork、pthread 与 clone

Linux 不区分“进程”和“线程”，两者都是 task。区别在于创建时共享哪些资源：

| 资源 | `fork()` | pthread | `clone` 标志 |
|------|----------|---------|--------------|
| 地址空间 | 复制（COW） | 共享 | `CLONE_VM` |
| 文件描述符表 | 复制 | 共享 | `CLONE_FILES` |
| 文件系统信息（cwd、umask） | 复制 | 共享 | `CLONE_FS` |
| 信号处理函数 | 复制 | 共享 | `CLONE_SIGHAND` |
| 线程组 | 新进程 | 同一线程组 | `CLONE_THREAD` |
| 父子关系 | 有 | 无（同一进程） | `CLONE_PARENT` 等 |
| 新 PID namespace | 可选 | 否 | `CLONE_NEWPID` |

`pthread_create` 大致等价于：

```c
clone(thread_fn, stack, CLONE_VM | CLONE_FS | CLONE_FILES |
      CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM |
      CLONE_SETTLS | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID,
      arg);
```

`fork` 大致等价于 `clone(SIGCHLD, ...)`。现代内核的 `clone3` 用结构体传参，支持更多标志和更大的参数空间。

### 为什么线程共享 fd 表

因为 `CLONE_FILES` 让两个 task 指向同一张 fd 表。一个线程 `close(fd)`，其他线程立即看不到这个 fd；一个线程 `dup2` 也会影响整个进程。这也是多线程程序里“关闭别人正在用的 fd”特别危险的原因。

### COW 的边界

`fork` 后父子共享只读物理页，写入时复制。注意：

- 页表复制本身有成本，进程很大时 `fork` 不便宜；
- 子进程立刻 `exec` 会浪费 COW 复制的页表，`posix_spawn`/`vfork` 可优化，但 `vfork` 限制极多；
- 多线程程序 `fork` 后子进程只有调用线程，其他线程持有的锁可能永远不释放，`fork` 后只能调用 async-signal-safe 函数，通常应尽快 `exec`。

## 14.2 调度器：谁先运行

Linux 的普通任务调度器经历了 CFS，6.6 起默认使用 **EEVDF**（Earliest Eligible Virtual Deadline First）。应用不需要理解全部算法，但要知道这些接口：

### nice 值

```c
#include <unistd.h>

int nice(int inc);          /* 增加 nice 值（降低优先级） */
int getpriority(PRIO_PROCESS, 0);
int setpriority(PRIO_PROCESS, 0, nice_value);
```

范围通常是 `-20`（最高）到 `19`（最低）。普通用户只能调高 nice 值（降低优先级），调低需要 `CAP_SYS_NICE`。

### 调度策略

```c
struct sched_param param = { .sched_priority = 10 };
sched_setscheduler(0, SCHED_FIFO, &param);
```

| 策略 | 含义 |
|------|------|
| `SCHED_OTHER` / `SCHED_NORMAL` | 普通分时调度 |
| `SCHED_BATCH` | 批处理，减少唤醒抢占 |
| `SCHED_IDLE` | 只在系统空闲时运行 |
| `SCHED_FIFO` | 实时，先进先出，需权限 |
| `SCHED_RR` | 实时，时间片轮转，需权限 |
| `SCHED_DEADLINE` | 按截止时间调度，需权限 |

实时任务优先级高于所有普通任务。写错一个 `SCHED_FIFO` 死循环，可能让整台机器失去响应；生产环境要配合 `RLIMIT_RTPRIO`、watchdog 和隔离 CPU。

### CPU 亲和性

```c
cpu_set_t set;
CPU_ZERO(&set);
CPU_SET(2, &set);
sched_setaffinity(0, sizeof set, &set);
```

亲和性把任务限制在指定 CPU 上，常用于：

- 性能测试，减少迁移噪声；
- 实时任务绑定隔离 CPU；
- NUMA 优化，让线程靠近内存节点。

它不是“越多越好”：绑定太死会降低负载均衡。完整示例：[`examples/14-process/affinity.c`](../examples/14-process/affinity.c)。

```sh
./bin/14-process/affinity
```

## 14.3 进程组、会话与终端

shell 的作业控制依赖三层结构：

```text
session（会话）
 └── process group（进程组，前台/后台作业）
      └── processes
```

常用调用：

```c
setpgid(pid, pgid);     /* 加入/创建进程组 */
getpgrp();              /* 当前进程组 */
setsid();               /* 创建新会话，成为会话首进程 */
tcsetpgrp(fd, pgid);    /* 设置终端前台进程组 */
tcgetpgrp(fd);
```

`Ctrl-C` 发给 **前台进程组**，而不是单个进程。`Ctrl-Z` 发 `SIGTSTP`，`fg`/`bg` 通过 `SIGCONT` 和终端控制权切换恢复作业。第 11 章的迷你 shell 没做作业控制，所以它只能忽略 `SIGINT`，让前台子进程去死。

### 守护进程

传统 daemon 化步骤：

1. `fork`，父进程退出；
2. `setsid()` 创建新会话，脱离控制终端；
3. 再 `fork`，确保不是会话首进程（不能重新获得控制终端）；
4. `chdir("/")`，避免占用挂载点；
5. 重定向 0/1/2 到 `/dev/null`；
6. 关闭不需要的 fd，设置 `umask`。

现代 systemd 服务通常不需要自己 daemon 化：`Type=simple`/`Type=notify` 由 systemd 管理生命周期、日志和重启。自己写 daemon 时，至少要考虑 PID 文件、日志、信号、配置重载和崩溃重启。

## 14.4 namespace：让进程看到不同的系统

namespace 把全局资源包装成“每个进程看到一份”：

| namespace | 隔离内容 | 典型用途 |
|-----------|----------|----------|
| `mnt` | 挂载点、根目录 | 容器文件系统 |
| `pid` | PID 编号空间 | 容器内 PID 1 |
| `net` | 网络设备、端口、路由 | 容器网络 |
| `ipc` | System V IPC、POSIX 消息队列 | 隔离 IPC |
| `uts` | hostname、domainname | 容器主机名 |
| `user` | UID/GID 映射 | rootless 容器 |
| `cgroup` | cgroup 视图 | 容器资源视图 |
| `time` | 时钟偏移（部分） | 时间隔离 |

相关调用：

```c
unshare(CLONE_NEWPID | CLONE_NEWNS);   /* 当前进程加入新 namespace */
clone(..., CLONE_NEWNET, ...);         /* 子进程创建时进入 */
setns(fd, CLONE_NEWNS);                /* 加入已有 namespace */
```

查看：

```sh
ls -l /proc/$$/ns
readlink /proc/$$/ns/pid
```

`unshare(CLONE_NEWPID)` 只影响之后创建的子进程；当前进程的 PID namespace 不变。这是初学者常踩的坑。

## 14.5 cgroup v2：限制资源

namespace 解决“看到什么”，cgroup 解决“能用多少”。cgroup v2 是单一层级树，通常挂在 `/sys/fs/cgroup`：

```text
/sys/fs/cgroup/
├── cgroup.controllers
├── cgroup.procs
├── memory.max
├── memory.current
├── cpu.max
├── pids.max
└── mygroup/
    ├── cgroup.procs
    └── memory.max
```

常用操作：

```sh
mkdir /sys/fs/cgroup/demo
echo 100M > /sys/fs/cgroup/demo/memory.max
echo $$ > /sys/fs/cgroup/demo/cgroup.procs
```

关键文件：

- `memory.max`：内存硬上限，超过会触发 OOM；
- `memory.high`：软上限，超过会节流；
- `memory.current`：当前使用量；
- `memory.events`：OOM/节流计数；
- `cpu.max`：`"配额 周期"`，如 `"50000 100000"` 表示每 100ms 最多 50ms CPU；
- `pids.max`：任务数上限；
- `cgroup.procs`：把进程加入组。

容器 = namespace（隔离视图）+ cgroup（限制资源）+ 安全机制（capabilities、seccomp、LSM）。这也是为什么“容器不是轻量虚拟机”，它只是被限制和隔离的普通进程。

## 14.6 pidfd：避免 PID 复用竞态

`kill(pid, sig)` 有一个经典竞态：你拿到 PID 后，目标进程退出，PID 被复用，信号可能发给新进程。`pidfd` 用文件描述符稳定引用一个进程：

```c
int pidfd = syscall(SYS_pidfd_open, pid, 0);

/* 等待进程退出，可集成 poll/epoll */
struct pollfd pfd = { .fd = pidfd, .events = POLLIN };
poll(&pfd, 1, -1);

/* 发信号，不会打到复用的 PID */
syscall(SYS_pidfd_send_signal, pidfd, SIGTERM, NULL, 0);
```

完整示例：[`examples/14-process/pidfd_demo.c`](../examples/14-process/pidfd_demo.c)。

```sh
./bin/14-process/pidfd_demo
```

pidfd 适合：

- 进程管理器、supervisor；
- 需要超时/取消的子进程；
- 事件循环里等待子进程退出（比 `SIGCHLD` 更可控）。

## 14.7 本章示例

```sh
make
./bin/14-process/affinity
./bin/14-process/pidfd_demo
```

观察：

```sh
taskset -pc $$
cat /proc/self/status | grep -E 'Cpus_allowed|VmRSS|Threads'
cat /sys/fs/cgroup/cgroup.controllers
```

## 14.8 练习

1. 用 `clone`/`clone3` 写一个共享地址空间但不共享 fd 表的 task，观察行为差异（高级，注意栈和返回值）。
2. 写一个 `timeout` 命令：`fork` + `pidfd_open` + `poll`，超时后用 `pidfd_send_signal` 终止。
3. 用 `sched_setaffinity` 把两个线程绑到不同 CPU，测量计数器竞争下的扩展性。
4. 用 `unshare -p -f --mount-proc` 进入新的 PID namespace，观察 PID 变化。
5. 创建 cgroup v2 子组，限制 `memory.max`，运行一个逐渐分配内存的程序，观察 `memory.events` 和 OOM。
6. 解释：为什么多线程程序 `fork` 后子进程只能调用 async-signal-safe 函数？`pthread_atfork` 能解决什么、不能解决什么？

---

下一章：不靠信号处理函数，也能安全地处理 `SIGINT`、定时器和跨线程唤醒——`signalfd`、`timerfd`、`eventfd` 与 `epoll` 的组合。
