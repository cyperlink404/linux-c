# 附录 · 系统编程速查表

> [返回目录](../README.md) · [上一章：综合项目](11-project-minishell.md)

## 编译与调试

```sh
gcc -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -O2 -g \
    -pthread prog.c -o prog

gcc -fsanitize=address,undefined -g prog.c -o prog
gcc -fsanitize=thread -g -pthread prog.c -o prog

strace -f -e trace=file,process ./prog
strace -f -T -e trace=read,write ./prog
ltrace ./prog
gdb ./prog
valgrind --leak-check=full ./prog
```

## man 手册分节

```sh
man 1 ls       # 命令
man 2 open     # 系统调用
man 3 fopen    # C 库函数
man 5 proc     # 文件格式
man 7 signal   # 概念/协议
man 7 signal-safety
```

## 文件描述符与错误处理

```c
int fd = open(path, O_RDONLY | O_CLOEXEC);
if (fd == -1) {
    int saved = errno;
    fprintf(stderr, "open %s: %s\n", path, strerror(saved));
    errno = saved;
    perror("open");
    exit(EXIT_FAILURE);
}
```

- 失败看返回值，不要用 `errno != 0` 判断。
- `errno` 是线程局部的宏，跨函数保存要立即复制。
- 退出码只有低 8 位；被信号杀死只有信号编号。

## 可靠的 I/O 循环

```c
static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}
```

`read` 同样要处理 `EINTR`，返回 0 才是 EOF，短读是正常的。

## 常用 open 标志

| 标志 | 用途 |
|------|------|
| `O_RDONLY` / `O_WRONLY` / `O_RDWR` | 访问模式，三选一 |
| `O_CREAT` | 不存在则创建，需 mode |
| `O_EXCL` | 与 `O_CREAT` 合用，已存在则失败 |
| `O_TRUNC` | 截断 |
| `O_APPEND` | 原子追加 |
| `O_CLOEXEC` | exec 时关闭 |
| `O_NONBLOCK` | 非阻塞 |

## 文件元数据

```c
struct stat st;
lstat(path, &st);              /* 不跟随符号链接 */
S_ISREG(st.st_mode);
S_ISDIR(st.st_mode);
S_ISLNK(st.st_mode);
st.st_size;                    /* 逻辑大小 */
st.st_blocks * 512;            /* 实际磁盘占用 */
```

`stat` 跟随符号链接，`lstat` 不跟随，`fstat` 作用于 fd。

## 进程

```c
pid_t pid = fork();
if (pid == 0) {
    execlp("ls", "ls", "-l", NULL);
    perror("execlp");
    _exit(127);
}

int status;
while (waitpid(pid, &status, 0) == -1 && errno == EINTR)
    ;
if (WIFEXITED(status))
    printf("code=%d\n", WEXITSTATUS(status));
else if (WIFSIGNALED(status))
    printf("signal=%d\n", WTERMSIG(status));
```

- `fork` 前 `fflush`，子进程用 `_exit`。
- 不等待的子进程会变僵尸；父进程先退出则是孤儿。
- `exec` 成功不返回；失败返回 -1。

## 信号

```c
static volatile sig_atomic_t stop;

static void handler(int sig)
{
    (void)sig;
    stop = 1;
}

struct sigaction sa = {0};
sa.sa_handler = handler;
sigemptyset(&sa.sa_mask);
sa.sa_flags = SA_RESTART;
sigaction(SIGTERM, &sa, NULL);
```

无竞态等待：

```c
sigset_t block, old;
sigemptyset(&block);
sigaddset(&block, SIGTERM);
sigprocmask(SIG_BLOCK, &block, &old);

/* 安装处理器后 */
while (!stop)
    sigsuspend(&old);
```

处理器里只调用 async-signal-safe 函数：`write`、`_exit`、`kill`、`waitpid`、`sem_post` 等；不要 `printf`/`malloc`。

## 管道与重定向

```c
int pfd[2];
pipe(pfd);

pid_t pid = fork();
if (pid == 0) {
    dup2(pfd[1], STDOUT_FILENO);
    close(pfd[0]);
    close(pfd[1]);
    execlp("ls", "ls", NULL);
    _exit(127);
}
close(pfd[0]);
close(pfd[1]);        /* 父进程必须关闭所有不用的管道端 */
waitpid(pid, NULL, 0);
```

- 读端要等所有写端关闭才见 EOF。
- 忽略 `SIGPIPE` 或对 socket 用 `MSG_NOSIGNAL`。
- `PIPE_BUF`（Linux 4096）以内的写入是原子的。

## 线程

```c
pthread_t tid;
pthread_create(&tid, NULL, worker, arg);
pthread_join(tid, &ret);

pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_lock(&m);
/* 临界区 */
pthread_mutex_unlock(&m);

pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
pthread_mutex_lock(&m);
while (!condition)
    pthread_cond_wait(&cv, &m);
pthread_mutex_unlock(&m);
```

- 链接和编译都要 `-pthread`。
- 条件变量必须用 `while` 等待。
- 固定加锁顺序，避免 ABBA 死锁。
- 数据竞争用 TSan 查；未定义行为不要靠“跑起来正常”判断。

## 共享内存与信号量

```c
int fd = shm_open(name, O_CREAT | O_RDWR, 0600);
ftruncate(fd, size);
void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
close(fd);
/* ... */
munmap(p, size);
shm_unlink(name);

sem_t *sem = sem_open(semname, O_CREAT, 0600, 0);
sem_wait(sem);
sem_post(sem);
sem_close(sem);
sem_unlink(semname);
```

共享内存本身不同步，必须配信号量/互斥量/原子操作。`MAP_SHARED` 才跨进程可见。

## TCP 服务器骨架

```c
struct addrinfo hints = {
    .ai_family = AF_INET,
    .ai_socktype = SOCK_STREAM,
    .ai_flags = AI_PASSIVE,
};
struct addrinfo *res;
getaddrinfo(NULL, port, &hints, &res);

int lfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
int yes = 1;
setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
bind(lfd, res->ai_addr, res->ai_addrlen);
listen(lfd, 16);
freeaddrinfo(res);

for (;;) {
    int cfd = accept(lfd, NULL, NULL);
    if (cfd == -1) {
        if (errno == EINTR) continue;
        perror("accept");
        continue;
    }
    /* recv/send 循环，注意短读短写和 EOF=0 */
    close(cfd);
}
```

客户端用 `getaddrinfo` + `connect`。TCP 是字节流，消息边界要自己定义（长度前缀/换行）。

## 内存

```c
void *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
if (p == MAP_FAILED)
    perror("mmap");
munmap(p, len);
```

- `mmap` 失败返回 `MAP_FAILED`，不是 `NULL`。
- 文件映射的 offset 必须页对齐；文件被截断后访问尾部会 `SIGBUS`。
- 大块 `malloc` 通常直接 `mmap`，小块走 `brk`；不要依赖精确阈值。
- 分配可能失败，`malloc` 返回值必须检查。

## 权限位

```text
r = 4, w = 2, x = 1
0644 -> rw-r--r--
0755 -> rwxr-xr-x
4755 -> setuid
2755 -> setgid
1777 -> sticky（/tmp）
```

最终权限 = `mode & ~umask`。

## 常见 bug 清单

- 忘记检查 `read`/`write` 的短读短写和 `EINTR`。
- 管道端没关全，读者永远等不到 EOF。
- `fork` 后子进程调用 `exit`，重复刷新缓冲区。
- 父进程不 `wait`，留下僵尸。
- 信号处理器里调用 `printf`/`malloc`。
- `pause` 与标志检查之间存在竞态，应该用 `sigsuspend`。
- 多线程无锁自增，丢失更新。
- 条件变量用 `if` 而不是 `while`。
- `accept` 后忘记关闭连接 fd，长期运行泄漏。
- 网络代码假设一次 `recv` 收到完整消息。
- `mmap` 长度 0，或把 `MAP_FAILED` 当 `NULL`。
- 用 `strcpy` 处理网络/文件输入，缓冲区溢出。

## 排错顺序

1. 看返回值与 `errno`；
2. 用 `strace -f` 看真实系统调用；
3. 看 `/proc/<pid>/{status,maps,fd}`；
4. 用 ASan/UBSan/TSan 或 valgrind 定位内存/并发问题；
5. 再回 `man` 读 `RETURN VALUE`、`ERRORS`、`NOTES`。
