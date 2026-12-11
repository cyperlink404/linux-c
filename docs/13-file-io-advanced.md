# 第 13 章 · 文件 I/O 深入：页缓存、零拷贝与 io_uring

> [← 上一章](12-syscall-internals.md) · [返回目录](../README.md) · [下一章：进程与调度 →](14-process-scheduler.md)

第 2 章讲过 `read/write` 的边界条件。这一章回答更底层的问题：数据写到哪里去了？什么时候真正落盘？为什么 `sendfile` 比“读进内存再写出去”快？`io_uring` 又解决了什么？

## 13.1 页缓存：文件 I/O 的中间层

Linux 的文件读写默认经过 **页缓存**（page cache）：

```text
read(fd, buf, n):
  用户缓冲区 <- 页缓存 <- 磁盘（按需）

write(fd, buf, n):
  用户缓冲区 -> 页缓存（标记 dirty） -> 回写线程 -> 磁盘
```

所以：

- `write` 成功通常只表示数据进入了页缓存，**不表示已经落盘**；
- 对同一文件的后续 `read` 直接命中页缓存，不需要磁盘 I/O；
- 内存不足时，干净页可以直接丢弃，脏页必须先回写；
- 多个进程读写同一文件会共享页缓存，这也是为什么 `mmap` 和 `read` 能混用。

查看页缓存和回写状态：

```sh
free -h
cat /proc/meminfo | grep -E 'Cached|Dirty|Writeback'
cat /proc/<pid>/io      # read_bytes/write_bytes 是实际块设备 I/O
```

### fsync 与 fdatasync

```c
fsync(fd);        /* 刷数据 + 元数据（大小、时间戳等） */
fdatasync(fd);    /* 只刷数据，元数据只在必要时刷 */
sync();           /* 刷整个系统，通常只用于关机/调试 */
```

典型持久化流程：

1. 写临时文件；
2. `fsync(tmp_fd)`；
3. `rename(tmp, final)`（原子替换）；
4. 如目录项也需要持久化，`fsync(dir_fd)`。

不要在每个 `write` 后都 `fsync`，那会把性能打到磁盘延迟级别。批量写、定期刷、或用 WAL 类设计。

`O_SYNC`/`O_DSYNC` 会让每次写都同步，代价很高；数据库通常自己控制刷盘节奏，而不是依赖 `O_SYNC`。

## 13.2 缓冲、mmap 与 O_DIRECT 的取舍

| 方式 | 数据路径 | 优点 | 缺点 |
|------|----------|------|------|
| `read/write` | 用户缓冲区 ↔ 页缓存 | 简单、通用、有缓存 | 多一次用户/内核拷贝 |
| `mmap` | 用户地址空间直接映射页缓存 | 随机访问方便，减少拷贝 | 缺页、SIGBUS、映射管理复杂 |
| `O_DIRECT` | 用户缓冲区 ↔ 设备（绕过页缓存） | 避免缓存污染，可控 I/O | 对齐要求严格，通常更慢，除非自有缓存 |
| `io_uring` | 用户提交队列 ↔ 内核 | 批量、异步、低开销 | 编程复杂，需要新内核/liburing |

### O_DIRECT 的硬性要求

- 缓冲区地址、文件偏移、读写长度通常都要按逻辑块大小（常见 512 或 4096 字节）对齐；
- 不同文件系统要求不同，`tmpfs` 往往不支持 `O_DIRECT`；
- 绕过页缓存意味着失去预读和缓存命中，顺序小 I/O 可能更慢；
- 数据库、虚拟化等自己管理缓存的程序才适合。

完整示例：[`examples/13-file-io/direct_io.c`](../examples/13-file-io/direct_io.c)。

```sh
./bin/13-file-io/direct_io /tmp/direct.bin
```

如果在当前文件系统上返回 `EINVAL`，说明该文件系统不支持 `O_DIRECT`，换到 ext4/xfs 的目录再试。

## 13.3 零拷贝：sendfile、splice、copy_file_range

普通“读文件再写 socket”的路径：

```text
磁盘 -> 页缓存 -> 用户缓冲区 -> socket 缓冲区 -> 网卡
```

`sendfile` 让内核直接在页缓存和 socket 之间搬运，省掉用户态缓冲区：

```c
ssize_t sendfile(int out_fd, int in_fd, off_t *offset, size_t count);
```

- `in_fd` 必须是支持 `mmap` 的文件（普通文件）；
- `out_fd` 在 Linux 上可以是 socket 或普通文件；
- 返回写入的字节数，可能小于 `count`；返回 0 表示 EOF；
- 出错返回 -1，可能 `EINTR`、`EAGAIN`、`EINVAL`。

示例：[`examples/13-file-io/sendfile_copy.c`](../examples/13-file-io/sendfile_copy.c)。

`splice` 用管道作为中间缓冲，在两个 fd 之间移动页：

```c
splice(fd_in, NULL, pipe_w, NULL, len, SPLICE_F_MOVE);
splice(pipe_r, NULL, fd_out, NULL, len, SPLICE_F_MOVE);
```

它适合把文件送到 socket，或者把管道数据送到文件；至少一端必须是管道。示例：[`examples/13-file-io/splice_copy.c`](../examples/13-file-io/splice_copy.c)。

`copy_file_range` 让内核在同一个文件系统内复制数据，甚至可能触发 reflink（写时复制）：

```c
ssize_t copy_file_range(int fd_in, off_t *off_in,
                        int fd_out, off_t *off_out,
                        size_t len, unsigned int flags);
```

注意：

- 跨文件系统可能返回 `EXDEV`；
- 不同内核版本对“同文件系统”和 reflink 的支持不同；
- 复制后仍需 `fsync` 才能保证持久化。

### 零拷贝不是万能

- 小文件、短连接：收益有限，甚至因为接口限制更慢；
- `sendfile` 不经过用户态，无法在发送前修改内容（除非 TLS 在 kernel/TLS 层做）；
- `splice` 的管道容量有限，循环和部分写要处理好；
- “零拷贝”通常指减少 CPU 拷贝，不表示没有内核缓冲或网卡 DMA。

## 13.4 io_uring：批量异步 I/O

传统异步 I/O（AIO）主要面向 `O_DIRECT`，接口和生态都有限。`io_uring` 用一对共享内存环形队列实现通用异步 I/O：

- **SQ**（submission queue）：用户填写请求；
- **CQ**（completion queue）：内核填写完成结果；
- 用户通过 `io_uring_enter` 提交并等待，也可以配合 `IORING_SETUP_SQPOLL` 由内核线程轮询；
- 支持 read/write、accept、connect、fsync、splice、timeout、poll 等大量操作；
- 可以注册缓冲区、文件、eventfd，减少重复开销。

最小使用通常通过 `liburing`：

```c
struct io_uring ring;
io_uring_queue_init(256, &ring, 0);

struct io_uring_sqe *sqe = io_uring_get_sqe(&ring);
io_uring_prep_read(sqe, fd, buf, len, offset);
io_uring_submit(&ring);

struct io_uring_cqe *cqe;
io_uring_wait_cqe(&ring, &cqe);
int res = cqe->res;
io_uring_cqe_seen(&ring, cqe);
```

`io_uring` 适合高 IOPS、低延迟、需要批量提交的场景（数据库、存储服务、代理）。普通 CLI 工具和低并发服务没必要引入它。它也不是“免费加速”：队列管理、内存屏障、错误处理和内核版本兼容都需要成本。

> 安全提示：`io_uring` 曾多次出现权限/沙箱相关问题。容器环境可能通过 seccomp 禁用 `io_uring_setup`。部署前确认目标环境允许。

## 13.5 顺序读写与随机读写

- 顺序大块 I/O：`read/write` + 合适缓冲区通常足够；`sendfile`/`splice` 适合转发。
- 随机小 I/O：页缓存命中时很快；未命中时考虑预读、批量、`mmap` 或 `io_uring`。
- 写多读少：注意 dirty page 回写压力，避免一次性写入超过内存。
- 大文件扫描：`posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL)` 可提示内核预读；`POSIX_FADV_DONTNEED` 可释放缓存。

```c
posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
```

## 13.6 本章示例

```sh
make
./bin/13-file-io/sendfile_copy README.md /tmp/sendfile.copy
cmp README.md /tmp/sendfile.copy && echo same

./bin/13-file-io/splice_copy README.md /tmp/splice.copy
cmp README.md /tmp/splice.copy && echo same

./bin/13-file-io/direct_io /tmp/direct.bin
```

用 `strace -e trace=sendfile,splice,read,write` 观察实际调用。

## 13.7 练习

1. 用 `sendfile` 实现一个简单的静态文件 HTTP 服务器，比较与 `read/write` 版本的 `strace -c`。
2. 用 `splice` 实现 `cat`，并处理输入/输出不是普通文件的情况。
3. 写一个 `O_DIRECT` 顺序写基准，测试不同块大小（4K/64K/1M）的吞吐。
4. 用 `copy_file_range` 复制大文件，检查是否触发 reflink（`filefrag -v` 或 `du`）。
5. 用 `posix_fadvise` 优化一个大文件扫描程序，比较运行时间和 `/proc/<pid>/io`。
6. 阅读 `io_uring` 的 man 手册，说明 SQ/CQ、`io_uring_enter` 和 `liburing` 的关系；不要求写代码。

---

下一章：`fork` 和 pthread 背后都调用了 `clone`，但共享哪些资源？进程组、会话、namespace、cgroup 又是怎么把“一个进程”变成“一个容器”的？
