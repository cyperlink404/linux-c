# 第 7 章 · 线程：共享地址空间的并发

> [← 上一章](06-ipc.md) · [返回目录](../README.md) · [下一章：文件系统 →](08-filesystem.md)

进程之间地址空间隔离，通信要经过内核；**线程** 共享同一份地址空间，创建更轻、通信更直接，但代价是：任何线程都能改任何全局变量。并发编程的难点几乎都来自这里。

## 7.1 进程与线程的对比

| 资源 | 进程 | 线程 |
|------|------|------|
| 地址空间（代码、数据、堆） | 独立 | 共享 |
| 栈、寄存器 | 独立 | 独立 |
| 文件描述符表 | 独立 | 共享（同一张表） |
| 当前工作目录、umask | 独立 | 共享 |
| `errno` | 独立 | 每线程独立 |
| 信号屏蔽字 | 独立 | 每线程独立 |
| 信号处理函数 | 独立 | 共享（进程级） |
| 创建开销 | 较大（COW 页表等） | 较小 |

因为共享 fd 表，一个线程 `close` 了 fd，其他线程也看不到它了。因为共享地址空间，一个线程的野指针可能踩坏另一个线程的数据。

Linux 内核其实不区分“进程”和“线程”：两者都是 task，通过 `clone` 时是否共享地址空间、fd 表等标志来区分。`pthread` 是用户态库对 `clone` 的封装。

## 7.2 创建与等待线程

```c
#include <pthread.h>

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg);
int pthread_join(pthread_t thread, void **retval);
```

编译和链接都要加 `-pthread`：

```sh
gcc -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -pthread thread.c -o thread
```

[`examples/07-threads/thread_basic.c`](../examples/07-threads/thread_basic.c)：

```c
static void *worker(void *arg)
{
    int id = (int)(intptr_t)arg;
    printf("thread %d: tid=%lu\n", id, (unsigned long)pthread_self());
    return (void *)(intptr_t)(id * 10);
}

pthread_t tids[4];
for (int i = 0; i < 4; i++)
    pthread_create(&tids[i], NULL, worker, (void *)(intptr_t)i);

for (int i = 0; i < 4; i++) {
    void *ret;
    pthread_join(tids[i], &ret);
    printf("joined, ret=%ld\n", (long)(intptr_t)ret);
}
```

要点：

- `pthread_create` 成功返回 0，失败返回错误码（**不是** 设置 `errno`），不能直接用 `perror`；
- 参数只能传一个 `void *`。传整数用 `intptr_t` 转换；传结构体用指针，并保证生命周期覆盖线程执行期间；
- 线程函数返回的 `void *` 可以被 `join` 拿到；
- 不 `join` 也不 `detach` 的线程结束后会残留资源（类似僵尸进程）；
- `pthread_detach` 后不能 `join`，线程结束时资源自动回收。

如果主线程先 `return`/`exit`，整个进程结束，所有线程一起死。主线程要 `join` 或 `pause` 等待。

## 7.3 数据竞争：counter++ 不是原子操作

看 [`examples/07-threads/mutex_counter.c`](../examples/07-threads/mutex_counter.c)：

```c
static long counter = 0;

static void *worker(void *arg)
{
    for (int i = 0; i < 1000000; i++) {
        if (use_mutex) pthread_mutex_lock(&lock);
        counter++;
        if (use_mutex) pthread_mutex_unlock(&lock);
    }
    return NULL;
}
```

`counter++` 在机器层面大致是：

```text
读取 counter 到寄存器
寄存器加 1
写回 counter
```

两个线程可能同时读到 100，都加 1 写回 101，于是两次自增只增加 1。这叫 **丢失更新**。更糟的是，C 标准把无同步的并发读写定义为 **未定义行为**，优化器可以做出你意想不到的事。

```sh
./bin/07-threads/mutex_counter          # 4 个线程各 100 万次，结果 4000000
./bin/07-threads/mutex_counter --race   # 不加锁，通常小于 4000000
```

修复方式：

- 互斥锁保护临界区；
- C11 原子类型 `atomic_long` + `atomic_fetch_add`；
- 避免共享可变状态（每线程局部计数，最后汇总），通常扩展性最好。

## 7.4 互斥锁

```c
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

pthread_mutex_lock(&lock);
/* 临界区：同一时刻只有一个线程能进来 */
pthread_mutex_unlock(&lock);
```

规则：

- 加锁后所有返回路径都要解锁，否则死锁。复杂代码用 `pthread_cleanup_push` 或把临界区缩小；
- 锁的粒度要合适：太大串行化，太小保护不全；
- **固定锁顺序**，防止 ABBA 死锁；
- 默认互斥锁不可重入，同一线程重复加锁会死锁（可用 `PTHREAD_MUTEX_RECURSIVE`，但通常说明设计有问题）；
- `pthread_mutex_trylock` 不阻塞，可用于避免死锁或降级处理。

死锁四条件：互斥、持有并等待、不可抢占、循环等待。工程上最有效的做法是统一锁顺序、尽量不嵌套锁、用带超时的锁排查。

## 7.5 条件变量：等待“某个条件成立”

互斥锁解决“互斥”，条件变量解决“等待”：

```c
pthread_cond_t cond = PTHREAD_COND_INITIALIZER;

pthread_mutex_lock(&m);
while (!condition)                 /* 必须是 while，不是 if */
    pthread_cond_wait(&cond, &m);  /* 原子地释放 m 并睡眠 */
/* 条件成立，且重新持有 m */
pthread_mutex_unlock(&m);
```

为什么是 `while`？

- 条件变量可能 **虚假唤醒**（spurious wakeup）；
- `pthread_cond_signal` 唤醒的线程不一定能立刻拿到锁，等拿到锁时条件可能又被别人改掉；
- 多个消费者时，一次 signal 只唤醒一个，被唤醒者可能发现队列又空了。

`pthread_cond_wait` 的三件事是原子的：释放互斥锁、进入等待、被唤醒后重新加锁。所以“检查条件”和“进入等待”之间不会丢信号。

唤醒：

- `pthread_cond_signal`：唤醒至少一个等待者；
- `pthread_cond_broadcast`：唤醒全部。状态变化影响所有等待者（如“关闭”）时用 broadcast。

## 7.6 有界缓冲区：生产者/消费者

完整代码：[`examples/07-threads/condvar_queue.c`](../examples/07-threads/condvar_queue.c)。

```c
#define CAP 8

static int queue[CAP];
static int head, tail, count;
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER;
static pthread_cond_t not_full  = PTHREAD_COND_INITIALIZER;

static void push(int v)
{
    pthread_mutex_lock(&m);
    while (count == CAP)
        pthread_cond_wait(&not_full, &m);

    queue[tail] = v;
    tail = (tail + 1) % CAP;
    count++;

    pthread_cond_signal(&not_empty);
    pthread_mutex_unlock(&m);
}

static int pop(void)
{
    pthread_mutex_lock(&m);
    while (count == 0)
        pthread_cond_wait(&not_empty, &m);

    int v = queue[head];
    head = (head + 1) % CAP;
    count--;

    pthread_cond_signal(&not_full);
    pthread_mutex_unlock(&m);
    return v;
}
```

两个生产者各生产 20 个，一个消费者消费 40 个。运行：

```sh
./bin/07-threads/condvar_queue
```

输出会显示消费总数和校验和。注意消费者可能先于生产者启动，`count == 0` 时正确阻塞，不会忙等。

## 7.7 其他同步原语

| 原语 | 用途 |
|------|------|
| `pthread_rwlock_t` | 读多写少：多个读者并行，写者独占 |
| `pthread_spinlock_t` | 极短临界区、忙等；用户态自旋，别在单核上长时间持有 |
| `pthread_barrier_t` | 多个线程互相等待，全部到齐后继续 |
| `pthread_once_t` | 保证初始化代码只执行一次 |
| `_Thread_local` / `__thread` | 线程局部存储，每线程独立副本 |
| `sem_t` | 计数信号量，线程间可用 `sem_init(&s, 0, n)` |
| C11 `<stdatomic.h>` | 无锁编程、原子计数、内存序 |

经验法则：先用互斥锁 + 条件变量把逻辑写对，确有性能瓶颈再考虑无锁。无锁数据结构的内存序（acquire/release/seq_cst）非常容易写错。

## 7.8 线程安全与可重入

不是所有 libc 函数都线程安全：

| 非线程安全 | 线程安全替代 |
|------------|--------------|
| `strtok` | `strtok_r` |
| `strerror` | `strerror_r` / `strerror_l` |
| `localtime` | `localtime_r` |
| `gmtime` | `gmtime_r` |
| `asctime` | `asctime_r` |
| `rand` | `rand_r` / `random_r`，或自己实现 |

`malloc`/`free` 是线程安全的（内部加锁），但性能可能成为瓶颈；多线程频繁分配可考虑 arena 或对象池。

**可重入** 比线程安全更强：函数不依赖任何全局/静态状态，可被同一线程在信号处理器中再次调用。POSIX 的 async-signal-safe 列表就是可重入性的实用子集。

## 7.9 多线程与信号

信号是进程级概念，但递送目标是某个线程：

- 进程收到的信号会递送给 **任意一个没有阻塞它** 的线程；
- 每个线程有独立的信号屏蔽字（从创建者继承）；
- 信号处理函数是进程共享的。

常见模式：主线程在创建线程前阻塞所有信号，创建工作线程，然后主线程用 `sigwait` 专门处理信号；或者用 `signalfd` 把信号变成 fd 事件。这样避免信号打断任意业务线程。

```c
/* 所有线程都阻塞 SIGINT 后，主线程： */
int sig;
sigwait(&set, &sig);   /* 同步地“接收”信号，不用处理器 */
```

## 7.10 本章示例

```sh
make
./bin/07-threads/thread_basic
./bin/07-threads/mutex_counter
./bin/07-threads/mutex_counter --race
./bin/07-threads/condvar_queue
```

用 `time` 比较加锁与不加锁的耗时，用 `perf stat` 看上下文切换（如果安装了 perf）。

## 7.11 练习

1. 给 `mutex_counter` 增加第三种模式：每个线程用局部变量计数，最后在 `join` 后汇总。比较三种方式的正确性和性能。
2. 把 `condvar_queue` 的容量改成 1，用两个消费者、两个生产者运行，观察 `signal` 与 `broadcast` 的差别。什么情况下必须 broadcast？
3. 实现一个线程安全的哈希表，支持并发读和写（提示：`pthread_rwlock_t` 或分段锁）。
4. 用 `pthread_once` 实现惰性初始化的全局配置，并用 `-fsanitize=thread` 检查数据竞争。
5. 写一个程序：主线程阻塞 `SIGINT`，创建 4 个工作线程，然后主线程 `sigwait` 等待 `SIGINT`，收到后设置退出标志并 `join` 所有线程。
6. 解释：为什么 `fork` 后子进程里只有一个线程？多线程程序 `fork` 有哪些风险？（提示：`pthread_atfork`、锁状态。）

---

想继续深入线程与调度、`clone`、namespace 和 cgroup，见[第 14 章](14-process-scheduler.md)。

下一章：文件在磁盘上到底长什么样？`ls -l` 的权限字符串怎么来的？如何监控目录变化？
