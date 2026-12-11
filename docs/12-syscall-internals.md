# 第 12 章 · 系统调用、内核边界与可观测性

> [← 上一章](11-project-minishell.md) · [返回目录](../README.md) · [下一章：文件 I/O 深入 →](13-file-io-advanced.md)

前 11 章主要回答“怎么用”。从这一章开始，我们往内核边界走：一次系统调用到底发生了什么、`errno` 从哪里来、为什么 `strace` 能看到一切、怎样判断一个优化是否真的减少了内核开销。

## 12.1 一次系统调用的完整路径

以 x86-64 上的 `write(1, buf, len)` 为例：

1. 用户代码把系统调用号放进 `rax`，参数放进约定寄存器；
2. 执行 `syscall` 指令，CPU 切换到内核态；
3. 内核根据 `rax` 查系统调用表，执行 `ksys_write`；
4. 内核访问文件描述符表，把数据写入页缓存或设备；
5. 返回值放回 `rax`，执行 `sysret` 回到用户态；
6. glibc 的包装函数检查返回值，若在 `-4095..-1` 范围，就把它转成 `-1` 并设置 `errno`。

x86-64 Linux 的系统调用 ABI：

| 用途 | 寄存器 |
|------|--------|
| 系统调用号 | `rax` |
| 第 1–6 个参数 | `rdi`、`rsi`、`rdx`、`r10`、`r8`、`r9` |
| 返回值 | `rax` |
| 被破坏的寄存器 | `rcx`、`r11` |

注意第 4 个参数是 `r10`，不是 `rcx`（`syscall` 指令会用 `rcx` 保存返回地址）。这也是为什么系统调用不能简单套用普通 C 函数调用约定。

不同架构（ARM64、RISC-V、x86-32）的寄存器约定不同，所以应用代码应优先使用 libc 包装函数或 `syscall()`，不要手写汇编，除非你在做运行时、沙箱或性能极端敏感的代码。

## 12.2 系统调用号与 syscall()

`<sys/syscall.h>` 提供 `SYS_xxx` 常量：

```c
#include <sys/syscall.h>
#include <unistd.h>

long pid = syscall(SYS_getpid);
long tid = syscall(SYS_gettid);
```

`syscall()` 是 glibc 提供的通用入口，它按平台 ABI 把参数放进寄存器。它和专用包装函数的区别：

- `getpid()` 通常只是 libc 包装，某些版本可能做缓存；`syscall(SYS_getpid)` 一定走真正的系统调用入口；
- 两者失败语义相同：返回 `-1` 并设置 `errno`；
- 真正的 vDSO 例子是 `clock_gettime`、`gettimeofday`、`time`、`getcpu`，不是 `getpid`。

完整示例：[`examples/12-internals/raw_syscall.c`](../examples/12-internals/raw_syscall.c)。

```sh
make
./bin/12-internals/raw_syscall
strace -e trace=getpid,gettid,write ./bin/12-internals/raw_syscall
```

### 返回值和 errno

内核内部返回的是负错误码，例如 `-ENOENT`。libc 包装函数把它转换：

```text
内核返回 -2  ->  libc 返回 -1，errno = 2 (ENOENT)
```

因此用户态判断必须是：

```c
ssize_t n = write(fd, buf, len);
if (n == -1) {
    /* errno 有效 */
}
```

不能用“返回值是不是负数”判断内核错误，因为 `syscall()` 已经把负值转换掉了。也不能用 `errno != 0` 判断成功与否，成功的调用不会清零 `errno`。

## 12.3 vDSO：不进入内核的系统调用

有些“系统调用”其实由内核映射到用户态的一小段代码完成，叫 **vDSO**（virtual dynamic shared object）。典型例子：

- `clock_gettime(CLOCK_MONOTONIC, ...)`
- `gettimeofday()`
- `time()`
- `getcpu()`

这些操作只读内核维护的数据，不需要切换特权级。glibc 会优先调用 vDSO，失败才退回真正的系统调用。可以用 `/proc/self/maps` 看到 `[vdso]`：

```sh
cat /proc/self/maps | grep vdso
```

这意味着：

- 用 `strace` 看不到 vDSO 调用（因为它没进内核）；
- 微基准测试中，`clock_gettime` 通常比 `syscall(SYS_clock_gettime)` 快一个数量级；
- 但 vDSO 只覆盖极少数调用，不要以为所有系统调用都能这样优化。

[`examples/12-internals/syscall_cost.c`](../examples/12-internals/syscall_cost.c) 用循环对比 `getpid()`/`syscall(SYS_getpid)` 和 `clock_gettime`/`syscall(SYS_clock_gettime)` 的耗时。数字因机器而异，重点看数量级：

```sh
./bin/12-internals/syscall_cost
```

> 微基准很容易被 CPU 频率、调度、编译优化和 Spectre 缓解措施影响。不要拿一次结果下结论，至少重复运行并看中位数。

## 12.4 系统调用开销与批处理

一次系统调用的成本大致包括：

- 特权级切换、保存/恢复寄存器；
- 内核入口的 Spectre/Meltdown 缓解措施；
- 参数校验、锁、页表/页缓存访问；
- 返回用户态。

在普通 x86-64 上，空系统调用通常在几百纳秒量级；涉及磁盘、网络或锁竞争时会高得多。优化思路不是“消灭所有系统调用”，而是：

1. **减少不必要的调用**：合并小写入、用缓冲、批量处理；
2. **避免重复进入内核**：缓存 `getpid`、`getuid` 等不变量；
3. **用更合适的接口**：`sendfile`/`splice` 减少拷贝，`io_uring` 批量提交；
4. **用 vDSO**：时间、CPU 编号等；
5. **先测量再优化**：`strace -c`、`perf stat`、`perf trace`。

一个常见例子是日志：每条日志一次 `write`，在 QPS 高时系统调用占比会很高。批量缓冲、`writev` 或专用日志线程可以显著降低开销。

## 12.5 seccomp：限制进程能调用什么

`seccomp` 允许进程安装 BPF 过滤器，限制自己（及子进程）能使用的系统调用。容器运行时、浏览器沙箱大量使用它。

基本步骤：

```c
prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog);
```

其中 `prog` 是 `struct sock_filter` 数组，定义每个系统调用号允许、拒绝或杀死进程。完整示例通常需要 `linux/seccomp.h`、`linux/filter.h`，并且要处理架构检查。这里不展开完整过滤器，先记住三点：

- 过滤器一旦安装，通常不可撤销；
- 拒绝时默认返回 `EPERM`/`ENOSYS` 或触发 `SIGSYS`；
- 必须先用 `PR_SET_NO_NEW_PRIVS`，否则非特权进程无法安装。

`seccomp` 是“最小权限”的工具，不是性能工具；它会让每次系统调用多一次 BPF 判断，但通常远小于系统调用本身的开销。

## 12.6 观测工具链

### strace

```sh
strace -f -T -e trace=file ./prog       # 只看文件相关调用，显示耗时
strace -f -c ./prog                     # 统计调用次数和总耗时
strace -f -e trace=network ./prog
strace -p <pid>                         # 附加到运行中的进程
```

`strace` 通过 `ptrace` 拦截系统调用，开销很大，不适合做性能基准，但非常适合回答“程序到底打开了哪些文件、卡在哪个调用”。

### perf

```sh
perf stat ./prog
perf trace ./prog
perf record -g ./prog && perf report
perf top
```

`perf trace` 比 `strace` 轻量，能看系统调用和部分内核事件；`perf record` 采样用户态/内核态调用栈，定位 CPU 热点。

### /proc 与 /sys

```sh
cat /proc/<pid>/status
cat /proc/<pid>/wchan          # 内核中等待的符号
cat /proc/<pid>/stack          # 内核栈（需要权限）
ls -l /proc/<pid>/fd
cat /proc/<pid>/maps
```

`/proc/<pid>/wchan` 能快速判断进程是阻塞在 `read`、`futex` 还是 `epoll_wait`。

### eBPF

`bpftrace` 可以在不修改程序的情况下挂到内核函数、系统调用和用户态探针上：

```sh
bpftrace -e 'tracepoint:syscalls:sys_enter_openat { printf("%s %s\n", comm, str(args->filename)); }'
```

它比 `strace` 更适合生产环境，但需要 root 或相应 capability，并且要理解探针语义。

## 12.7 本章示例

```sh
make
./bin/12-internals/raw_syscall
./bin/12-internals/syscall_cost
strace -c ./bin/12-internals/raw_syscall
```

## 12.8 练习

1. 用 `syscall()` 实现 `getpid`、`gettid`、`write`，再用 `strace` 验证它们确实进入了内核。
2. 用 `getauxval(AT_SYSINFO_EHDR)` 打印 vDSO 的基地址，并在 `/proc/self/maps` 中找到对应区间。
3. 写一个微基准，比较 1 字节和 4096 字节 `write` 的系统调用/吞吐差异；解释结果。
4. 用 `strace -c` 统计 `find /usr -name '*.so'` 的系统调用分布，找出最耗时的类别。
5. 阅读 `man 2 seccomp`，写一个只允许 `read/write/exit_group` 的最小过滤器，并观察越界调用如何失败。

---

下一章深入文件 I/O：为什么 `write` 返回了但数据还没落盘？`O_DIRECT`、`sendfile`、`splice`、`io_uring` 各自解决什么问题？
