# 第 10 章 · 虚拟内存与 mmap

> [← 上一章](09-sockets.md) · [返回目录](../README.md) · [下一章：综合项目 →](11-project-minishell.md)

进程看到的地址都不是物理内存地址，而是 **虚拟地址**。内核通过页表把它们映射到物理页，或者映射到文件、设备、共享内存。理解这一层，`malloc`、`mmap`、段错误、内存占用就都不神秘了。

## 10.1 每个进程一副独立的“地图”

一个 Linux 进程的虚拟地址空间大致布局（x86-64）：

```text
高地址
+---------------------+
| 内核空间（用户不可访问） |
+---------------------+
| 栈 stack（向下增长）   |  argv/env、局部变量、返回地址
| ...                 |
| mmap 区域            |  共享库、mmap 文件、大块 malloc
| ...                 |
| 堆 heap（向上增长）    |  malloc 的小块内存
| BSS                 |  未初始化全局/静态变量
| Data                |  已初始化全局/静态变量
| Text (rodata+code)  |  字符串常量、机器码
+---------------------+
低地址
```

几个关键点：

- 栈和堆之间有很大的空洞，并不意味着真的占用物理内存；只有被访问的页才分配（按需分页）。
- `mmap` 区域通常从高地址向下扩展，共享库也加载在这里。
- 每次运行地址都可能不同，这是 ASLR（地址空间布局随机化）。
- 虚拟地址连续，物理页可以不连续；页表负责翻译。

用程序观察：[`examples/10-memory/memlayout.c`](../examples/10-memory/memlayout.c)。

```sh
./bin/10-memory/memlayout
cat /proc/self/maps | head
```

`/proc/<pid>/maps` 列出所有 VMA（virtual memory area），包括权限、偏移、inode、路径。`pmap <pid>` 是更友好的视图。

## 10.2 页、页表与缺页

- 页是映射的最小单位，x86-64 通常是 4 KiB（也有 2 MiB/1 GiB 大页）。
- 进程访问一个未映射的地址 → `SIGSEGV`；
- 访问已映射但尚未装入物理页的地址 → **缺页异常**（page fault），内核分配页、读文件、建立映射，然后重新执行指令。这是正常的，不等于错误。
- 写时复制（COW）也靠缺页实现：`fork` 后父子共享只读页，任一方写入触发缺页，内核复制一份。

`/usr/bin/time -v ./prog` 能看到 minor/major page faults。major fault 需要磁盘 I/O，代价高；minor fault 只是内核建立映射。

## 10.3 malloc 的内存从哪里来

`malloc` 是用户态分配器（glibc 的 ptmalloc），它向内核批发内存：

- 小块内存：通过 `brk`/`sbrk` 扩展堆顶部，或者从已有的 free chunk 里切；
- 大块内存：直接 `mmap` 一块匿名映射，`free` 时 `munmap` 归还；
- 多线程：每个线程有 arena，减少锁竞争（arena 数量有上限）。

glibc 默认的 `M_MMAP_THRESHOLD` 是 128 KiB，但会动态调整；不要依赖具体阈值。可以用 `mallopt`/环境变量 `MALLOC_MMAP_THRESHOLD_` 调整，但通常没必要。

`malloc` 不初始化内存，`calloc` 会清零（并检查乘法溢出），`realloc` 可能搬移数据。所有分配都要检查 `NULL`：

```c
size_t n = 1024;
int *p = malloc(n * sizeof *p);
if (p == NULL) {
    perror("malloc");
    exit(EXIT_FAILURE);
}
```

注意 `n * sizeof *p` 本身可能溢出；处理不可信大小时用 `calloc(n, sizeof *p)` 或先检查 `n > SIZE_MAX / sizeof *p`。

`free(NULL)` 是安全的；重复 `free` 或释放非堆指针是未定义行为。`malloc(0)` 可能返回 `NULL` 或一个可 `free` 的指针，取决于实现。

## 10.4 mmap：把文件“搬进”地址空间

```c
#include <sys/mman.h>

void *mmap(void *addr, size_t length, int prot, int flags,
           int fd, off_t offset);
int munmap(void *addr, size_t length);
```

参数：

- `addr`：建议地址，通常传 `NULL` 让内核选；
- `length`：映射长度，内核会向上取整到页大小；
- `prot`：`PROT_READ`、`PROT_WRITE`、`PROT_EXEC`、`PROT_NONE`；
- `flags`：`MAP_SHARED` / `MAP_PRIVATE`，以及 `MAP_ANONYMOUS`、`MAP_FIXED` 等；
- `fd`、`offset`：文件映射时的 fd 和偏移，**offset 必须是页大小的整数倍**；匿名映射传 `-1`，offset 传 0。

失败返回 `MAP_FAILED`（即 `(void *)-1`），不是 `NULL`：

```c
void *p = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
if (p == MAP_FAILED) {
    perror("mmap");
    exit(EXIT_FAILURE);
}
```

### 文件映射示例

[`examples/10-memory/mmap_copy.c`](../examples/10-memory/mmap_copy.c) 用 `mmap` 实现 `cat`：

```c
struct stat st;
fstat(fd, &st);
if (st.st_size == 0)
    return 0;                      /* mmap 长度 0 会 EINVAL */

char *p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
if (p == MAP_FAILED)
    die("mmap");

write_all(STDOUT_FILENO, p, (size_t)st.st_size);
munmap(p, (size_t)st.st_size);
```

`MAP_PRIVATE` 表示写时复制，修改不会写回文件；`MAP_SHARED` 的修改会反映到文件（最终由内核回写，可用 `msync` 强制）。

```sh
./bin/10-memory/mmap_copy README.md | head
```

### 优点与坑

优点：

- 读文件少一次用户态拷贝（页缓存直接映射）；
- 随机访问大文件方便，不用自己管理缓冲区；
- 多个进程 `MAP_SHARED` 同一文件，天然共享页缓存。

坑：

- 文件在映射期间被截断，访问超出部分会触发 `SIGBUS`；
- 映射长度和文件大小要匹配；访问超出映射范围是 `SIGSEGV`；
- 对小文件/顺序读，`read` 可能一样快甚至更快，别盲目优化；
- 写入 `MAP_SHARED` 不等于立刻落盘，崩溃可能丢数据；需要持久化时 `msync(MS_SYNC)` 或 `fsync`；
- 32 位程序地址空间有限，映射大文件要分段。

## 10.5 匿名映射与父子进程共享

不带文件的 `MAP_ANONYMOUS` 映射就是一块匿名内存，常用于：

- 大块分配（glibc 已替你做）；
- 父子进程共享内存：

```c
int *shared = mmap(NULL, sizeof *shared,
                   PROT_READ | PROT_WRITE,
                   MAP_SHARED | MAP_ANONYMOUS, -1, 0);
*shared = 1;

pid_t pid = fork();
if (pid == 0) {
    *shared = 42;
    _exit(0);
}
waitpid(pid, NULL, 0);
printf("%d\n", *shared);   /* 42 */
```

把 `MAP_SHARED` 改成 `MAP_PRIVATE`，父进程仍看到 1（写时复制）。完整代码：[`examples/10-memory/mmap_shared.c`](../examples/10-memory/mmap_shared.c)。

注意：匿名共享映射只在有亲缘关系的进程间方便共享；无亲缘关系用第 6 章的 `shm_open`。

## 10.6 内存耗尽、overcommit 与 OOM

Linux 默认允许 overcommit：`malloc` 成功不代表物理页已经可用。真正访问时如果内存不足，可能触发 OOM killer，杀死某个进程（不一定是申请者）。

```sh
cat /proc/sys/vm/overcommit_memory
# 0 启发式，1 总是允许，2 严格限制
```

这带来两个实践：

- 分配成功不等于安全，关键系统要限制并发和内存上限（cgroup）；
- 不要写“申请 1TB 试试”的代码，可能把系统拖垮。

`malloc` 返回 `NULL` 时要有降级路径，而不是直接解引用。

## 10.7 栈、递归与线程栈

- 主线程栈大小由 `ulimit -s` 控制（常见 8 MiB）；
- 每个线程默认栈大小通常也是 8 MiB（glibc），可用 `pthread_attr_setstacksize` 调整；
- 递归太深、超大局部数组会栈溢出，触发 `SIGSEGV`；
- 信号处理器默认使用被中断线程的栈；栈溢出时无法执行处理器，可用 `sigaltstack` + `SA_ONSTACK` 提供备用栈。

```sh
ulimit -s
ulimit -s 1024     # 临时改成 1 MiB，观察深递归何时崩
```

## 10.8 排查内存问题

| 工具 | 用途 |
|------|------|
| `valgrind --leak-check=full` | 泄漏、越界、未初始化读 |
| `-fsanitize=address`（ASan） | 越界、use-after-free、泄漏，速度快 |
| `-fsanitize=undefined`（UBSan） | 有符号溢出、空指针、对齐等 UB |
| `-fsanitize=thread`（TSan） | 数据竞争（不能和 ASan 同时用） |
| `/proc/<pid>/status` | `VmSize`、`VmRSS`、`VmPeak` |
| `/proc/<pid>/smaps` | 每个 VMA 的详细内存统计 |
| `pmap -x <pid>` | 映射与 RSS |
| `heaptrack`、`massif` | 堆分配热点 |

编译时加 `-g`，否则栈回溯没有行号。ASan 下运行：

```sh
gcc -fsanitize=address,undefined -g prog.c -o prog
ASAN_OPTIONS=detect_leaks=1 ./prog
```

## 10.9 本章示例

```sh
make
./bin/10-memory/memlayout
./bin/10-memory/mmap_copy README.md | wc -c
./bin/10-memory/mmap_shared
```

多做一步：

```sh
strace -e trace=brk,mmap,munmap ./bin/10-memory/memlayout
```

观察 `malloc(16)` 和 `malloc(1 MiB)` 分别走了哪条路径（输出会因 glibc 版本和当前堆状态而异）。

## 10.10 练习

1. 修改 `memlayout`，把 `/proc/self/maps` 的内容也打印出来，对照每个变量的地址找到它所在的 VMA。
2. 用 `mmap` + `MAP_SHARED` 实现两个进程共享一个计数器，用命名信号量保护，验证修改互相可见。
3. 实现一个简单的 **arena 分配器**：一次 `mmap` 4 MiB，自己按 16 字节对齐切块，支持 `alloc/free`，用 ASan 检查越界。
4. 用 `mmap` 把一个大文件按 1 MiB 分段计算校验和，比较与 `read` 版本的性能（`hyperfine` 或 `time`）。
5. 写一个程序，`mmap` 一个文件后让另一个进程 `truncate` 它，再访问尾部，观察 `SIGBUS`，并用 `sigaction` 捕获打印信息。
6. 解释：为什么 `fork` 后子进程修改变量不影响父进程，但 `mmap(MAP_SHARED)` 的修改会？COW 在什么时刻发生？

---

想继续深入缺页、THP、malloc 内部结构和性能工具，见[第 16 章](16-memory-performance.md)。

最后一章，把进程、信号、管道、fd、exec 串起来：实现一个支持管道和重定向的迷你 shell。
