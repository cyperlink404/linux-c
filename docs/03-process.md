# 第 3 章 · 进程：fork、exec 与 wait

> [← 上一章](02-file-io.md) · [返回目录](../README.md) · [下一章：信号 →](04-signals.md)

程序是磁盘上的文件，**进程**是运行中的实例，拥有独立的虚拟地址空间、文件描述符表、信号状态等。Linux 新建进程的两个基本动作是：

- `fork()`：复制当前进程，得到几乎一样的子进程；
- `exec()`：用新程序替换当前进程的地址空间和代码。

shell 就是 `fork` + `exec` + `wait` 的循环。

## 3.1 fork：调用一次，返回两次

```c
#include <unistd.h>

pid_t fork(void);
```

成功时：

- 父进程中返回 **子进程 PID**（> 0）；
- 子进程中返回 **0**；
- 失败返回 `-1`（如 `EAGAIN` 进程数超限、`ENOMEM` 内存不足）。

最基础的骨架：

```c
pid_t pid = fork();
if (pid == -1) {
    perror("fork");
    exit(EXIT_FAILURE);
}

if (pid == 0) {
    /* 子进程 */
    _exit(0);
} else {
    /* 父进程：pid 是子进程的 PID */
    waitpid(pid, NULL, 0);
}
```

### 复制了什么

`fork` 之后子进程拥有父进程地址空间的 **副本**，包括全局变量、堆、栈。现代内核用写时复制（copy-on-write），并不会立刻复制所有内存页：

- 父子进程读同一页时共享物理内存；
- 任一方写入时触发缺页，内核复制该页，再让写入方使用新页。

所以子进程修改变量，父进程看不到；反过来也一样。[`examples/03-process/forkdemo.c`](../examples/03-process/forkdemo.c) 演示了这一点：

```c
int x = 1;
pid_t pid = fork();
if (pid == 0) {
    x = 2;
    printf("child: x=%d\n", x);   /* 2 */
    _exit(0);
}
waitpid(pid, NULL, 0);
printf("parent: x=%d\n", x);      /* 仍是 1 */
```

文件描述符表也被复制，但父子进程的 fd 指向 **同一个打开文件描述**，所以共享文件偏移。如果父子各自 `write` 同一个 fd，偏移会互相影响；如果各自 `open` 一次，则偏移独立。

### 一个常见陷阱：缓冲区被复制

```c
printf("before fork\n");   /* 输出到管道时是全缓冲，还在用户态 */
pid_t pid = fork();
if (pid == 0)
    _exit(0);
/* 父进程退出时刷新缓冲区，子进程若调用 exit 也会刷新，导致重复输出 */
```

规则：`fork` 前 `fflush` 所有输出流；子进程用完直接 `_exit`，不要调用 `exit`（后者会刷新从父进程继承的 `FILE` 缓冲区）。

## 3.2 exec：换一个程序继续跑

`exec` 不是“运行一个程序然后返回”，而是 **替换当前进程的代码段、数据段、堆栈**。PID 不变，打开的文件描述符默认保留（除非设了 `O_CLOEXEC`），然后从新程序的 `main` 开始执行。

常见家族：

| 函数 | 参数形式 | 是否查 `PATH` |
|------|----------|---------------|
| `execl(path, arg0, ..., NULL)` | 逐个列出 | 否 |
| `execv(path, argv)` | 数组 | 否 |
| `execvp(file, argv)` | 数组 | 是 |
| `execve(path, argv, envp)` | 数组 + 环境 | 否，唯一真正的系统调用 |
| `execvpe(file, argv, envp)` | 数组 + 环境 | 是（GNU 扩展） |

`argv[0]` 是程序看到的“名字”，不一定是路径。例如：

```c
char *argv[] = { "ls", "-l", "/", NULL };
execvp("ls", argv);
```

`exec` 成功 **永不返回**；返回 `-1` 一定意味着失败。因此后面要跟 `perror` + `_exit(127)`：

```c
execvp(argv[0], argv);
perror("execvp");
_exit(127);
```

[`examples/03-process/execdemo.c`](../examples/03-process/execdemo.c) 用子进程执行 `ls -l /`，父进程等待：

```sh
./bin/03-process/execdemo
```

### 环境变量

环境是一个 `char **` 数组，每个元素形如 `NAME=value`，以 `NULL` 结尾，全局变量 `environ` 指向它。

```c
extern char **environ;
setenv("GREETING", "hi", 1);
unsetenv("GREETING");
char *val = getenv("GREETING");
```

`execv`/`execvp` 默认继承当前环境；`execve`/`execvpe` 可以传入自定义环境。注意 `getenv` 返回的指针可能被后续 `setenv` 失效。

## 3.3 wait：回收子进程与解析退出状态

子进程结束后不会立刻消失，内核保留其退出状态，等待父进程读取，这时的进程叫 **僵尸进程**（zombie，状态 `Z`）。父进程调用 `wait`/`waitpid` 后，僵尸才被回收。

```c
#include <sys/wait.h>

pid_t wait(int *wstatus);                       /* 任意一个子进程 */
pid_t waitpid(pid_t pid, int *wstatus, int options);
```

`waitpid` 的 `pid`：

| 值 | 含义 |
|----|------|
| `> 0` | 等待指定子进程 |
| `-1` | 等待任意子进程 |
| `0` | 等待同一进程组的任意子进程 |
| `< -1` | 等待进程组 ID 为 `-pid` 的任意子进程 |

`options` 常用 `WNOHANG`（不阻塞，没有已结束子进程就返回 0）和 `WUNTRACED`（也报告被停止的子进程）。

状态不能直接看，要用宏解析：

```c
if (WIFEXITED(status))
    printf("exited with %d\n", WEXITSTATUS(status));
else if (WIFSIGNALED(status))
    printf("killed by signal %d (%s)\n",
           WTERMSIG(status), strsignal(WTERMSIG(status)));
else if (WIFSTOPPED(status))
    printf("stopped by signal %d\n", WSTOPSIG(status));
```

`[examples/03-process/status.c`](../examples/03-process/status.c) 创建四个子进程，分别正常退出 0、正常退出 42、被 `SIGSEGV` 杀死、被 `SIGABRT` 杀死，然后逐个打印解析结果。

几个易错点：

- 退出码只有低 8 位有效，`exit(256)` 实际是 0；
- 子进程被信号杀死时没有“退出码”，只有信号编号；
- `system()` 的返回值也要用这套宏解析，不能直接当退出码；
- 父进程不等待就退出，子进程会被 PID 1（或最近的 subreaper）收养，不会变僵尸；但长期运行的父进程必须主动回收。

### 僵尸与孤儿

- **僵尸**：已退出、未被父进程 `wait`。占用 PID 和少量内核结构，不占内存。用 `ps aux | grep Z` 可看到。
- **孤儿**：父进程先退出，被 init/subreaper 收养，继续运行。`nohup cmd &` 就是利用这一点。

容器里 PID 1 不回收子进程是僵尸泛滥的常见原因，需要在 PID 1 程序里 `waitpid(-1, ..., WNOHANG)` 循环回收。

## 3.4 进程标识与层级

```c
pid_t getpid(void);    /* 自己的 PID */
pid_t getppid(void);   /* 父进程 PID */
pid_t getpgrp(void);   /* 进程组 ID */
pid_t getsid(pid_t);   /* 会话 ID */
```

shell 通过 **进程组** 管理前台/后台作业，通过 **会话** 管理终端。第 4 章讲信号时会看到：`Ctrl-C` 是终端驱动把 `SIGINT` 发给整个前台进程组，而不是只发给某个进程。

查看进程树：

```sh
ps -ef --forest
pstree -p
cat /proc/<pid>/status
```

## 3.5 system 与 popen：方便但有坑

```c
int system(const char *command);   /* fork + /bin/sh -c + wait */
FILE *popen(const char *command, const char *mode);  /* 管道 + shell */
```

`system` 会启动 `/bin/sh`，受 `PATH`、`IFS`、信号屏蔽、shell 元字符影响。处理不可信输入时不要拼接字符串，否则就是命令注入。需要精细控制时，自己 `fork` + `exec`，用参数数组传参。

`popen` 适合快速读取命令输出，但只能单向，且同样经过 shell。

## 3.6 本章示例

```sh
make
./bin/03-process/forkdemo
./bin/03-process/execdemo
./bin/03-process/status
```

观察 `status` 的输出，再运行：

```sh
./bin/03-process/forkdemo &   # 然后立刻查看 ps，体会父子进程
ps -o pid,ppid,stat,comm -p $!
```

## 3.7 练习

1. 写一个程序，父进程创建 3 个子进程，每个子进程打印自己的 PID 和序号后 `_exit(i)`；父进程用 `waitpid` 按任意顺序回收，并打印每个退出码。
2. 实现一个简易 `system()`：`fork` → 子进程 `execl("/bin/sh", "sh", "-c", cmd, NULL)` → 父进程 `waitpid`，返回与 `system` 相同的状态格式。
3. 写一个“守护进程”骨架：两次 `fork`、`setsid`、`chdir("/")`、把 0/1/2 重定向到 `/dev/null`。解释每一步解决什么问题。
4. 修改 `execdemo.c`，让子进程执行一个不存在的命令，观察父进程拿到的状态。`_exit(127)` 与 shell 的约定有什么关系？
5. 用 `strace -f` 观察 `forkdemo`，找到 `clone`、`wait4`、`exit_group` 等调用。

---

想继续深入 `clone`、调度器、namespace、cgroup 和 pidfd，见[第 14 章](14-process-scheduler.md)。

下一章：如何让程序优雅地响应 `Ctrl-C`？为什么信号处理函数里不能 `printf`？`EINTR` 又是怎么来的？
