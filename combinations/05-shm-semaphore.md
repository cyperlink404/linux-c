# 05 · shm_open + ftruncate + mmap + sem_open

> [返回组合目录](README.md)

## 问题

两个无亲缘关系（或父子）进程要共享一大块数据：

- 用管道要复制，数据量大时开销高；
- 用消息队列只适合小消息；
- 共享内存零拷贝，但**没有同步**。

所以组合是：`shm_open` 创建对象 → `ftruncate` 定大小 → `mmap(MAP_SHARED)` 映射 → `sem_open` 同步。

## API 拼图

| API | 作用 |
|-----|------|
| `shm_open(name, O_CREAT|O_RDWR, 0600)` | 创建/打开共享内存对象 |
| `ftruncate(fd, size)` | 设置大小（新对象默认 0） |
| `mmap(..., MAP_SHARED, fd, 0)` | 映射到进程地址空间 |
| `close(fd)` | fd 用完可关，映射仍有效 |
| `sem_open` / `sem_wait` / `sem_post` | 进程间同步 |
| `munmap` / `shm_unlink` | 释放映射/删除名字 |
| `fcntl` | 可选：改 fd 标志、锁、`fchmod` 权限 |

## 代码骨架

仓库示例：[`examples/06-ipc/shm_demo.c`](../examples/06-ipc/shm_demo.c)。

```c
struct shared {
    int value;
    char text[64];
};

int fd = shm_open(name, O_CREAT | O_RDWR | O_EXCL, 0600);
ftruncate(fd, sizeof(struct shared));

struct shared *sh = mmap(NULL, sizeof *sh,
                         PROT_READ | PROT_WRITE,
                         MAP_SHARED, fd, 0);
close(fd);

sem_t *ready = sem_open(ready_name, O_CREAT | O_EXCL, 0600, 0);
sem_t *done  = sem_open(done_name,  O_CREAT | O_EXCL, 0600, 0);

pid_t pid = fork();

if (pid == 0) {
    sem_wait(ready);
    printf("%d %s\n", sh->value, sh->text);
    sem_post(done);
    _exit(0);
}

sh->value = 42;
strcpy(sh->text, "hello");
sem_post(ready);
sem_wait(done);

waitpid(pid, NULL, 0);
munmap(sh, sizeof *sh);
sem_close(ready);
sem_close(done);
sem_unlink(ready_name);
sem_unlink(done_name);
shm_unlink(name);
```

## 关键交互

### 1. 共享内存没有同步

`mmap(MAP_SHARED)` 只保证“同一块物理页映射到多个进程”，不保证：

- 一个进程写完另一个进程立刻看到（需要内存屏障/信号量）；
- 多个写者不会互相覆盖；
- 结构体里的指针在另一个进程有效。

必须用信号量/互斥量/原子操作保护。C 语言数据竞争是未定义行为。

### 2. 不要把指针放进共享结构

```c
struct shared {
    char *ptr;      /* 错误：另一个进程地址空间里无效 */
    char text[64];  /* 正确：内嵌数据 */
};
```

如果必须传变长数据，用“偏移量”而不是指针：

```c
struct shared {
    size_t offset;
    size_t length;
};
/* 基地址 + offset 才是当前进程可用的地址 */
```

### 3. 初始化竞态

如果两个进程同时创建共享内存/信号量，`O_EXCL` 可以保证只有一个创建者：

```c
shm_open(name, O_CREAT | O_RDWR | O_EXCL, 0600);
sem_open(name, O_CREAT | O_EXCL, 0600, 0);
```

创建者负责初始化；其他进程只打开。更好的做法是用一个“初始化完成”信号量或 `pthread_once` 风格的协议。

### 4. `ftruncate` 必须在 `mmap` 前

新 `shm_open` 对象大小为 0。必须先 `ftruncate(fd, size)`，否则 `mmap` 长度 0 会失败，或访问时 `SIGBUS`。

### 5. 命名对象会残留

- `shm_open` 名字在 `/dev/shm` 下，`shm_unlink` 删除名字；
- `sem_open` 名字也在 `/dev/shm` 下（`sem.` 前缀），`sem_unlink` 删除；
- 进程崩溃不会自动 unlink；下次 `O_EXCL` 会失败。

生产代码要么用唯一名字（PID/随机数），要么在启动时处理 `EEXIST`，要么用清理服务。

### 6. `sem_wait` 可能 EINTR

```c
while (sem_wait(sem) == -1) {
    if (errno != EINTR)
        die("sem_wait");
}
```

### 7. 父子进程 vs 无亲缘进程

- 父子进程可以 `mmap(MAP_SHARED|MAP_ANONYMOUS)`，不需要名字；
- 无亲缘进程需要 `shm_open` + 名字；
- `MAP_PRIVATE` 是写时复制，不是共享；
- `fork` 后 `MAP_SHARED` 映射仍然共享。

## 常见坑

| 现象 | 原因 |
|------|------|
| `mmap` 失败 | 忘记 `ftruncate`，长度为 0 |
| 对方看不到修改 | 用了 `MAP_PRIVATE` |
| 数据错乱 | 没用信号量/锁 |
| 段错误 | 共享结构里放了指针 |
| 重启后 `EEXIST` | 上次崩溃没 unlink |
| 权限不足 | `shm_open` mode/umask 或 `/dev/shm` 限制 |

## 小实验

```sh
./bin/06-ipc/shm_demo
ls -l /dev/shm | grep lcs
cat /proc/sys/kernel/shmmax
```

用 `strace -f -e trace=openat,ftruncate,mmap,munmap` 观察 `/dev/shm` 对象的创建/映射/删除。

## 练习

1. 用 `mmap(MAP_SHARED|MAP_ANONYMOUS)` 实现父子进程共享计数器，不用 `shm_open`。
2. 用两个信号量实现环形缓冲区，父进程生产、子进程消费。
3. 把共享结构改成“头部 + 偏移量 + 变长数据”，避免指针。
4. 用 `sem_timedwait` 给共享内存读取加超时。
5. 用 `fchmod`/`umask` 控制共享内存权限，验证其他用户无法打开。

---

下一篇：[06 · pidfd + epoll + waitpid](06-pidfd-epoll.md)
