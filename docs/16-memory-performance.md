# 第 16 章 · 内存、性能与调试

> [← 上一章](15-event-notification.md) · [返回目录](../README.md)

第 10 章讲了 `mmap` 和虚拟内存的基本模型。这一章继续往下：缺页到底发生在什么时候？THP、`mlock`、`madvise` 改变了什么？`malloc` 为什么有时不还内存给系统？以及如何用 `perf`、eBPF 和 sanitizer 找到真正的问题。

## 16.1 再谈 VMA、页表和缺页

进程地址空间由一组 **VMA**（virtual memory area）描述，每个 VMA 有：

- 起止地址；
- 权限（读/写/执行）；
- 类型（匿名、文件映射、栈、堆等）；
- 后备文件与偏移。

`/proc/<pid>/maps` 和 `smaps` 看到的就是 VMA：

```sh
cat /proc/self/maps
cat /proc/self/smaps_rollup
```

访问一个地址时：

- 没有对应 VMA → `SIGSEGV`；
- VMA 有但页表项不存在 → **缺页异常**，内核分配页/读文件/建立映射，然后重试指令；
- 页存在但被换出 → major fault，需要 I/O；
- 写 COW 页 → minor fault，复制页。

查看缺页次数：

```sh
/usr/bin/time -v ./prog        # Minor/Major page faults
cat /proc/<pid>/stat           # 第 10/12 字段是 minflt/majflt
getrusage(RUSAGE_SELF, &ru);   # ru_minflt / ru_majflt
```

缺页是正常的。大量 minor fault 通常意味着内存访问分散、栈增长、COW；大量 major fault 意味着实际 I/O 压力。

## 16.2 按需分页与预取

`mmap` 只是建立 VMA，不会立刻分配物理页。第一次读写才触发缺页：

```c
char *p = mmap(NULL, 64 << 20, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
/* 此时 RSS 还很小 */
for (size_t i = 0; i < 64 << 20; i += 4096)
    p[i] = 1;                  /* 每页一次 minor fault */
```

如果确定马上要用，可以用 `MAP_POPULATE` 预填充，或 `madvise(MADV_WILLNEED)` 提示预读。代价是启动变慢、内存占用立刻上升。

`madvise` 常用建议：

| 建议 | 含义 |
|------|------|
| `MADV_SEQUENTIAL` | 顺序访问，内核可加大预读 |
| `MADV_RANDOM` | 随机访问，减少预读 |
| `MADV_WILLNEED` | 即将访问，提前读入 |
| `MADV_DONTNEED` | 不再需要，可释放物理页（匿名页会丢内容） |
| `MADV_FREE` | 懒释放，内存压力时才回收 |
| `MADV_HUGEPAGE` / `MADV_NOHUGEPAGE` | 控制 THP |
| `MADV_DONTFORK` | fork 时不复制到子进程 |

## 16.3 透明大页与锁页

**THP**（Transparent Huge Pages）让内核自动使用 2 MiB 大页，减少 TLB miss 和页表遍历。查看：

```sh
cat /sys/kernel/mm/transparent_hugepage/enabled
```

程序可以用 `madvise(MADV_HUGEPAGE)` 对特定区域启用，或 `MADV_NOHUGEPAGE` 关闭。THP 不一定更快：

- 大页分配可能造成内存碎片和延迟抖动；
- 小对象/稀疏访问可能浪费内存；
- 数据库/Java 等通常有自己的大页策略。

`mlock`/`mlockall` 把页锁定在物理内存，避免换出：

```c
mlock(addr, len);
mlockall(MCL_CURRENT | MCL_FUTURE);
```

需要 `RLIMIT_MEMLOCK` 权限。实时程序、加密密钥、DMA 缓冲区常用；不要给整个进程无脑 `mlockall`，会耗尽锁页配额。

## 16.4 malloc 内部：为什么不还给系统

glibc 的 `malloc` 不是直接每次 `brk`/`mmap`，而是分层管理：

- **tcache**：每线程的小块缓存，极快，无锁；
- **fastbins/smallbins/largebins/unsorted bin**：按大小分类的空闲块；
- **arena**：每线程/多线程的分配区，减少锁竞争；
- **mmap 阈值**：大块分配直接 `mmap`，`free` 时可能 `munmap` 归还；
- **top chunk**：堆顶剩余空间，不够时 `brk` 扩展。

所以：

- `free` 小对象通常只是放回 bins，RSS 不会立刻下降；
- 大量小对象 + 多线程会创建多个 arena，虚拟内存和 RSS 都可能上涨；
- 碎片会让“总空闲足够”但“连续大块不足”；
- `malloc_trim(0)` 可以尝试把堆顶归还给系统；
- `mallopt(M_MMAP_THRESHOLD, ...)`、`MALLOC_ARENA_MAX` 可调，但先测量。

观察工具：

```c
malloc_stats();                 /* 打印到 stderr */
malloc_info(0, stdout);         /* XML 格式，较详细 */
```

完整示例：[`examples/16-memory/malloc_info_demo.c`](../examples/16-memory/malloc_info_demo.c)。

```sh
./bin/16-memory/malloc_info_demo | head -40
```

注意：`malloc_info` 输出格式不是稳定 API，适合人工排查，不适合程序解析。

## 16.5 RSS、cgroup 与 OOM

常见内存指标：

| 指标 | 含义 |
|------|------|
| `VmSize` | 虚拟地址空间大小 |
| `VmRSS` | 实际驻留物理页 |
| `RssAnon` | 匿名页 |
| `RssFile` | 文件映射页 |
| `Pss` | 按共享比例分摊的驻留内存 |
| `memory.current` | cgroup 当前内存 |
| `memory.max` | cgroup 硬上限 |

cgroup v2：

```sh
cat /sys/fs/cgroup/memory.current
cat /sys/fs/cgroup/memory.max
cat /sys/fs/cgroup/memory.events
```

`memory.events` 里的 `oom`/`oom_kill` 计数能确认是否发生过 OOM。容器里被 OOM kill 不一定是“系统内存不足”，可能只是 cgroup 限额到了。

Linux 默认 overcommit，`malloc` 成功不代表物理页可用。真正访问时可能触发 OOM killer。关键服务应设置 cgroup 限额、监控 RSS、处理分配失败，并避免无界缓存。

## 16.6 性能工具：从系统调用到 CPU 热点

### perf stat

```sh
perf stat ./prog
perf stat -e cycles,instructions,cache-misses,page-faults ./prog
```

看 IPC、cache miss、上下文切换、缺页。`perf stat` 的开销比 `perf record` 小。

### perf record / report

```sh
perf record -g ./prog
perf report
```

`-g` 采样调用栈，定位用户态和内核态热点。需要符号和调试信息（`-g` 编译）。

### perf trace

```sh
perf trace ./prog
perf trace -e openat,read,write -p <pid>
```

比 `strace` 轻，适合观察系统调用分布。

### eBPF / bpftrace

```sh
bpftrace -e 'tracepoint:syscalls:sys_enter_openat { @[comm] = count(); }'
bpftrace -e 'profile:hz:99 /pid == 1234/ { @[ustack] = count(); }'
```

适合生产环境低开销观测，但需要权限和对探针的理解。

### 内存/并发检查

```sh
valgrind --leak-check=full ./prog
gcc -fsanitize=address,undefined -g prog.c
gcc -fsanitize=thread -g -pthread prog.c
heaptrack ./prog
```

- ASan 快，适合日常；
- valgrind 更细，但慢很多；
- TSan 查数据竞争，不能和 ASan 同时用；
- `heaptrack` 看分配热点和峰值；
- `MALLOC_CHECK_`、`glibc.malloc.tcache_count` 等 tunable 可用于排查，但不要长期依赖。

## 16.7 本章示例

```sh
make
./bin/16-memory/pagefault_demo
./bin/16-memory/malloc_info_demo | head -30
/usr/bin/time -v ./bin/16-memory/pagefault_demo
```

## 16.8 练习

1. 用 `getrusage` 测量顺序访问和跨页跳跃访问的 minor fault 差异，解释结果。
2. 用 `madvise(MADV_DONTNEED)` 释放匿名页，观察 RSS 变化；再访问时缺页次数如何变化？
3. 用 `malloc_info` 观察大量小对象分配/释放后的 arena 和 bin 状态。
4. 用 cgroup v2 限制一个程序的内存，触发 OOM，查看 `memory.events`。
5. 用 `perf record -g` 分析一个 CPU 密集程序，找出最热函数；再用 `perf stat` 看 IPC 和 cache miss。
6. 用 ASan 和 valgrind 分别检查同一个越界程序，比较输出和运行时间。

---

## 深入篇小结

到这里，你已经从“会用 API”走到了“知道内核和运行时在做什么”：

- 系统调用的 ABI、vDSO、`errno` 和观测工具；
- 页缓存、`O_DIRECT`、零拷贝、`io_uring`；
- `clone`、调度、进程组、namespace、cgroup、pidfd；
- `signalfd`、`timerfd`、`eventfd` 和 epoll 事件循环；
- 缺页、THP、malloc 内部、cgroup 内存和性能工具。

接下来最有效的学习方式是选一个真实项目：写一个静态文件服务器、一个进程 supervisor、一个日志收集器，或者读一个你常用的开源系统程序（例如 `ripgrep`、`nginx`、`systemd`、`weston`）的源码。把教程里的工具用在真实代码上，比继续堆 API 更有价值。
