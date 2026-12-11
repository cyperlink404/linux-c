# 第 1 章 · 系统编程基础

> [返回目录](../README.md) · [下一章：文件 I/O →](02-file-io.md)

## 1.1 系统编程到底在写什么

普通 C 程序在 **用户态** 运行，不能直接碰硬件、页表或磁盘。想读写文件、创建进程、收发网络包，必须请求内核代劳。这个请求机制叫 **系统调用**（system call，syscall）。

一次系统调用大致是：

1. 用户程序把系统调用号、参数放进约定的寄存器；
2. 执行 `syscall` 指令，CPU 切换到内核态；
3. 内核检查参数、完成工作，把结果放回寄存器；
4. 返回用户态。出错时，返回值是一个特殊错误码，同时全局变量 `errno` 被设置。

系统编程的大部分内容，就是学习内核提供了哪些系统调用、它们的语义和边界条件，以及如何用 C 库把它们包装成可维护的程序。

## 1.2 系统调用与 C 库函数不是一回事

C 标准库（glibc/musl）的很多函数最终会调用系统调用，但两者层次不同：

| 层次 | 例子 | 特点 |
|------|------|------|
| 系统调用 | `open`、`read`、`write`、`fork`、`socket` | 直接进内核，返回 `-1` 并设置 `errno`，无缓冲 |
| C 库封装 | `fopen`、`fread`、`fwrite`、`printf` | 带用户态缓冲区、格式化、`FILE *` 抽象 |
| 纯用户态 | `strlen`、`memcpy`、`qsort` | 不经过内核 |

举例：

- `fopen` 内部调用 `open`，还会分配 `FILE` 结构。
- `printf` 先把内容写进用户态缓冲区，必要时才调用 `write`。
- `malloc` 通常用 `brk`/`mmap` 向内核批发内存，再在用户态切块零售。

**文件描述符**（file descriptor，fd）是内核给进程分配的“句柄”，本质是一个小整数，索引进程的打开文件表。`0/1/2` 分别是标准输入、标准输出、标准错误，程序启动时已打开。

## 1.3 第一个程序：不用 printf 也能输出

对照阅读 [`examples/01-basics/hello.c`](../examples/01-basics/hello.c)：

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

int main(void)
{
    const char *msg = "hello, Linux system programming!\n";

    ssize_t n = write(STDOUT_FILENO, msg, strlen(msg));
    if (n == -1) {
        perror("write");
        return EXIT_FAILURE;
    }

    struct utsname u;
    if (uname(&u) == -1) {
        perror("uname");
        return EXIT_FAILURE;
    }

    printf("kernel: %s %s %s\n", u.sysname, u.release, u.machine);
    return EXIT_SUCCESS;
}
```

几个细节：

- `write` 的第三个参数是 `size_t`，返回 `ssize_t`（有符号，失败返回 `-1`）。别把返回值塞进 `size_t`，否则 `-1` 会变成巨大的正数。
- `write(STDOUT_FILENO, ...)` 和 `printf(...)` 混用时，`write` 无缓冲、`printf` 有缓冲。重定向到文件时输出顺序仍由调用顺序决定，但涉及 `fork` 时缓冲区会被复制，可能出现重复输出（见第 3 章）。
- `uname` 是系统调用封装，返回 `struct utsname`。

编译运行：

```sh
make
./bin/01-basics/hello
```

`make` 会为每个 `examples/*/*.c` 编译出 `bin/<章节>/<文件名>`。

## 1.4 编译选项：把警告当错误看

教程统一使用：

```sh
gcc -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -O2 -g file.c -o prog
```

| 选项 | 作用 |
|------|------|
| `-std=gnu11` | 使用 C11 + GNU 扩展；`accept4`、`getline` 等需要 |
| `-D_GNU_SOURCE` | 打开 glibc 的扩展声明（`_GNU_SOURCE` 特性宏） |
| `-Wall -Wextra` | 打开大部分有用警告 |
| `-Wpedantic` | 提示非标准用法，学习时帮助你区分可移植接口 |
| `-O2 -g` | 优化同时保留调试信息，二者不冲突 |
| `-pthread` | 链接 pthread 并启用线程相关宏（第 7 章） |
| `-fsanitize=address,undefined` | 运行时检查越界、释放后使用、未定义行为 |

初学阶段建议再加 `-Werror` 做练习，强迫自己处理每个警告。注意 `-pthread` 应该同时出现在编译和链接命令中，不要只写 `-lpthread`。

## 1.5 errno：错误处理的正确姿势

系统调用失败时通常返回 `-1`（也有返回 `NULL`、`0` 等情况，看手册），并设置 `errno`。`errno` 是一个线程局部的宏，每个线程有自己的副本。

正确写法：

```c
int fd = open(path, O_RDONLY);
if (fd == -1) {
    fprintf(stderr, "open %s: %s\n", path, strerror(errno));
    exit(EXIT_FAILURE);
}
```

三条规则：

1. **先看返回值**，不要用 `errno != 0` 判断失败。成功的系统调用不会清零 `errno`，它可能保留上一次失败的值。
2. 如果失败后还要调用其他可能修改 `errno` 的函数（如 `fprintf`、`close`），先把 `errno` 存起来：`int saved = errno; ... errno = saved;`。
3. `strerror` 不保证线程安全，多线程下用 `strerror_r`，或者直接 `perror`（glibc 的 `perror` 是线程安全的）。

完整演示见 [`examples/01-basics/badopen.c`](../examples/01-basics/badopen.c)：

```sh
./bin/01-basics/badopen /no/such/file
# open(/no/such/file) failed: errno=2 (No such file or directory)
# open: No such file or directory
```

`perror` 会自动在消息后加上 `": " + strerror(errno)`，并输出到标准错误。

## 1.6 学会查 man 手册

Linux 的 man 手册按节分类：

| 节 | 内容 | 例子 |
|----|------|------|
| 1 | 用户命令 | `man 1 ls` |
| 2 | 系统调用 | `man 2 open` |
| 3 | C 库函数 | `man 3 printf` |
| 5 | 文件格式/配置 | `man 5 proc` |
| 7 | 概念、协议、约定 | `man 7 tcp`、`man 7 signal` |

同名条目要用节号区分：

```sh
man 2 open      # 系统调用
man 3 fopen     # C 库函数
man 7 pipe      # 管道语义
```

重点看 `RETURN VALUE`、`ERRORS`、`NOTES`、`BUGS` 四节。很多坑（短读、`EINTR`、线程安全）只写在 NOTES 里。

## 1.7 观察程序的工具

### strace：看程序调用了哪些系统调用

```sh
strace ./bin/01-basics/hello
strace -f -e trace=file ./bin/02-file-io/mycat README.md
strace -T -e trace=read,write ./prog    # -T 显示每个调用耗时
```

`-f` 跟踪子进程，排查 `fork`/`exec` 问题必备。

### ltrace：看库函数调用

```sh
ltrace ./prog
```

### /proc：内核暴露的进程信息

```sh
cat /proc/$$/status      # 当前 shell 的状态、内存、线程数
ls -l /proc/$$/fd        # 当前 shell 打开的文件描述符
cat /proc/$$/maps        # 虚拟内存映射
cat /proc/cpuinfo
```

程序运行时也可以查看自己的 `/proc/self/...`，这是理解 fd、内存映射的好材料。

### 其他

```sh
ldd ./prog               # 依赖哪些动态库
nm -D ./prog             # 动态符号表
objdump -d ./prog        # 反汇编
gdb ./prog               # 调试器
valgrind ./prog          # 内存检查（较慢）
```

## 1.8 本章示例

```sh
make
./bin/01-basics/hello
./bin/01-basics/badopen
./bin/01-basics/badopen /etc/passwd
```

用 `strace` 观察这两个程序，找出它们分别调用了哪些系统调用、返回值是什么。

## 1.9 练习

1. 修改 `hello.c`，故意把 `write` 的第一个参数改成 `999`，观察 `errno` 的值并用 `strerror` 打印。
2. 用 `strace -c ./bin/01-basics/hello` 统计系统调用次数和耗时。
3. 写一个程序，用 `open("/proc/self/status", O_RDONLY)` + `read` 读取并打印自己的进程状态。
4. 用 `man 2 write` 找出 `write` 可能返回的部分写入场景，以及 `EINTR` 的含义。

---

下一章我们从 `open/read/write` 出发，写出真正能用的 `cat` 和 `cp`，并处理短读、短写、`EINTR` 这些现实问题。
