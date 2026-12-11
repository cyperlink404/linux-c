# Linux 系统程序应用剖析

这套案例集不再逐个解释 API，而是选真实项目，沿着 **架构 → 关键代码路径 → 设计取舍** 读一遍。目标是让你看到：文件描述符、事件循环、进程模型、页缓存、锁这些概念在工业代码里是怎么组合的。

## 阅读方法

读一个系统程序，建议按这个顺序：

1. **先跑起来**：构建、启动、用 `strace`/`perf`/日志观察一次真实请求；
2. **找入口**：`main` 在哪里？它初始化了哪些全局状态？
3. **画进程/线程/fd 图**：master/worker？每连接一线程？一个 event loop？listen fd 谁持有？
4. **跟踪一条路径**：一个 TCP 连接、一个 SQL 查询、一次文件写入，从进入到返回经过哪些函数；
5. **找边界**：缓冲区满、对端关闭、磁盘慢、锁冲突、超时、崩溃恢复；
6. **看设计取舍**：为什么不用线程？为什么 fork？为什么自己写内存池？代价是什么？
7. **读测试**：`tests/` 往往比文档更清楚地说明边界条件。

## 案例

| 案例 | 版本 | 主题 | 对应教程 |
|------|------|------|----------|
| [01 nginx](01-nginx.md) | 1.31.11 | master/worker、epoll、非阻塞、内存池、优雅退出 | 进程、信号、socket、epoll、内存 |
| [02 Redis](02-redis.md) | 8.12.2 | 单线程 reactor、输出缓冲、beforeSleep、fork 持久化 | 事件循环、socket、进程、背压 |
| [03 SQLite](03-sqlite.md) | 3.55.0 | 页缓存、journal/WAL、POSIX 锁、fsync、短写 | 文件 I/O、fcntl 锁、mmap、页缓存 |

版本与源码：

- nginx `release-1.31.11`，commit `e9b917e3736f8088f5e950cd118a9767760cb3b4`
- Redis `8.12.2`，commit `048c952b2e2625af56ed152431a18556804a322d`
- SQLite `version-3.55.0`，commit `65ceee7c97b1ec3db2c2e76a78f3c254abc1d473`

源码地址：

- <https://github.com/nginx/nginx>
- <https://github.com/redis/redis>
- <https://github.com/sqlite/sqlite>

## 许可证说明

- nginx：BSD-2-Clause；
- SQLite：Public Domain；
- Redis 8：RSALv2 / SSPLv1 / AGPLv3 三选一（见上游 `LICENSE.txt`）。

本案例集只引用少量源码用于分析，版权归各项目贡献者所有。需要完整代码请从上游获取，并遵守各自许可证。

## 建议的练习方式

每篇末尾有“自己验证”和“练习”。不要只看结论，至少做一次：

- 用 `strace -f -e trace=network,epoll_wait` 跟一次真实请求；
- 用 `perf record -g` 看热点；
- 改一个配置/参数，观察行为变化；
- 在关键函数下 `gdb` 断点，打印状态。

这些操作比继续读 API 文档更能建立系统直觉。
