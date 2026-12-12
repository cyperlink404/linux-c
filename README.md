# Linux 系统编程实战教程（C + Zig）

这套教程面向已经会写 C（变量、循环、函数、指针、结构体）但还没系统接触过 Linux 系统编程的读者。目标不是罗列 API，而是让你理解 **文件描述符、进程、信号、管道、共享内存、线程、socket、虚拟内存** 这些概念如何拼成真实程序，最后亲手写一个迷你 shell。

C 篇用 Linux x86-64 + GCC 16 + glibc 验证；Zig 补充篇用 Zig 0.17.1 验证。C 示例尽量只依赖 POSIX 接口，Zig 示例使用 0.17 的 `std.Io` 体系。

如果你觉得逐章 API 讲解太基础，可以直接从[系统调用组合设计](combinations/README.md)开始：它讲的是 `epoll + fcntl`、`pipe + dup2 + fork + exec` 这类必须一起用的系统调用组合。

## 学习路线

| 章 | 主题 | 你会写出的程序 |
|----|------|----------------|
| [01](docs/01-basics.md) | 系统调用、`errno`、调试工具 | `hello`、错误处理演示 |
| [02](docs/02-file-io.md) | 文件描述符、`open/read/write` | 自己的 `cat` 和 `cp` |
| [03](docs/03-process.md) | `fork`、`exec`、`wait` | 进程创建与状态解析 |
| [04](docs/04-signals.md) | 信号处理、阻塞与等待 | 信号计数器、`sigsuspend` |
| [05](docs/05-pipes.md) | 管道、`dup2`、重定向 | 实现 `ls \| wc -l` |
| [06](docs/06-ipc.md) | 共享内存、信号量、消息队列 | 跨进程生产者/消费者 |
| [07](docs/07-threads.md) | pthread、互斥锁、条件变量 | 线程安全队列 |
| [08](docs/08-filesystem.md) | inode、目录、inotify | `ls -l` 风格工具、文件监视器 |
| [09](docs/09-sockets.md) | TCP、`getaddrinfo`、`poll` | echo 服务器与客户端 |
| [10](docs/10-memory.md) | 虚拟内存、`mmap`、malloc | 内存布局观察器、`mmap` 版 cat |
| [11](docs/11-project-minishell.md) | 综合项目 | 支持管道和重定向的迷你 shell |
| [附录](docs/cheatsheet.md) | 速查表 | 常用 API、模板与排错清单 |

建议先顺序读完 1–11 章，再按兴趣选读下面的深入篇。每章末尾都有练习，至少做完前两个再进入下一章。

## 深入篇（选读）

| 章 | 主题 | 你会写出的程序 |
|----|------|----------------|
| [12](docs/12-syscall-internals.md) | 系统调用 ABI、vDSO、seccomp、观测工具 | raw syscall、系统调用开销对比 |
| [13](docs/13-file-io-advanced.md) | 页缓存、`O_DIRECT`、`sendfile`/`splice`、`io_uring` | 零拷贝复制、直接 I/O |
| [14](docs/14-process-scheduler.md) | `clone`、调度、namespace、cgroup、pidfd | CPU 亲和性、pidfd 等待子进程 |
| [15](docs/15-event-notification.md) | `signalfd`、`timerfd`、`eventfd`、epoll | 可优雅退出的 epoll echo 服务器 |
| [16](docs/16-memory-performance.md) | 缺页、THP、malloc 内部、perf/eBPF | 缺页观察器、malloc 统计 |

## 专题

| 篇 | 主题 | 示例 |
|----|------|------|
| [17](docs/17-fcntl.md) | `fcntl`：fd 标志、文件锁、异步通知、管道容量 | `fd_flags`、`lock_file`、`pipe_size` |

## Zig 系统编程（补充篇）

[`zig/`](zig/README.md) 用 Zig 0.17.1 重写系统编程核心主题，和 C 篇并行学习：

| 章 | 主题 | 示例 |
|----|------|------|
| [01](zig/01-basics.md) | `main(init)`、`std.Io`、错误处理、allocator、`build.zig` | `hello` |
| [02](zig/02-file-io.md) | `std.Io.File`、Reader/Writer、stat | `cat`、`copy`、`stat` |
| [03](zig/03-process-signals.md) | `std.process.Child`、管道、`sigaction` | `process`、`pipeline`、`signals` |
| [04](zig/04-threads.md) | `std.Thread`、`std.Io.Mutex`、条件变量 | `threads` |
| [05](zig/05-network.md) | `std.Io.net`、TCP echo server/client | `echo_server`、`echo_client` |
| [06](zig/06-c-to-zig.md) | C 与 Zig 系统编程对照表 | — |

构建 Zig 示例：

```sh
cd zig/examples
zig build
./zig-out/bin/hello
./zig-out/bin/echo_server 9000
```

## 系统调用组合设计

[`combinations/`](combinations/README.md) 专门分析“多个系统调用必须一起用”的设计模式，按“问题 → API 拼图 → 代码骨架 → 交互坑 → 练习”组织：

| 模式 | 核心组合 | 解决的问题 |
|------|----------|------------|
| [01](combinations/01-epoll-fcntl.md) | `fcntl(O_NONBLOCK)` + `accept4` + `epoll` | 非阻塞事件循环 |
| [02](combinations/02-pipe-fork-exec.md) | `pipe` + `dup2` + `fork` + `exec` + `waitpid` | 管道、重定向、子进程 |
| [03](combinations/03-signalfd-timerfd-eventfd.md) | `signalfd` + `timerfd` + `eventfd` + `epoll` | 统一事件循环、优雅退出 |
| [04](combinations/04-locks-fsync-rename.md) | `fcntl` 锁 + `fsync` + `rename` + `mmap` | 原子持久化更新 |
| [05](combinations/05-shm-semaphore.md) | `shm_open` + `ftruncate` + `mmap` + `sem_open` | 跨进程共享内存 |
| [06](combinations/06-pidfd-epoll.md) | `pidfd_open` + `epoll` + `waitpid` | 子进程管理与 PID 复用 |
| [07](combinations/07-sendfile-splice-epoll.md) | `sendfile`/`splice` + 非阻塞 + `EPOLLOUT` | 零拷贝与背压 |
| [08](combinations/08-inotify-epoll.md) | `inotify` + `epoll` + `fcntl` | 文件事件接入事件循环 |

## 附加：真实项目剖析（可选）

[`case-studies/`](case-studies/README.md) 是额外的项目级案例，不是组合设计主线；适合在读完组合篇后看真实项目怎么落地：

| 案例 | 主题 |
|------|------|
| [nginx](case-studies/01-nginx.md) | master/worker、epoll、非阻塞、内存池、优雅退出 |
| [Redis](case-studies/02-redis.md) | 单线程 reactor、输出缓冲、beforeSleep、fork 持久化 |
| [SQLite](case-studies/03-sqlite.md) | 页缓存、journal/WAL、POSIX 锁、fsync、短写 |

每个案例都标注了源码版本、关键函数位置，并附有自己验证和练习。

## C 文件系统库（Zig 实现）

[`cfs/`](cfs/README.md) 是一个用 Zig 实现、通过 C ABI 暴露的跨平台文件操作库：

- 文件读/写/追加/复制/重命名/删除；
- 目录创建、递归创建、目录迭代；
- 统一错误码 + 线程局部错误消息；
- 静态库/动态库 + 手写 `cfs.h`，C/C++ 可直接链接；
- 已在本机 Linux 测试，并用 Zig 交叉编译出 Windows x86-64 和 macOS ARM64 产物。

```sh
cd cfs
zig build -Doptimize=ReleaseSafe
zig cc -I include tests/test_c.c zig-out/lib/libcfs.a -o /tmp/cfs_test
/tmp/cfs_test
```

## 附加资料：Wayland 中文文档

[`wayland-zh/`](wayland-zh/README.md) 收录了 Wayland 官方文档的中文翻译，包括官方当前 mdbook 的 9 篇正文（另有目录）、核心协议规范（23 个接口），以及旧版 `/docs/html/` 的 Server API 附录；Client API 附录暂无中文翻译。对应关系、翻译来源与许可证见 [`wayland-zh/README.md`](wayland-zh/README.md)。

## Wayland Server 源码导读

[`wayland-server-guide/`](wayland-server-guide/README.md) 是一套面向新手的 `libwayland-server` 源码阅读教程，采用“先代码、后解析”的形式，覆盖 `wl_display`、事件循环、客户端连接、global/resource、wire format/closure、生命周期/shm，最后用一个可运行的 hello server/client 串起完整调用链；另有 [event loop 设计理念](wayland-server-guide/09-event-loop-design.md)。

Wayland 1.26.0 的完整源码快照放在 [`vendor/wayland-1.26.0/`](vendor/wayland-1.26.0/)（MIT，来源与构建说明见 [`vendor/README.md`](vendor/README.md)）。快照的 [`generated/`](vendor/wayland-1.26.0/generated/) 目录还包含 scanner 根据核心协议生成的头文件和 `wayland-protocol.c`，无需构建即可对照。

```sh
cd wayland-server-guide/example
make
./server
# 另开终端：WAYLAND_DISPLAY=wayland-0 ./client
```

## Wayland Client 源码导读

[`wayland-client-guide/`](wayland-client-guide/README.md) 是 `libwayland-client` 的对应导读，覆盖 `wl_display` 连接、`wl_proxy`/对象 ID、事件队列与多线程读取、registry/scanner、listener/closure、`wl_shm` buffer，以及如何把 Wayland fd 接进自己的 `poll`/`epoll`。导读直接引用快照里的 scanner 生成代码，便于把协议 XML、生成 wrapper 和运行时 marshalling 对照起来看。

```sh
cd wayland-client-guide/example
make
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

它可以直接连接上面的 hello server 练手。

## Wayland 源码基础笔记

[`wayland-notes/`](wayland-notes/README.md) 汇总了几个横跨 client/server 的基础问题：推荐阅读顺序、`wl_map` 对象表、环形缓冲区的 mask、`wl_resource` 的废弃兼容字段，以及一条消息从客户端到服务端的完整路径。

## 构建与运行

```sh
make            # 编译全部示例，产物在 bin/ 下
./bin/02-file-io/mycat README.md
make run-02-file-io/mycat ARGS=README.md
make clean
```

单独编译某章：

```sh
gcc -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -g \
    examples/02-file-io/mycat.c -o mycat
```

教程统一使用 `-std=gnu11 -D_GNU_SOURCE`，因为会用到 `accept4`、`strdup`、`getline` 等 GNU/POSIX 扩展。生产代码中应明确目标平台，而不是盲目依赖扩展。

## 目录结构

```text
.
├── README.md              # 本文件
├── Makefile               # 构建全部示例
├── docs/                  # 讲义（01–11 基础篇，12–16 深入篇）
├── examples/              # 可编译运行的代码
│   ├── 01-basics/
│   ├── 02-file-io/
│   ...
│   ├── 11-project/
│   └── 16-memory/
├── wayland-zh/            # Wayland 官方文档中文翻译
│   ├── book/
│   ├── html/
│   └── protocol/
├── zig/                   # Zig 系统编程补充篇
│   ├── README.md
│   ├── 01-basics.md
│   ├── ...
│   └── examples/
├── case-studies/          # 附加：真实项目剖析（可选）
│   ├── 01-nginx.md
│   ├── 02-redis.md
│   └── 03-sqlite.md
├── combinations/          # 系统调用组合设计
│   ├── 01-epoll-fcntl.md
│   ├── ...
│   └── 08-inotify-epoll.md
├── cfs/                   # Zig 实现的 C 跨平台文件库
│   ├── include/cfs.h
│   ├── src/cfs.zig
│   └── tests/test_c.c
├── wayland-server-guide/  # libwayland-server 源码导读
│   ├── 01-project-map.md
│   ├── ...
│   ├── 09-event-loop-design.md
│   └── example/
├── wayland-client-guide/  # libwayland-client 源码导读
│   ├── 01-project-map.md
│   ├── ...
│   └── example/
├── wayland-notes/         # 源码基础笔记
│   └── README.md
└── vendor/                # 上游源码快照
    └── wayland-1.26.0/
        ├── src/
        ├── protocol/
        └── generated/     # scanner 生成的核心协议代码
```

## 约定

- 示例代码以“清晰”优先，不追求工业级健壮性；每章会指出简化之处。
- 错误检查通常写成 `if (fd == -1) die("open");`，`die()` 内部调用 `perror` 并退出。
- 所有程序默认在 Linux 上运行，路径、权限、`/proc` 等均以 Linux 为准。
- 终端里的 `$` 表示普通用户提示符，`#` 表示 root；绝大多数实验不需要 root。
- 端口示例使用 9000 以上端口，避免和系统服务冲突。

## 需要的工具

```sh
gcc make gdb strace ltrace valgrind man-pages
```

大多数发行版可以用包管理器安装。没有 valgrind 也能学完，用 GCC 的 `-fsanitize=address,undefined` 代替。

## 一个小建议

系统编程最大的坑不是“不会调用函数”，而是 **边界条件**：短读短写、`EINTR`、僵尸进程、文件描述符泄漏、字节序、部分发送。读代码时多问一句“如果这里只成功了一半会怎样”，比背 API 有用得多。

开始吧：[第 1 章 · 系统编程基础](docs/01-basics.md)
