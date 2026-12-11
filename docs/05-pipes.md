# 第 5 章 · 管道：进程间的单向数据流

> [← 上一章](04-signals.md) · [返回目录](../README.md) · [下一章：IPC →](06-ipc.md)

```sh
ls -l | wc -l
```

竖线背后是两个进程、一个内核缓冲区，以及一套精妙的 fd 管理。这一章我们从 `pipe()` 开始，亲手实现这条命令。

## 5.1 pipe 的基本语义

```c
#include <unistd.h>

int pipe(int pipefd[2]);
```

成功返回 0，`pipefd[0]` 是 **读端**，`pipefd[1]` 是 **写端**。失败返回 -1。

```c
int pfd[2];
if (pipe(pfd) == -1) {
    perror("pipe");
    exit(EXIT_FAILURE);
}
```

管道是 **单向字节流**，没有消息边界。写端写入的字节按顺序从读端读出，内核用环形缓冲区保存，Linux 默认容量通常是 64 KiB（16 页），可通过 `fcntl(fd, F_SETPIPE_SZ, size)` 调整。

关键行为：

- 管道空时，`read` 阻塞（阻塞模式下）；
- 管道满时，`write` 阻塞；
- 所有写端 fd 都关闭后，读端 `read` 返回 0（EOF）；
- 读端全关闭后，再写会触发 `SIGPIPE`，默认终止进程；若忽略该信号，`write` 返回 `-1`/`EPIPE`。

**引用计数**是核心：只要有任何一个 fd 还指向写端，读端就看不到 EOF。所以父子进程必须关闭自己不需要的那一端，否则会互相卡死。

## 5.2 父子进程通过管道通信

完整代码：[`examples/05-pipes/pipe_demo.c`](../examples/05-pipes/pipe_demo.c)。

```c
int pfd[2];
pipe(pfd);

pid_t pid = fork();
if (pid == 0) {
    close(pfd[1]);                 /* 子进程只读 */
    char buf[256];
    ssize_t n;
    while ((n = read(pfd[0], buf, sizeof buf)) > 0)
        write(STDOUT_FILENO, buf, (size_t)n);
    close(pfd[0]);
    _exit(0);
}

close(pfd[0]);                     /* 父进程只写 */
write(pfd[1], "hello through pipe\n", 19);
close(pfd[1]);                     /* 关闭后子进程读到 EOF */
waitpid(pid, NULL, 0);
```

为什么父进程写完后要 `close(pfd[1])`？因为子进程的 `read` 只有在 **所有** 写端关闭后才返回 0；父进程不关，子进程会一直等。

为什么子进程要 `close(pfd[1])`？虽然它不写，但保留写端会让“写端引用数”永远大于 0。如果还有别的读者在等 EOF，就会挂住。

## 5.3 管道与文件描述符：dup2 是关键

管道本身只是两个 fd。要让子进程的 `stdout` 变成管道写端，只需：

```c
dup2(pfd[1], STDOUT_FILENO);   /* 1 号 fd 现在指向管道写端 */
close(pfd[1]);                 /* 原 fd 可以关掉，1 仍持有引用 */
```

`dup2` 会先关闭目标 fd（如果已打开），再复制。此后 `printf`、`write(1, ...)`、甚至 `exec` 后的程序，都自动写进管道。

同理，`dup2(pfd[0], STDIN_FILENO)` 能让子进程从管道读。

## 5.4 实现 `ls -l | wc -l`

完整代码：[`examples/05-pipes/pipe_ls.c`](../examples/05-pipes/pipe_ls.c)。

思路：

1. 父进程创建管道；
2. fork 第一个子进程：`dup2(pfd[1], STDOUT_FILENO)`，关闭两个管道 fd，`execlp("ls", "ls", "-l", "/", NULL)`；
3. fork 第二个子进程：`dup2(pfd[0], STDIN_FILENO)`，关闭两个管道 fd，`execlp("wc", "wc", "-l", NULL)`；
4. 父进程关闭两个管道 fd（它不参与数据流），`waitpid` 两个子进程。

父进程的 `close` 非常重要：如果父进程保留写端，`wc` 永远等不到 EOF，因为管道的写端引用数没归零。

运行：

```sh
make
./bin/05-pipes/pipe_ls
```

它等价于：

```sh
ls -l / | wc -l
```

### 简化与局限

这个例子硬编码了两条命令，没有解析参数，也没有处理 `exec` 失败后的清理。真实 shell 需要：

- 任意数量的命令，N 条命令需要 N-1 个管道；
- 每条命令的 fd 表正确设置（第 i 条读上一个管道，写下一个管道）；
- 父进程在所有 fork 完成后关闭全部管道 fd；
- 处理 `SIGPIPE` 和子进程退出状态。

第 11 章的迷你 shell 会完整实现这些。

## 5.5 SIGPIPE：写一个没人读的管道

```sh
yes | head -n 3
```

`head` 读三行后退出，关闭读端。`yes` 继续写，内核给它发 `SIGPIPE`，默认终止，所以命令能正常结束。

服务器程序通常要忽略 `SIGPIPE`，改为检查 `EPIPE`：

```c
signal(SIGPIPE, SIG_IGN);

ssize_t n = write(fd, buf, len);
if (n == -1 && errno == EPIPE) {
    /* 对端已关闭，清理连接 */
}
```

对 socket 还可以用 `send(..., MSG_NOSIGNAL)`，只影响这一次发送，不改变全局信号处置。

## 5.6 原子性与消息边界

管道不保留消息边界。写两次 `"abc"`、`"def"`，读端可能一次读到 `"abcdef"`，也可能分多次读。

POSIX 保证：向管道写入不超过 `PIPE_BUF`（Linux 上是 4096 字节）的数据是 **原子** 的，多个写者不会交错。超过 `PIPE_BUF` 的写入可能被拆分，多个进程同时写就会交错。

需要消息边界时：

- 自己加长度前缀或分隔符；
- 用 `SOCK_SEQPACKET`/`SOCK_DGRAM` 的 `socketpair`；
- 用 POSIX 消息队列（第 6 章）。

## 5.7 FIFO：有名字的管道

匿名管道只能用于有共同祖先的进程。**FIFO**（命名管道）在文件系统中有一个路径，任意进程都能打开：

```sh
mkfifo /tmp/myfifo
```

```c
#include <sys/stat.h>

if (mkfifo("/tmp/myfifo", 0666) == -1 && errno != EEXIST) {
    perror("mkfifo");
}
```

打开 FIFO 的行为和普通文件不同：

- `open(fifo, O_RDONLY)` 会阻塞，直到有进程以写方式打开；
- `open(fifo, O_WRONLY)` 会阻塞，直到有进程以读方式打开；
- 加 `O_NONBLOCK` 可以避免阻塞，但读端在无写者时会读到 EOF。

一个简单的“聊天”：

```sh
# 终端 A
cat > /tmp/myfifo
# 终端 B
cat /tmp/myfifo
```

FIFO 中的数据不落盘，只是内核缓冲区；FIFO 文件本身会一直存在，需要 `unlink` 删除。

## 5.8 popen：把管道和 shell 打包

```c
FILE *fp = popen("ls -l / | wc -l", "r");
char line[256];
while (fgets(line, sizeof line, fp))
    fputs(line, stdout);
pclose(fp);
```

`popen` 内部 `fork` + `/bin/sh -c` + 管道，适合快速脚本化。代价是：

- 经过 shell，有命令注入风险；
- 只能单向；
- 拿不到子进程的精确退出状态（`pclose` 返回 `wait` 状态，要用 `WEXITSTATUS` 解析）。

需要双向通信时用 `socketpair` 或两个管道。

## 5.9 本章示例

```sh
make
./bin/05-pipes/pipe_demo
./bin/05-pipes/pipe_ls
strace -f -e trace=pipe,dup2,read,write,close ./bin/05-pipes/pipe_ls
```

用 `strace -f` 可以清楚看到两次 `clone`、三次 `close`（两个子进程 + 父进程）和 `execve`。

## 5.10 练习

1. 实现三级管道：`ls -l / | grep '^d' | wc -l`。先画 fd 流向图，再写代码。
2. 写一个 `pipeline` 程序，从命令行接收 `cmd1 | cmd2`（参数用 `--` 分隔），动态创建管道并用 `execvp` 执行。
3. 实现 `yes | head -n 3` 的效果，但自己写 `yes`，观察不处理 `SIGPIPE` 时进程如何退出；再用 `signal(SIGPIPE, SIG_IGN)` 观察 `EPIPE`。
4. 用 FIFO 实现两个终端之间的单向消息传递，要求读端能处理写端断开后重新打开。
5. 思考：如果父进程在 fork 子进程 A 后、fork 子进程 B 前一直保留管道两端，`wc` 会不会提前收到 EOF？为什么？

---

下一章：除了管道，Linux 还提供共享内存、信号量、消息队列。它们各自适合什么场景？POSIX 和 System V 两套 API 又该怎么选？
