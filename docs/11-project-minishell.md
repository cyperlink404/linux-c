# 第 11 章 · 综合项目：写一个迷你 shell

> [← 上一章](10-memory.md) · [返回目录](../README.md) · [下一章：系统调用深入 →](12-syscall-internals.md)

把前面学的拼起来：`fork`、`exec`、`wait`、管道、`dup2`、文件描述符、信号。我们要实现 `mysh`，支持：

- 交互式提示符和从管道读脚本；
- 命令执行、`PATH` 查找；
- 多个命令的管道 `a | b | c`；
- 输入/输出重定向 `< file`、`> file`、`>> file`；
- 引号（单引号、双引号）和反斜杠转义；
- 内建命令 `cd`、`exit`、`help`；
- `Ctrl-C` 只杀前台子进程，不杀 shell 自己。

完整代码：[`examples/11-project/minishell.c`](../examples/11-project/minishell.c)。

## 11.1 整体结构

```text
main
 ├─ 安装信号处理（忽略 SIGINT/SIGQUIT）
 ├─ 循环：打印提示符 → getline → parse_line
 │        ├─ 内建命令：cd / exit / help
 │        └─ 外部命令：run_pipeline
 │              ├─ 创建 N-1 个 pipe
 │              ├─ fork N 次，child_exec
 │              │     ├─ dup2 管道 fd
 │              │     ├─ dup2 重定向文件
 │              │     └─ execvp
 │              └─ 父进程关闭所有 pipe，waitpid 所有子进程
 └─ 退出
```

四个阶段：**读取 → 分词 → 解析 → 执行**。把解析和执行分开，是 shell、编译器、解释器的通用设计。

## 11.2 分词：把一行拆成 token

输入：

```text
echo "hello world" | wc -w > /tmp/out
```

希望得到：

```text
WORD(echo) PIPE WORD("hello world") PIPE WORD(wc) WORD(-w) OUT WORD(/tmp/out)
```

难点：

- 引号内的空格不是分隔符；
- 引号本身不进入参数；
- `|`、`<`、`>` 即使和单词粘在一起，也要拆开（`hi>out`）；
- 空引号 `""` 是一个合法的空参数；
- 反斜杠转义下一个字符。

实现方式是逐字符扫描，同时把“去引号后的内容”写进一块连续缓冲区。每个 token 的 `text` 指向缓冲区中的位置，因此整行只需一次分配。

核心逻辑（省略错误处理）：

```c
for (size_t i = 0; line[i]; ) {
    char c = line[i];

    if (quote) {
        if (c == quote) { quote = 0; i++; }
        else if (c == '\\' && quote == '"' && line[i + 1]) {
            i++; storage[out++] = line[i++];
        } else {
            storage[out++] = line[i++];
        }
        continue;
    }

    if (isspace((unsigned char)c)) {
        i++;
        /* 结束当前单词 */
    } else if (c == '|' || c == '<' || c == '>') {
        /* 结束单词，生成操作符 token（>> 单独处理） */
    } else if (c == '\'' || c == '"') {
        quote = c;
        i++;
    } else if (c == '\\') {
        i++;
        storage[out++] = line[i++];
    } else {
        storage[out++] = line[i++];
    }
}
```

缓冲区大小取 `strlen(line) + 1` 就够：去掉空格和引号后，字符数不会变多，每个单词额外需要一个 `\0`。

## 11.3 解析：按管道切分命令

```c
struct command {
    char *argv[MAXARGS + 1];
    int argc;
    char *infile;
    char *outfile;
    int append;
};
```

解析规则：

- 遇到 `PIPE`：当前命令必须至少有一个参数，然后开始新命令；
- 遇到 `IN`/`OUT`/`APPEND`：下一个 token 必须是 `WORD`，记录文件名；
- `WORD`：追加到当前命令的 `argv`；
- 行尾：最后一条命令也必须非空。

`argv` 必须以 `NULL` 结尾，这是 `execvp` 的要求：

```c
cmd->argv[cmd->argc] = NULL;
```

重定向放在命令的哪个位置都可以，解析器只记录，不执行：

```text
> out echo hi      # 等价于 echo hi > out
```

## 11.4 执行：fork 之前先建好所有管道

N 条命令需要 N-1 个管道。一次性建好：

```c
int pfd[MAXCMDS][2];

for (int i = 0; i < ncmds - 1; i++) {
    if (pipe(pfd[i]) == -1)
        return -1;
}
```

然后对第 `i` 条命令：

- 如果 `i > 0`，`dup2(pfd[i-1][0], STDIN_FILENO)`；
- 如果 `i < ncmds - 1`，`dup2(pfd[i][1], STDOUT_FILENO)`；
- 显式重定向最后执行，覆盖管道方向；
- 关闭 **所有** 管道 fd，再 `execvp`。

```c
if (i > 0)
    dup2(pfd[i - 1][0], STDIN_FILENO);
if (i < ncmds - 1)
    dup2(pfd[i][1], STDOUT_FILENO);

if (cmd->infile) {
    int fd = open(cmd->infile, O_RDONLY | O_CLOEXEC);
    dup2(fd, STDIN_FILENO);
    close(fd);
}
if (cmd->outfile) {
    int flags = O_WRONLY | O_CREAT | O_CLOEXEC |
                (cmd->append ? O_APPEND : O_TRUNC);
    int fd = open(cmd->outfile, flags, 0666);
    dup2(fd, STDOUT_FILENO);
    close(fd);
}

for (int j = 0; j < ncmds - 1; j++) {
    close(pfd[j][0]);
    close(pfd[j][1]);
}
```

父子进程的 fd 表是复制关系，但指向同一个打开文件描述。父进程创建完所有子进程后，也要关闭所有管道 fd，否则读端永远等不到 EOF。

## 11.5 等待与退出状态

`waitpid` 每个子进程，解析状态：

```c
if (WIFEXITED(status))
    last = WEXITSTATUS(status);
else if (WIFSIGNALED(status)) {
    last = 128 + WTERMSIG(status);
    if (WTERMSIG(status) != SIGINT && WTERMSIG(status) != SIGPIPE)
        fprintf(stderr, "mysh: %s: %s\n",
                cmd->argv[0], strsignal(WTERMSIG(status)));
}
```

`128 + signal` 是 shell 的惯例，例如段错误 `SIGSEGV=11` 对应 139。`SIGINT` 是用户按了 `Ctrl-C`，`SIGPIPE` 是管道下游提前关闭（如 `yes | head`），这两种不需要报错。

## 11.6 内建命令

`cd` 必须由 shell 自己执行，因为子进程 `chdir` 不影响父进程：

```c
if (strcmp(name, "cd") == 0) {
    const char *dir = cmd->argc > 1 ? cmd->argv[1] : getenv("HOME");
    if (dir == NULL) {
        fprintf(stderr, "mysh: cd: HOME not set\n");
    } else if (chdir(dir) == -1) {
        fprintf(stderr, "mysh: cd: %s: %s\n", dir, strerror(errno));
    }
    return 1;
}
```

`exit` 同样必须在父进程里处理，否则只退出子进程。`help` 打印用法。

## 11.7 信号：Ctrl-C 的正确行为

终端把 `Ctrl-C` 发给 **前台进程组** 的所有进程，包括 shell 和它刚 fork 的子进程。如果 shell 不处理，自己也会被 `SIGINT` 杀死。

做法：

1. shell 启动时把 `SIGINT`、`SIGQUIT` 设为 `SIG_IGN`；
2. 子进程 `fork` 之后、`exec` 之前，恢复 `SIG_DFL`。因为 `exec` 会保留被忽略的信号处置，不恢复的话子进程也会忽略 `Ctrl-C`。

```c
/* shell */
signal(SIGINT, SIG_IGN);
signal(SIGQUIT, SIG_IGN);

/* child，fork 后 */
signal(SIGINT, SIG_DFL);
signal(SIGQUIT, SIG_DFL);
```

这样 `Ctrl-C` 杀死前台命令，shell 继续显示提示符。

这还不是完整的作业控制：后台任务、`fg`/`bg`、`Ctrl-Z` 需要 `setpgid`、`tcsetpgrp` 和进程组管理，见练习。

## 11.8 运行

```sh
make
./bin/11-project/minishell
```

交互示例：

```text
mysh> echo hello
hello
mysh> echo "hello   world" | wc -w
2
mysh> pwd
/home/you/linux-c
mysh> cd /tmp
mysh> pwd
/tmp
mysh> ls | grep '^d' | wc -l
...
mysh> echo hi > /tmp/mysh.out
mysh> cat < /tmp/mysh.out
hi
mysh> echo more >> /tmp/mysh.out
mysh> cat /tmp/mysh.out
hi
more
mysh> help
mysh builtins: cd [dir], exit [status], help
mysh> exit 3
```

用管道喂脚本（非交互模式不打印提示符）：

```sh
printf 'echo one\necho two | wc -l\nexit 0\n' | ./bin/11-project/minishell
```

和 bash 对比：

```sh
printf 'echo "a b" | wc -w\n' | ./bin/11-project/minishell
printf 'echo "a b" | wc -w\n' | bash
```

## 11.9 已知局限

这个 shell 刻意保持简单，以下功能没有实现：

- 背景执行 `&`、作业控制、`fg`/`bg`；
- `&&`、`||`、`;`、子 shell `( ... )`；
- 通配符展开（globbing）、变量展开 `$HOME`、命令替换 `$(...)`；
- here-document、`2>`、`2>&1`、`>&`；
- 历史记录、行编辑、Tab 补全（这些通常交给 readline）；
- 重定向作用于内建命令（示例中内建命令忽略重定向）；
- 信号处理在复杂管道下的精细进程组管理。

这些不是“做不到”，而是需要更多状态和系统调用。第 11.10 节的练习会引导你逐个扩展。

## 11.10 练习

1. **后台执行**：解析结尾的 `&`，父进程不 `wait` 该子进程，并打印 `[pid]`。注意回收僵尸（`SIGCHLD` 或 `waitpid(-1, WNOHANG)`）。
2. **`&&` 与 `||`**：按优先级解析命令列表，根据上一条命令的退出状态决定是否执行下一条。
3. **环境变量展开**：在分词后、执行前扫描 `$NAME` 和 `${NAME}`，用 `getenv` 替换。
4. **通配符**：对含 `*`/`?` 的参数调用 `glob(3)`，展开成多个参数。
5. **`2>&1`**：扩展 parser 支持 fd 编号，把 `dup2(1, 2)` 也纳入重定向。
6. **作业控制**：参考 `tcsetpgrp` 与 `setpgid`，让 `Ctrl-C`/`Ctrl-Z` 只作用于前台作业组。
7. **行编辑**：用 GNU readline 替换 `getline`，自动获得历史、补全、快捷键。
8. **管道 + 重定向组合测试**：写一组测试脚本，覆盖 `a | b > c`、`a < c | b`、命令不存在、空命令、未闭合引号等情况。

---

## 结语

到这里，你已经走过了 Linux 系统编程的主干：

- 用 fd 和系统调用访问文件；
- 用 `fork`/`exec` 管理进程；
- 用信号处理异步事件；
- 用管道、共享内存、消息队列做进程间通信；
- 用 pthread 写并发程序；
- 用 `stat`、目录和 inotify 操作文件系统；
- 用 socket 写网络服务；
- 用 `mmap` 理解虚拟内存；
- 最后用一个 shell 把它们串起来。

接下来可以深入的方向：`epoll` 与高性能网络、`io_uring`、容器（namespace/cgroup）、eBPF、文件系统实现、TLS、Rust/C++ 系统编程。基础概念是通用的，API 只是表层。

遇到问题时，回到三件工具：`man`、`strace`、`/proc`。它们能回答绝大多数“到底发生了什么”。
