# 04 · fcntl 锁 + fsync + rename + mmap

> [返回组合目录](README.md)

## 问题

多个进程要安全地更新同一个文件：

- 不能两个进程同时写，否则内容交错；
- 不能写到一半崩溃，留下半个文件；
- 不能只 `write` 不 `fsync`，断电后数据可能丢；
- `rename` 要原子，目录项也要持久化；
- 如果同时用 `mmap`，锁和映射的语义还不一样。

这是一套“锁 + 临时文件 + fsync + rename + 目录 fsync”的组合。

## API 拼图

| API | 作用 |
|-----|------|
| `open` + `O_CREAT` | 打开/创建锁文件或临时文件 |
| `fcntl(F_SETLK/F_SETLKW)` | POSIX 记录锁（或 `F_OFD_*`） |
| `write` | 写临时文件 |
| `fsync` / `fdatasync` | 把数据和元数据刷到磁盘 |
| `rename` | 原子替换目标 |
| `open(dir)` + `fsync` | 持久化目录项 |
| `mmap` / `msync` | 内存映射文件（可选） |

## 代码骨架：多进程串行写

锁文件示例：[`examples/17-fcntl/lock_file.c`](../examples/17-fcntl/lock_file.c)。

```c
struct flock lock = {
    .l_type = F_WRLCK,
    .l_whence = SEEK_SET,
    .l_start = 0,
    .l_len = 0,          /* 整个文件 */
};

int fd = open(lock_path, O_RDWR | O_CREAT, 0644);

if (fcntl(fd, F_SETLK, &lock) == -1) {
    if (errno == EACCES || errno == EAGAIN)
        /* 另一个进程持锁 */
}
```

## 代码骨架：原子更新文件

```c
/* 1. 写临时文件 */
int tmp = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
write_all(tmp, data, len);
fsync(tmp);
close(tmp);

/* 2. 原子替换 */
rename(tmp_path, final_path);

/* 3. 持久化目录项 */
int dirfd = open(dirname, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
fsync(dirfd);
close(dirfd);
```

如果还有锁文件，整个流程应包在锁内：

```c
lock_file(lock_fd);          /* F_SETLKW 或 OFD 锁 */
write_temp_and_rename();
unlock_file(lock_fd);
```

## 关键交互

### 1. POSIX 锁是“进程 + inode”，关闭任意 fd 就全释放

`fcntl` 的 `F_SETLK` 锁：

- 按进程持有；
- 同一进程内多个线程不冲突；
- 关闭该文件的任意 fd，会释放该进程在该文件上的所有 POSIX 锁；
- `fork` 不继承；
- `exec` 保留。

所以不要把锁 fd 和普通读写 fd 混在一起随便 `close`。更现代的选择是 **OFD 锁**：

```c
fcntl(fd, F_OFD_SETLK, &lock);
```

OFD 锁关联到打开文件描述：

- `fork` 后子进程继承锁；
- 同一进程的两次 `open` 之间也会冲突；
- 最后一个引用该描述的 fd 关闭才释放。

多线程/多进程混合场景优先 OFD 锁。

### 2. 锁是咨询锁

内核只记录锁，不阻止不配合的进程 `read/write`。所有参与者都必须先拿锁。`mmap` 写入也不受 `fcntl` 锁保护。

### 3. `fsync` 顺序不能反

原子更新的正确顺序：

1. 写临时文件；
2. `fsync(tmp_fd)`：保证数据持久化；
3. `rename(tmp, final)`：原子替换；
4. `fsync(dir_fd)`：保证目录项持久化。

如果先 rename 再 fsync 临时文件，崩溃后可能看到“新名字指向空/半截文件”。如果只 fsync 文件不 fsync 目录，崩溃后 rename 可能丢失。

### 4. `rename` 只在同一文件系统内原子

`rename("/tmp/a", "/home/b")` 跨文件系统会 `EXDEV`。临时文件必须放在目标文件所在目录，至少同一文件系统。

### 5. `mmap` 与锁/fsync 的关系

- `mmap(MAP_SHARED)` 写入会修改页缓存，`msync(MS_SYNC)` 才保证落盘；
- `mmap` 不经过 `write`，所以 `fcntl` 锁不会自动保护它；
- 文件被 `truncate` 后继续访问映射尾部会 `SIGBUS`；
- `mmap` 的修改对其他进程可见，但同步时机由内核回写/`msync` 决定。

如果多个进程通过 `mmap` 共享数据，需要另外的信号量/互斥量；文件锁不是共享内存的同步原语。

### 6. `O_DIRECT` 与普通写不能混用

`O_DIRECT` 绕过页缓存，对齐要求严格。它和 `mmap`、`fcntl` 锁、普通 `write` 混用时行为更复杂；数据库/存储程序通常自己管理缓存，而不是随便混用。

## 常见坑

| 现象 | 原因 |
|------|------|
| 锁莫名释放 | 关闭了同一文件的另一个 fd（POSIX 锁） |
| 两个进程都拿到锁 | 用了不同的锁类型（POSIX vs OFD vs flock） |
| 崩溃后文件半截 | 没有临时文件 + rename |
| rename 后内容丢失 | 没 fsync 临时文件 |
| 重启后文件消失/旧内容 | 没 fsync 目录 |
| mmap 访问崩溃 | 文件被截断，SIGBUS |
| 锁住文件仍被改 | 锁是咨询锁，对方没遵守 |

## 小实验

```sh
./bin/17-fcntl/lock_file /tmp/demo.lock 5
./bin/17-fcntl/lock_file /tmp/demo.lock 1    # 冲突
cat /proc/locks | grep demo

strace -e trace=openat,write,fsync,rename,fcntl ./your-updater
```

## 练习

1. 实现 `atomic_write(path, data, len)`：临时文件 + fsync + rename + 目录 fsync。
2. 用 OFD 锁改写 `lock_file.c`，验证 fork 后子进程继承锁。
3. 验证“关闭任意 fd 释放 POSIX 锁”：打开同一文件两次，加锁后关闭其中一个。
4. 用 `mmap` 写文件，比较 `msync` 与 `fsync` 的效果。
5. 设计一个多进程日志写入：`O_APPEND` + 锁 + 定期 fsync，说明为什么不能只靠 `O_APPEND`。

---

下一篇：[05 · shm_open + ftruncate + mmap + sem_open](05-shm-semaphore.md)
