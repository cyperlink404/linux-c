# 第 2 章 · 文件 I/O：一切皆文件

> [← 上一章](01-basics.md) · [返回目录](../README.md) · [下一章：进程 →](03-process.md)

Linux 把文件、管道、终端、socket、设备都抽象成“可读写的对象”，统一的入口就是 **文件描述符**。这一章只讲最基础的 `open/read/write/close/lseek`，但会把边界条件讲透。

## 2.1 open：打开或创建文件

```c
#include <fcntl.h>

int open(const char *path, int flags, ... /* mode_t mode */);
```

常用 `flags`（可以用 `|` 组合）：

| 标志 | 含义 |
|------|------|
| `O_RDONLY` / `O_WRONLY` / `O_RDWR` | 只读 / 只写 / 读写，三者选一 |
| `O_CREAT` | 不存在则创建，需要第三个参数 `mode` |
| `O_EXCL` | 与 `O_CREAT` 合用，文件已存在则失败（原子创建） |
| `O_TRUNC` | 打开后截断为 0 字节 |
| `O_APPEND` | 每次 `write` 前自动移到文件末尾（原子） |
| `O_CLOEXEC` | 执行 `exec` 时自动关闭该 fd，防止泄漏给子进程 |
| `O_NONBLOCK` | 非阻塞模式，对管道、socket、终端尤其重要 |

`mode` 只在创建文件时生效，最终权限是 `mode & ~umask`。例如 `umask` 为 `022` 时，`open(..., 0666)` 创建出 `0644`。

```c
int fd = open("out.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
if (fd == -1) {
    perror("open");
    exit(EXIT_FAILURE);
}
```

失败返回 `-1`，成功返回当前进程中最小的未用 fd。新 fd 总是 `O_CLOEXEC` 关闭的现代写法值得养成习惯。

## 2.2 read / write 的返回值不是“全部成功”

```c
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
```

`read`：

- 返回实际读到的字节数，可能小于 `count`；
- 返回 `0` 表示 EOF（对管道/终端也可能是对端关闭）；
- 返回 `-1` 表示错误，常见 `EINTR`（被信号打断）、`EAGAIN`（非阻塞且暂无数据）。

`write`：

- 返回值也可能小于 `count`，特别是 socket、管道、终端；
- 返回 `-1` 通常表示这次调用一个字节都没写（例如被信号打断、`EPIPE`）；
- 写普通文件通常一次写完，但不能假设永远如此。

因此正确写法是循环：

```c
static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n == -1) {
            if (errno == EINTR)
                continue;          /* 被信号打断，重试 */
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}
```

`read` 的 `EINTR` 同样要重试。另一种做法是安装信号时设置 `SA_RESTART`，让内核自动重启部分系统调用，但并非所有调用都能重启，显式循环最可靠。

## 2.3 自己的 cat

完整代码：[`examples/02-file-io/mycat.c`](../examples/02-file-io/mycat.c)。

核心是一个 `cat_fd`：

```c
static int cat_fd(int fd, const char *name)
{
    char buf[4096];

    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "mycat: %s: %s\n", name, strerror(errno));
            return -1;
        }
        if (n == 0)
            break;

        if (write_all(STDOUT_FILENO, buf, (size_t)n) == -1) {
            perror("mycat: write");
            return -1;
        }
    }
    return 0;
}
```

`main` 依次打开每个参数；没有参数时读 `STDIN_FILENO`，这正是 `cat` 支持管道的原因：

```sh
./bin/02-file-io/mycat README.md
echo "hello" | ./bin/02-file-io/mycat
./bin/02-file-io/mycat README.md docs/01-basics.md | wc -l
```

注意：一次 `read` 读多少、`write` 写多少，与文件内容无关，只与缓冲区大小和内核当时状态有关。程序不能依赖“一次读完”。

## 2.4 自己的 cp：创建、截断与“源目标相同”检查

完整代码：[`examples/02-file-io/copy.c`](../examples/02-file-io/copy.c)。

关键步骤：

1. 打开源文件（只读）；
2. 打开目标文件 `O_WRONLY | O_CREAT`，**先不截断**；
3. 用 `fstat` 比较源和目标的 `(st_dev, st_ino)`，相同则拒绝。否则 `cp a a` 会在读之前把源文件清空；
4. 确认不是同一文件后 `ftruncate(dst, 0)`；
5. 循环 `read` + `write_all`；
6. `close` 两个 fd，检查关闭错误。

比较 inode 的代码：

```c
struct stat ss, ds;
if (fstat(src, &ss) == -1 || fstat(dst, &ds) == -1) { ... }

if (ss.st_dev == ds.st_dev && ss.st_ino == ds.st_ino) {
    fprintf(stderr, "copy: input and output are the same file\n");
    exit(EXIT_FAILURE);
}
```

`fstat` 直接作用于 fd，不存在“路径指向的文件被替换”的竞态；先 `stat(path)` 再 `open(path)` 则有 TOCTOU 问题。第 8 章会再讨论。

运行：

```sh
make
./bin/02-file-io/copy README.md /tmp/readme.copy
cmp README.md /tmp/readme.copy && echo same
./bin/02-file-io/copy README.md README.md   # 应报错，且不能损坏源文件
```

## 2.5 lseek：随机访问与稀疏文件

```c
off_t lseek(int fd, off_t offset, int whence);
```

`whence` 可取 `SEEK_SET`（绝对）、`SEEK_CUR`（相对当前）、`SEEK_END`（相对末尾）。普通文件支持随机访问；管道、socket、终端通常不支持，会返回 `ESPIPE`。

`lseek` 允许移动到文件末尾之外，之后再写就会产生 **空洞**（hole）。[`examples/02-file-io/seekdemo.c`](../examples/02-file-io/seekdemo.c) 创建了一个带 1 MiB 空洞的文件：

```c
write(fd, "A", 1);
lseek(fd, 1024 * 1024 - 1, SEEK_SET);
write(fd, "Z", 1);
```

`stat` 看到的大小是 1 MiB，但 `st_blocks`（512 字节块数）很小，因为中间没有真正分配磁盘块，读出来是零。`cp` 默认会把空洞变成实际零字节，`cp --sparse=always` 则会重建空洞。

用 `du` 和 `ls -l` 对比：

```sh
./bin/02-file-io/seekdemo /tmp/hole.bin
ls -l /tmp/hole.bin
du -h /tmp/hole.bin
```

## 2.6 close、dup 与 fcntl

### close

```c
if (close(fd) == -1) {
    /* 某些文件系统（如 NFS）在 close 时才报告写入错误 */
    perror("close");
}
```

关闭后 fd 数字可被新 `open` 复用。**fd 泄漏**是长期运行程序的常见病：循环里 `open` 不 `close`，最终 `EMFILE`（每进程 fd 上限）。用 `ulimit -n` 查看上限，用 `/proc/<pid>/fd` 排查。

### dup / dup2

`dup` 复制 fd（指向同一个打开文件描述），`dup2(oldfd, newfd)` 让 `newfd` 也指向 `oldfd`，必要时先关闭 `newfd`。这是 shell 实现重定向的基础：

```c
int fd = open("out.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
dup2(fd, STDOUT_FILENO);   /* 之后 printf/write(1, ...) 都进文件 */
close(fd);                  /* 原 fd 不再需要，stdout 仍持有引用 */
```

打开文件描述里包含 **文件偏移** 和 **状态标志**（如 `O_APPEND`），所以 `dup` 出来的两个 fd 共享偏移；而两次独立 `open` 同一文件则各有偏移。

### fcntl

```c
int flags = fcntl(fd, F_GETFL);
fcntl(fd, F_SETFL, flags | O_NONBLOCK);       /* 设置非阻塞 */
fcntl(fd, F_SETFD, FD_CLOEXEC);                /* 设置 close-on-exec */
```

`O_APPEND` 的原子性很重要：多个进程同时往日志文件追加时，`lseek(fd, 0, SEEK_END)` 再 `write` 存在竞态，`O_APPEND` 由内核保证“定位 + 写”原子完成。

`fcntl` 的命令远不止这两个：`FD_CLOEXEC`、`F_DUPFD_CLOEXEC`、POSIX/OFD 文件锁、`O_ASYNC`、`F_SETPIPE_SZ` 等都在这一族接口里。完整专题见[第 17 章](17-fcntl.md)。

## 2.7 缓冲：write 与 printf 的差别

`write` 直接进内核；`printf/fwrite` 先写入 `FILE` 的缓冲区：

- 终端通常是行缓冲，遇到 `\n` 刷出；
- 文件/管道通常是全缓冲（常见 4 KiB 或更大），缓冲区满或 `fflush` 才写；
- 程序 `exit` 会刷新所有 `FILE`，`_exit`/`abort` 不会。

看一个经典现象：

```c
printf("hello");     /* 还在用户态缓冲区 */
write(1, "world\n", 6);
```

输出可能是 `world\nhello`（终端行缓冲时，`printf` 没遇到换行）。排错时在关键位置 `fflush(stdout)`，或者统一用 `dprintf(STDERR_FILENO, ...)` 打日志。

## 2.8 本章示例速查

```sh
make
./bin/02-file-io/mycat README.md
./bin/02-file-io/mycat README.md | head -5
./bin/02-file-io/copy README.md /tmp/r.md && cmp README.md /tmp/r.md
./bin/02-file-io/seekdemo /tmp/hole.bin
```

用 `strace -e trace=openat,read,write,close ./bin/02-file-io/mycat README.md` 观察实际系统调用。

## 2.9 练习

1. 给 `mycat` 加 `-n` 选项，输出行号（提示：按字节流统计 `\n`，注意一行跨多次 `read` 的情况）。
2. 实现 `tail -n N file`：先 `lseek` 到文件末尾，向前读块并数换行；文件小于一个块时也能工作。
3. 实现 `tee`：从标准输入读，同时写到标准输出和文件；用 `O_APPEND` 保证追加原子性。
4. 写一个程序，打开同一个文件两次，分别 `lseek` 到不同位置读取，验证两个 fd 的偏移互不影响；再用 `dup` 复制 fd，验证偏移共享。
5. 思考：`write_all` 在收到 `EINTR` 时直接重试是否总是安全？如果部分字节已经写出，重试的起点应该是什么？（提示：看循环里的 `off`。）

---

如果想进一步了解页缓存、`O_DIRECT`、`sendfile`/`splice` 和 `io_uring`，见[第 13 章](13-file-io-advanced.md)。

下一章：`fork` 到底复制了什么？`exec` 之后原来的代码去哪了？僵尸进程为什么必须被 `wait`？
