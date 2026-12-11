# 案例 03 · SQLite：页缓存、journal、WAL 与文件锁

> [返回案例目录](README.md)

版本：SQLite **3.55.0**（commit `65ceee7c`）。源码：<https://github.com/sqlite/sqlite>。

SQLite 是学习“文件 I/O + 页缓存 + 崩溃一致性 + 文件锁”的绝佳项目：它把数据库的复杂度压缩在一个进程内的 C 库里，没有网络、没有独立服务进程，所有系统调用都能看清楚。

## 1. 先看整体架构

```text
SQL API / VDBE
      |
   B-tree
      |
   Pager  <---- page cache (pcache)
      |
   VFS (unix VFS)  <---- POSIX read/write/fsync/fcntl/mmap
      |
   database file / journal file / WAL file
```

- **B-tree** 负责索引和表结构；
- **Pager** 负责页的读写、事务、回滚、WAL；
- **PCache** 负责内存中的页缓存和脏页管理；
- **VFS** 抽象操作系统文件操作，Linux 上是 `unix VFS`；
- **Journal/WAL** 负责崩溃恢复。

关键源码：

- `src/pager.c:6325` `sqlite3PagerWrite()`
- `src/pager.c:4512` `pager_write_pagelist()`
- `src/pager.c:6556` `sqlite3PagerCommitPhaseOne()`
- `src/pcache.c:403` `sqlite3PcacheFetch()`
- `src/os_unix.c:1868` `unixLock()`
- `src/os_unix.c:3646` `unixWrite()`
- `src/os_unix.c:3914` `unixSync()`
- `src/wal.c:4157` `walFrames()`
- `src/wal.c:2287` `walCheckpoint()`

## 2. 写事务：先 journal，再改数据库

SQLite 修改一个页之前，必须保证“如果崩溃，能回滚”。`sqlite3PagerWrite()` 是写路径的入口：

```c
int sqlite3PagerWrite(PgHdr *pPg){
  Pager *pPager = pPg->pPager;

  if ((pPg->flags & PGHDR_WRITEABLE) != 0
      && pPager->dbSize >= pPg->pgno) {
      if (pPager->nSavepoint)
          return subjournalPageIfRequired(pPg);
      return SQLITE_OK;
  }

  if (pPager->sectorSize > (u32)pPager->pageSize)
      return pagerWriteLargeSector(pPg);

  return pager_write(pPg);
}
```

`pager_write()` 的关键动作：

1. 确保页已从磁盘读入；
2. 如果是第一次修改，把原始页写入 journal（或 WAL）；
3. 标记 `PGHDR_DIRTY`/`PGHDR_WRITEABLE`；
4. 加入脏页链表。

这样即使事务中途崩溃，重启时可以用 journal 把数据库恢复到事务前状态。

### 提交：先同步 journal，再写数据库

`sqlite3PagerCommitPhaseOne()` 的顺序非常关键：

```c
rc = syncJournal(pPager, 0);       /* 1. journal 落盘 */
if (rc != SQLITE_OK) goto commit_phase_one_exit;

pList = sqlite3PcacheDirtyList(pPager->pPCache);
rc = pager_write_pagelist(pPager, pList);  /* 2. 脏页写数据库 */
if (rc != SQLITE_OK) goto commit_phase_one_exit;

/* 3. 同步数据库文件 */
rc = sqlite3OsSync(pPager->fd, pPager->syncFlags);
```

顺序不能反：

- 先 journal：保证回滚信息已经持久化；
- 再写数据库：此时即使崩溃，也能用 journal 回滚；
- 最后 sync 数据库：确保提交数据落盘。

这就是“write-ahead”思想：**先把恢复所需的信息写下去，再写正式数据**。

`unixWrite()` 还展示了短写处理：

```c
while ((wrote = seekAndWrite(pFile, offset, pBuf, amt)) < amt && wrote > 0) {
    amt -= wrote;
    offset += wrote;
    pBuf = &((char *)pBuf)[wrote];
}
```

普通文件通常一次写完，但 SQLite 仍然循环处理 `EINTR`/短写/磁盘错误。这正是教程第 2 章强调的“不要假设一次 write 写完”。

## 3. POSIX 锁：在字节范围上做状态机

SQLite 不用 `flock`，而是用 `fcntl` 的 **POSIX record lock**，在数据库文件的特殊字节偏移上加锁：

- pending byte；
- reserved byte；
- shared byte range（510 字节）。

`unixLock()` 的注释写得很清楚：

- SHARED：先读锁 pending byte，再读锁 shared range，然后释放 pending；
- RESERVED：在 reserved byte 上加写锁；
- EXCLUSIVE：写锁整个 shared range；
- PENDING：在 pending byte 上加写锁，阻止新读者，但允许现有读者完成。

为什么不用一个简单的全局锁？

- 多个读者可以同时持有 SHARED；
- 写者先拿 RESERVED，仍允许读者继续读，直到提交前才升级 EXCLUSIVE；
- PENDING 是“停止新读者”的过渡状态，避免写者饿死。

这就是数据库锁状态机。它依赖 POSIX 锁的语义：

- 锁按进程持有；
- 关闭该文件的任意 fd 会释放该进程的所有 POSIX 锁；
- `fork` 不继承锁；
- 咨询锁，其他进程不配合就无效。

教程第 17 章专门讲了这些坑。SQLite 的 VFS 用 `unixInodeInfo` 在进程内复用/合并锁，避免同一个进程内多个 fd 互相释放锁；这也是为什么它需要一套复杂的 inode 共享结构。

## 4. 页缓存：LRU + 脏页 + spill

`sqlite3PcacheFetch()`：

```c
pRes = sqlite3GlobalConfig.pcache2.xFetch(pCache->pCache, pgno, eCreate);
```

`eCreate` 的含义：

- 0：页不存在就不分配；
- 1：如果便宜就分配；
- 2：即使困难也分配（必要时 spill 脏页）。

缓存满时，`sqlite3PcacheFetchStress()` 会找可回收的页：

- 优先找没有 `PGHDR_NEED_SYNC` 的脏页（不需要先同步 journal）；
- 其次找任何未被引用的脏页；
- 写回/回收后重试。

这对应教程第 10 章“malloc/页缓存”和第 13 章“页缓存/回写”：数据库不是直接每次 `read/write`，而是维护一个页缓存，把随机 I/O 变成内存访问，把写合并成批量提交。

## 5. WAL：读写分离与 checkpoint

WAL 模式不再把原始页写回 journal，而是把新页追加到 `-wal` 文件：

```text
WAL header | frame 1 | frame 2 | ... | frame N
```

每帧包含：

- 页号；
- 页数据；
- salt/checksum；
- commit 标记。

`walFrames()` 负责追加帧：

```c
iFrame = pWal->hdr.mxFrame;
if (iFrame == 0) {
    /* 写 WAL header，计算 checksum */
}
/* 逐页写 frame，更新 checksum、mxFrame */
```

读者不直接读数据库文件，而是先查 WAL 索引，找到最新版本的页。这样：

- 写者追加 WAL，不阻塞读者；
- 读者看到一致快照；
- 多个事务可以并发读。

代价是 WAL 会增长，需要 **checkpoint** 把 WAL 里的页合并回数据库：

```c
mxSafeFrame = pWal->hdr.mxFrame;
for (i = 1; i < WAL_NREADER; i++) {
    u32 y = AtomicLoad(pInfo->aReadMark + i);
    if (mxSafeFrame > y) {
        mxSafeFrame = y;   /* 不能覆盖读者还在用的帧 */
    }
}
/* 把 <= mxSafeFrame 的帧写回数据库 */
```

`walCheckpoint()` 的难点：

- 不能覆盖活跃读者还需要读的帧；
- 需要和写者协调；
- checkpoint 可能被 busy handler 延迟；
- 崩溃后要能从 WAL 恢复。

## 6. fsync 与目录同步

`unixSync()` 调用 `full_fsync()`：

```c
rc = full_fsync(pFile->h, isFullsync, isDataOnly);
```

如果设置了 `UNIXFILE_DIRSYNC`，还会 `fsync` 目录：

```c
rc = osOpenDirectory(pFile->zPath, &dirfd);
full_fsync(dirfd, 0, 0);
```

为什么目录也要 sync？因为“文件创建/rename”这种元数据操作，只有目录项落盘后才算持久化。教程第 13 章的持久化流程也提到：

1. 写临时文件；
2. `fsync(tmp_fd)`；
3. `rename`；
4. `fsync(dir_fd)`。

SQLite 在 journal 创建/删除、WAL 文件创建等路径上都考虑了这些顺序。很多“数据库丢了最后一条事务”的事故，根因就是漏了某一步 fsync。

## 7. 设计取舍

| 选择 | 好处 | 代价 |
|------|------|------|
| 页缓存 + 脏页批量写 | 减少随机 I/O、合并写 | 内存占用、缓存淘汰复杂 |
| rollback journal | 实现简单、兼容性好 | 提交时写两份数据，写放大 |
| WAL | 读写并发、顺序写 | WAL 增长、checkpoint 复杂 |
| POSIX 字节范围锁 | 多读者/单写者、跨进程 | 语义坑多，NFS 上不可靠 |
| fsync 顺序 | 崩溃一致性 | 每次提交有磁盘延迟 |
| 可插拔 VFS | 跨平台/自定义存储 | VFS 实现必须满足锁/同步契约 |

## 8. 自己验证

```sh
git clone --branch version-3.55.0 --depth 1 https://github.com/sqlite/sqlite.git
cd sqlite
./configure && make -j$(nproc)
./sqlite3 /tmp/test.db

sqlite> PRAGMA journal_mode=WAL;
sqlite> CREATE TABLE t(x);
sqlite> INSERT INTO t VALUES (1);
sqlite> PRAGMA wal_checkpoint(FULL);
```

观察：

```sh
strace -f -e trace=openat,read,write,fsync,fdatasync,fcntl ./sqlite3 /tmp/test.db
ls -l /tmp/test.db*
cat /proc/locks | grep test.db
```

用 `PRAGMA synchronous=OFF/NORMAL/FULL` 比较写入延迟和崩溃风险。

## 9. 练习

1. 跟踪一条 `INSERT`：从 `sqlite3PagerWrite` 到 `syncJournal`、`pager_write_pagelist`，列出 fsync 顺序。
2. 把 `journal_mode` 在 DELETE/WAL 之间切换，比较 `strace` 中的写放大。
3. 用两个 sqlite3 进程同时写同一数据库，观察 `SQLITE_BUSY` 和 `busy_timeout`。
4. 用 `/proc/locks` 找到 SQLite 的 POSIX 锁，解释 pending/reserved/shared 字节范围。
5. 写一个程序打开数据库文件后 `fork`，验证 POSIX 锁不会被继承，以及关闭任意 fd 释放锁的坑。
6. 用 `PRAGMA page_size` 改页大小，测量顺序/随机读写性能。
7. 解释 WAL 的 `mxSafeFrame` 如何保护活跃读者，以及 checkpoint 为什么可能被延迟。

---

## 三个案例放在一起看

| 维度 | nginx | Redis | SQLite |
|------|-------|-------|--------|
| 并发模型 | 多进程 + 每进程 epoll | 单主线程 reactor + 可选 I/O 线程 | 进程内库，调用者决定线程 |
| 核心 I/O | 非阻塞 socket | 非阻塞 socket | 文件 + 页缓存 |
| 背压 | 输出 filter + EPOLLOUT | pending write + 输出上限 | 页缓存 + journal/WAL |
| 持久化 | 日志文件 | RDB/AOF + fork | journal/WAL + fsync |
| 锁 | accept mutex/共享 listen fd | 无（主线程串行） | POSIX 字节范围锁 |
| 关键取舍 | 隔离 vs 内存 | 简单 vs 单核上限 | 一致性 vs 写放大 |

这三个项目分别对应系统编程的三条主线：**网络事件循环、内存数据结构服务、文件与持久化**。把它们的代码路径走一遍，再回看教程里的 `epoll`、`fork`、`fsync`、`fcntl`，就不再是“API 解释”，而是“为什么需要它”。
