# 02 · pipe + dup2 + fork + exec + waitpid

> [返回组合目录](README.md)

## 问题

shell 的 `ls | wc -l`、`cmd > file`、`cmd < file` 看起来简单，背后是：

- 创建管道；
- fork 子进程；
- 用 `dup2` 把管道/文件接到 stdin/stdout；
- 关闭所有不需要的 fd；
- exec 新程序；
- 父进程关闭自己的管道端；
- `waitpid` 回收子进程；
- 处理 `SIGPIPE`、`EINTR`、exec 失败。

任何一步漏掉，都可能出现“读者永远等不到 EOF”或“子进程变成僵尸”。

## API 拼图

| API | 作用 |
|-----|------|
| `pipe` / `pipe2(O_CLOEXEC)` | 创建管道 |
| `fork` | 复制进程 |
| `dup2(old, new)` | 让 new 指向 old 的打开文件描述 |
| `close` | 关闭不需要的 fd |
| `execvp` / `execlp` | 替换为外部程序 |
| `waitpid` | 回收子进程、拿退出状态 |
| `fcntl(F_SETPIPE_SZ)` | 调整管道容量（可选） |
| `signal(SIGPIPE, SIG_IGN)` | 避免写已关闭管道直接杀进程 |
| `fcntl(F_SETFD, FD_CLOEXEC)` | exec 时关闭（更推荐 `pipe2`/`O_CLOEXEC`） |

## 代码骨架

仓库示例：[`examples/11-project/minishell.c`](../examples/11-project/minishell.c) 的 `child_exec()` 和 `run_pipeline()`。

父进程创建 N-1 个管道：

```c
int pfd[MAXCMDS][2];

for (int i = 0; i < ncmds - 1; i++) {
    if (pipe(pfd[i]) == -1)
        die("pipe");
}
```

第 i 个子进程：

```c
if (i > 0)
    dup2(pfd[i - 1][0], STDIN_FILENO);

if (i < ncmds - 1)
    dup2(pfd[i][1], STDOUT_FILENO);

/* 显式重定向覆盖管道 */
if (cmd->infile)
    dup2(open(cmd->infile, O_RDONLY), STDIN_FILENO);
if (cmd->outfile)
    dup2(open(cmd->outfile, flags, 0666), STDOUT_FILENO);

/* 所有管道 fd 都要关闭，否则 EOF 永远不来 */
for (int j = 0; j < ncmds - 1; j++) {
    close(pfd[j][0]);
    close(pfd[j][1]);
}

execvp(cmd->argv[0], cmd->argv);
perror("execvp");
_exit(127);
```

父进程 fork 完全部子进程后：

```c
for (int i = 0; i < ncmds - 1; i++) {
    close(pfd[i][0]);
    close(pfd[i][1]);
}

for (int i = 0; i < spawned; i++) {
    int status;
    while (waitpid(pids[i], &status, 0) == -1 && errno == EINTR)
        ;
    /* WIFEXITED/WEXITSTATUS/WIFSIGNALED... */
}
```

## 关键交互

### 1. 读端只有等所有写端关闭才见 EOF

管道读端返回 0 的条件是：**所有**写端 fd 都关闭。常见 bug：

- 父进程忘了关自己的 `pfd[1]`，子进程 `wc` 永远等不到 EOF；
- 第一个子进程继承了后续管道的写端，没有关闭；
- 子进程 `exec` 后新程序继承了多余的管道 fd。

所以规则是：

- 每个子进程只保留它需要的两端，其余全关；
- 父进程在所有 fork 完成后关闭全部管道 fd；
- 需要 exec 的 fd 用 `pipe2(O_CLOEXEC)`，但 `dup2` 到 0/1/2 后目标 fd 的 CLOEXEC 会被清除，这是正确的（新程序需要它）。

### 2. `dup2` 会先关闭目标 fd

`dup2(pfd, STDOUT_FILENO)`：

- 如果 `STDOUT_FILENO` 已打开，先关闭它；
- 让 1 指向 pfd 的打开文件描述；
- 新 fd 的 `FD_CLOEXEC` 被清除（POSIX 语义）；
- `pfd` 本身仍然存在，需要再 `close(pfd)`。

所以 `dup2` 后不要忘记关闭原始 fd。

### 3. `exec` 失败必须 `_exit(127)`

`execvp` 成功不返回；失败返回 -1。子进程如果继续执行父进程代码，会发生非常奇怪的事情。所以：

```c
execvp(cmd->argv[0], cmd->argv);
perror("execvp");
_exit(127);
```

`_exit` 而不是 `exit`：不要刷新从父进程继承的 stdio 缓冲区。

### 4. `SIGPIPE`

`yes | head -n 3` 中 `head` 退出，`yes` 继续写，内核发 `SIGPIPE`。默认终止 `yes`，所以管道能结束。

服务器/长期进程通常应忽略 `SIGPIPE`，改为检查 `EPIPE`：

```c
signal(SIGPIPE, SIG_IGN);
...
if (write(fd, buf, len) == -1 && errno == EPIPE) {
    /* 对端关闭 */
}
```

### 5. `waitpid` 与 EINTR

父进程可能被信号打断：

```c
do {
    ret = waitpid(pid, &status, 0);
} while (ret == -1 && errno == EINTR);
```

如果使用 `SIGCHLD` 处理器，不要在 handler 里做复杂逻辑；设置标志或 self-pipe，主循环回收。

### 6. 管道容量与 `fcntl`

Linux 默认管道容量 64 KiB。可以用：

```c
fcntl(pfd[1], F_SETPIPE_SZ, 1 << 20);
```

但不要依赖它解决背压：管道满时写端仍会阻塞/`EAGAIN`，真正需要的是事件驱动和输出缓冲。

### 7. 进程组与终端

shell 的作业控制还需要：

- `setpgid` 把子进程放到新进程组；
- `tcsetpgrp` 把终端前台进程组设为子进程；
- 父进程等待时处理 `SIGTTOU`/`SIGTTIN`。

第 11 章的迷你 shell 没做作业控制，所以它只忽略 `SIGINT`，不具备 `fg/bg`。

## 常见坑

| 现象 | 原因 |
|------|------|
| `wc` 永远不结束 | 父进程/其他子进程还持有写端 |
| 子进程读到自己的输出 | 管道两端没关对 |
| 子进程卡在 `read` | 上游没有关闭写端，或没有写入 |
| exec 后 fd 泄漏 | 没设 CLOEXEC |
| 父进程收到 `SIGPIPE` 退出 | 写已关闭管道，没忽略信号 |
| 僵尸进程 | 父进程没有 `waitpid` |
| 子进程继承了父进程的锁/缓冲区 | fork 后 exec 前只调用 async-signal-safe 函数 |

## 小实验

```sh
make
./bin/11-project/minishell
mysh> ls -l / | wc -l
mysh> printf 'a\nb\n' | wc -l
strace -f -e trace=pipe,clone,dup2,execve,wait4 ./bin/11-project/minishell
```

用 `lsof -p <pid>` 或 `/proc/<pid>/fd` 观察 fork 后每个进程的 fd 表。

## 练习

1. 用 `pipe2(O_CLOEXEC)` 改写迷你 shell 的管道创建，验证子进程不会继承多余 fd。
2. 实现三级管道 `ls | grep etc | wc -l`，画出每个进程的 fd 表。
3. 实现 `cmd > file 2>&1`，要求正确处理 `dup2` 的顺序。
4. 用 `posix_spawn` 替代 fork+exec，比较代码和错误处理。
5. 给 shell 加作业控制：`setpgid` + `tcsetpgrp`，让 `Ctrl-C` 只影响前台作业组。

---

下一篇：[03 · signalfd + timerfd + eventfd + epoll](03-signalfd-timerfd-eventfd.md)
