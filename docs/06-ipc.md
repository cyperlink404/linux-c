# 第 6 章 · 进程间通信：共享内存、信号量与消息队列

> [← 上一章](05-pipes.md) · [返回目录](../README.md) · [下一章：线程 →](07-threads.md)

管道适合“字节流”，但有时你需要：

- 让多个进程直接读写同一块大内存（共享内存）；
- 限制同时访问临界区的进程数（信号量）；
- 发送有边界、带优先级的小消息（消息队列）。

这一章使用 **POSIX IPC**：`shm_open`、`sem_open`、`mq_open`。它们比老式 System V IPC 更符合文件描述符习惯，也更容易和 `poll`/`epoll` 集成。

## 6.1 IPC 手段全景

| 手段 | 方向 | 边界 | 适合 |
|------|------|------|------|
| 匿名管道 | 单向 | 字节流 | 亲缘进程、shell 管道 |
| FIFO | 单向 | 字节流 | 无亲缘关系、简单流式通信 |
| 共享内存 | 双向 | 无（自己定义） | 大块数据、低延迟 |
| 信号量 | 同步 | — | 保护共享资源、计数 |
| 消息队列 | 双向 | 保留消息边界 | 小消息、优先级 |
| UNIX socket | 双向 | 字节流/数据报 | 本机通用 IPC，可传 fd |
| 信号 | 异步通知 | 只有编号/少量信息 | 事件通知，不传数据 |

**共享内存本身不提供同步**。两个进程同时改同一块内存，就是数据竞争。所以共享内存通常要和信号量、互斥量或原子操作配合。

## 6.2 POSIX 共享内存

### 生命周期

```c
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>

int shm_open(const char *name, int oflag, mode_t mode);
int shm_unlink(const char *name);
```

1. `shm_open("/name", O_CREAT | O_RDWR, 0600)`：创建/打开一个共享内存对象，返回 fd；
2. `ftruncate(fd, size)`：设置大小（新对象初始为 0）；
3. `mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)`：映射到进程地址空间；
4. `close(fd)`：fd 用完可关，映射仍然有效；
5. `munmap(addr, size)`：解除映射；
6. `shm_unlink("/name")`：删除名字。已有映射继续有效，直到全部解除。

在 Linux 上，共享内存对象表现为 `/dev/shm/name` 文件。如果程序崩溃前没 `shm_unlink`，对象会留在那里，占内存，下次 `O_CREAT | O_EXCL` 会失败。用 `ls -l /dev/shm` 清理。

`shm_open` 的名字规则：以 `/` 开头，后面不能再有 `/`，总长度有限（NAME_MAX）。权限受 `umask` 影响。

### 映射一个结构体

完整示例：[`examples/06-ipc/shm_demo.c`](../examples/06-ipc/shm_demo.c)。

```c
struct shared {
    int value;
    char text[64];
};

int fd = shm_open(name, O_CREAT | O_RDWR | O_EXCL, 0600);
ftruncate(fd, sizeof(struct shared));

struct shared *sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fd, 0);
close(fd);
```

`mmap` 失败返回 `MAP_FAILED`（不是 `NULL`），必须单独判断。

`MAP_SHARED` 的修改对映射同一对象的其他进程可见；`MAP_PRIVATE` 则是写时复制，修改只对自己可见。共享内存必须用 `MAP_SHARED`。

## 6.3 信号量：同步共享内存

POSIX 信号量是一个内核维护的计数器：

```c
#include <semaphore.h>

sem_t *sem_open(const char *name, int oflag, mode_t mode, unsigned int value);
int sem_wait(sem_t *sem);    /* P：减 1，为 0 时阻塞 */
int sem_trywait(sem_t *sem);
int sem_post(sem_t *sem);    /* V：加 1，唤醒等待者 */
int sem_close(sem_t *sem);
int sem_unlink(const char *name);
```

它和互斥锁的区别：

- 互斥锁有“所有者”，只能由加锁线程解锁；
- 信号量没有所有者，任何进程都能 `sem_post`；
- 信号量可用于进程间（命名信号量），互斥锁默认只用于线程间。

命名信号量用 `sem_open("/name", O_CREAT, 0600, value)` 创建，`sem_unlink` 删除名字。示例中父进程写入共享内存后 `sem_post(ready)`，子进程 `sem_wait(ready)` 后读取，再用 `done` 信号量通知父进程可以清理。

```c
/* 父进程 */
strcpy(sh->text, "hello from parent");
sh->value = 42;
sem_post(ready);
sem_wait(done);      /* 等子进程读完 */

/* 子进程 */
sem_wait(ready);     /* 等数据就绪 */
printf("value=%d text=%s\n", sh->value, sh->text);
sem_post(done);
```

注意：

- `sem_wait` 可能被信号打断返回 `-1`/`EINTR`，要循环重试；
- 信号量计数错误（多 post、少 wait）会导致永久阻塞或竞态，调试很痛苦；
- 进程崩溃时不会自动释放信号量，健壮系统需要超时、看门狗或 `sem_timedwait`；
- 线程间使用未命名信号量 `sem_init(&sem, 0, value)` 更轻量。

## 6.4 POSIX 消息队列

消息队列保留消息边界，并支持优先级（数值越大越先被取）。

```c
#include <mqueue.h>

mqd_t mq_open(const char *name, int oflag, mode_t mode, struct mq_attr *attr);
int mq_send(mqd_t mqd, const char *msg, size_t len, unsigned int prio);
ssize_t mq_receive(mqd_t mqd, char *msg, size_t len, unsigned int *prio);
int mq_close(mqd_t mqd);
int mq_unlink(const char *name);
```

完整示例：[`examples/06-ipc/mq_demo.c`](../examples/06-ipc/mq_demo.c)。

```c
struct mq_attr attr = {
    .mq_maxmsg = 10,        /* 队列最多 10 条 */
    .mq_msgsize = 256,      /* 每条最多 256 字节 */
};

mqd_t q = mq_open(name, O_CREAT | O_RDWR | O_EXCL, 0600, &attr);
mq_send(q, "hello", 5, 1);
char buf[256];
unsigned int prio;
ssize_t n = mq_receive(q, buf, sizeof buf, &prio);
```

行为要点：

- `mq_receive` 的缓冲区必须至少 `mq_msgsize` 大，否则 `EMSGSIZE`；
- 队列空时 `mq_receive` 阻塞（除非 `O_NONBLOCK`），满时 `mq_send` 阻塞；
- 优先级高的消息先出队，同优先级 FIFO；
- `mq_open` 的 `name` 同样以 `/` 开头；
- 队列对象在 Linux 上挂载于 `/dev/mqueue`（如果 mqueue 文件系统已挂载），可用 `cat /proc/sys/fs/mqueue/*` 查看系统限制；
- 可以用 `mq_notify` 注册“队列有新消息”的信号通知，或通过 `mqd_t` 做 `poll`/`select`（Linux 支持）。

消息队列适合控制消息、任务分发；大块数据不要塞进队列，用共享内存 + 队列传“指针/偏移”。

## 6.5 System V IPC 简介

老代码里常见另一套 API：

| POSIX | System V |
|-------|----------|
| `shm_open` + `mmap` | `shmget` + `shmat` |
| `sem_open` | `semget` + `semop` |
| `mq_open` | `msgget` + `msgsnd/msgrcv` |

System V 对象用 `IPC_PRIVATE` 或 `ftok` 生成的 key 标识，没有文件系统名字，生命周期由 `IPC_RMID` 控制，权限和清理都比较别扭。新项目优先用 POSIX API 或 UNIX socket。维护老系统时再查 `man 2 shmget`、`man 2 semop`、`man 2 msgget`。

## 6.6 怎么选

- 两个亲缘进程传字节流：**pipe**；
- 本机任意进程、双向、还要传 fd：**UNIX domain socket**（`socketpair` 或路径 socket）；
- 大块数据、高频读写：**共享内存 + 信号量**；
- 小消息、需要边界/优先级：**POSIX 消息队列**；
- 只是通知“有事件”：**信号**、eventfd、pipe；
- 跨机器：**TCP/UDP socket**（第 9 章）。

## 6.7 本章示例

```sh
make
./bin/06-ipc/shm_demo
./bin/06-ipc/mq_demo

ls -l /dev/shm | grep lcs || true
ls -l /dev/mqueue 2>/dev/null | grep lcs || true
```

两个示例都使用带 PID 的唯一名字，正常退出时会清理。如果在 `fork` 后强制 `kill -9`，名字可能残留，需要手动 `rm /dev/shm/...` 或等待系统重启。

## 6.8 练习

1. 用共享内存 + 两个命名信号量实现一个跨进程的 **环形缓冲区**，父进程生产、子进程消费，缓冲区满/空时正确阻塞。
2. 把 `mq_demo` 改成请求/响应：父进程发请求消息，子进程处理后发到另一个队列，父进程按 `correlation id` 匹配响应。
3. 用 `sem_timedwait` 给 `shm_demo` 加超时：子进程若 2 秒内没等到数据就报错退出。
4. 用 `shm_open` 创建一个 1 GiB 的共享内存对象，`ls -l /dev/shm` 和 `df -h /dev/shm` 观察它的大小；`mmap` 后只写第一页，看看实际内存占用（提示：稀疏文件、按需分页）。
5. 对比：用 `socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv)` 在父子间传结构体，和消息队列相比有什么优缺点？

---

下一章：进程太重？线程共享地址空间，但共享也意味着数据竞争。互斥锁、条件变量、生产者/消费者，一次讲清。
