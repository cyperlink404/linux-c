# 第 8 章 · 文件系统：inode、目录与 inotify

> [← 上一章](07-threads.md) · [返回目录](../README.md) · [下一章：socket →](09-sockets.md)

前几章把文件当成字节流。这一章换个视角：文件在磁盘上如何组织？权限位、硬链接、目录项、文件监视，都是系统编程的日常。

## 8.1 inode 与目录项

Linux 的 ext4/xfs/btrfs 等文件系统把元数据和文件名分开：

- **inode**：保存文件的类型、权限、大小、时间戳、数据块位置、链接数等，每个文件一个，用 inode 号标识；
- **目录项**（dentry）：目录文件里的记录，把“名字”映射到 inode 号。

因此：

- **硬链接** 是多个名字指向同一个 inode。`link("a", "b")` 后 `a` 和 `b` 的 inode 号相同，`st_nlink` 为 2。删除其中一个只是减少链接数，数据仍在，直到链接数为 0 且没有进程打开它。
- **符号链接**（软链接）是一个独立文件，内容是目标路径字符串。目标可以不存在（悬空链接），也可以跨文件系统。`symlink("target", "link")`。
- **rename** 在同一文件系统内是原子的：`rename("a", "b")` 要么旧名字还在，要么新名字已就位，不会出现“半个文件”。这常被用来原子更新配置文件（写临时文件 + `rename`）。

目录本身也是文件，`st_nlink` 至少为 2（`.` 和父目录里的 `..`）。

## 8.2 stat：读取元数据

```c
#include <sys/stat.h>

int stat(const char *path, struct stat *buf);    /* 跟随符号链接 */
int lstat(const char *path, struct stat *buf);   /* 不跟随符号链接 */
int fstat(int fd, struct stat *buf);             /* 作用于已打开 fd */
```

`struct stat` 的关键字段：

| 字段 | 含义 |
|------|------|
| `st_mode` | 文件类型 + 权限位 |
| `st_ino` | inode 号 |
| `st_dev` | 所在设备号 |
| `st_nlink` | 硬链接数 |
| `st_uid` / `st_gid` | 所有者 / 组 |
| `st_size` | 文件大小（字节） |
| `st_blocks` | 实际分配的 512 字节块数 |
| `st_atime` / `st_mtime` / `st_ctime` | 访问 / 修改 / 状态变更时间 |

类型判断用宏：

```c
S_ISREG(mode)   /* 普通文件 */
S_ISDIR(mode)   /* 目录 */
S_ISLNK(mode)   /* 符号链接（仅 lstat 能看到） */
S_ISCHR(mode)   /* 字符设备 */
S_ISBLK(mode)   /* 块设备 */
S_ISFIFO(mode)  /* FIFO */
S_ISSOCK(mode)  /* socket */
```

权限位：

```c
mode & 0777          /* rwxrwxrwx */
S_ISUID              /* setuid：执行时以文件所有者身份运行 */
S_ISGID              /* setgid：目录上表示新建文件继承组 */
S_ISVTX              /* sticky：/tmp 下只有所有者能删除自己的文件 */
```

完整示例 [`examples/08-filesystem/statdemo.c`](../examples/08-filesystem/statdemo.c) 打印类型、权限字符串（类似 `ls -l` 的第一列）、inode、链接数、大小、块数和时间：

```sh
./bin/08-filesystem/statdemo README.md
./bin/08-filesystem/statdemo /tmp
./bin/08-filesystem/statdemo /dev/null
```

`ls -li` 可以和它对照：

```sh
ls -li README.md
```

### stat 与 lstat 的区别

对一个符号链接：

- `stat` 返回 **目标** 的信息；
- `lstat` 返回 **链接本身** 的信息，`st_size` 是目标路径字符串的长度。

```sh
ln -s README.md /tmp/readme.link
./bin/08-filesystem/statdemo /tmp/readme.link
```

`readlink` 可以读出链接内容：

```c
char buf[PATH_MAX];
ssize_t n = readlink("/tmp/readme.link", buf, sizeof buf - 1);
if (n != -1) {
    buf[n] = '\0';
    printf("-> %s\n", buf);
}
```

## 8.3 遍历目录

```c
#include <dirent.h>

DIR *opendir(const char *name);
struct dirent *readdir(DIR *dirp);
int closedir(DIR *dirp);
```

`struct dirent` 里常用：

- `d_name`：文件名（以 `\0` 结尾）；
- `d_ino`：inode 号；
- `d_type`：`DT_REG`、`DT_DIR`、`DT_LNK` 等，但并非所有文件系统都填充，可能是 `DT_UNKNOWN`。

遍历时必须跳过 `.` 和 `..`，否则会递归到自身。`readdir` 返回的指针指向内部缓冲区，下一次调用会覆盖，需要保存就自己复制。

完整示例 [`examples/08-filesystem/listdir.c`](../examples/08-filesystem/listdir.c)：

```c
DIR *d = opendir(path);
struct dirent *ent;
while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
        continue;
    /* 拼接完整路径后 lstat，得到准确类型 */
}
closedir(d);
```

`readdir` 的顺序由文件系统决定，不保证字母序。要排序就先把名字收集到数组，再 `qsort`。

`scandir` 是更方便的封装，支持过滤和排序：

```c
int scandir(const char *dirp, struct dirent ***namelist,
            int (*filter)(const struct dirent *),
            int (*compar)(const struct dirent **, const struct dirent **));
```

## 8.4 路径安全：openat 与 TOCTOU

考虑“检查文件是否存在，再打开”：

```c
if (access(path, R_OK) == 0) {     /* 检查 */
    fd = open(path, O_RDONLY);     /* 使用，之间可能被替换 */
}
```

检查和使用之间，攻击者可以把路径换成符号链接，指向 `/etc/shadow` 之类。这叫 **TOCTOU**（time-of-check to time-of-use）。

更安全的做法：

- 用 `open` 直接打开，失败就处理，不要先检查；
- 需要限制在某个目录内时，用 `openat(dirfd, "file", ...)`，配合 `O_NOFOLLOW`、`O_DIRECTORY`、`openat2` 的 `RESOLVE_*`；
- 创建临时文件用 `mkstemp`，不要自己拼 `/tmp/xxx` 再 `open`（有竞态和符号链接攻击）。

`*at` 家族：`openat`、`fstatat`、`unlinkat`、`renameat`、`mkdirat`、`symlinkat`、`readlinkat`、`fchmodat`……它们以目录 fd 为基准解析相对路径，适合在固定目录内安全操作。

## 8.5 inotify：监控文件系统事件

```c
#include <sys/inotify.h>

int inotify_init1(int flags);                          /* IN_CLOEXEC | IN_NONBLOCK */
int inotify_add_watch(int fd, const char *path, uint32_t mask);
int inotify_rm_watch(int fd, int wd);
```

`inotify_add_watch` 返回一个 watch descriptor（wd）。事件通过 `read` 从 inotify fd 读出，每次读到的是一串变长结构：

```c
struct inotify_event {
    int      wd;
    uint32_t mask;
    uint32_t cookie;   /* rename 事件配对用 */
    uint32_t len;      /* name 的长度，含 padding */
    char     name[];   /* 变长文件名，可能为空 */
};
```

常用 mask：

| 事件 | 含义 |
|------|------|
| `IN_CREATE` / `IN_DELETE` | 创建/删除 |
| `IN_MODIFY` | 内容修改 |
| `IN_ATTRIB` | 元数据变化（权限、时间等） |
| `IN_MOVED_FROM` / `IN_MOVED_TO` | 移出/移入，`cookie` 相同可配对 |
| `IN_CLOSE_WRITE` | 可写打开后被关闭（适合“文件写完”检测） |
| `IN_DELETE_SELF` / `IN_MOVE_SELF` | 被监视对象本身被删除/移动 |
| `IN_Q_OVERFLOW` | 事件队列溢出，可能丢事件 |
| `IN_IGNORED` | watch 被移除 |

完整示例 [`examples/08-filesystem/inotify_demo.c`](../examples/08-filesystem/inotify_demo.c)：

```sh
make
./bin/08-filesystem/inotify_demo /tmp/watchdir
# 另开终端：
touch /tmp/watchdir/a
echo hi > /tmp/watchdir/a
mv /tmp/watchdir/a /tmp/watchdir/b
rm /tmp/watchdir/b
```

注意：

- inotify 只能监视一个目录，**不会递归**；递归监视需要为每个子目录 `inotify_add_watch`，并处理新建目录。
- 事件可能合并、丢失（`IN_Q_OVERFLOW`），它适合“通知有变化”，不适合当审计日志。
- 读取缓冲区要足够大且对齐；太小会 `EINVAL`。
- watch 数量受 `/proc/sys/fs/inotify/max_user_watches` 限制。
- 监视 fd 可以用 `poll`/`epoll` 集成到事件循环，示例用 `poll` 加超时，以便响应 `SIGINT`。
- **不要把日志写进被监视的目录**：写日志会触发 `IN_MODIFY`，日志程序再写日志，形成无限反馈循环。示例运行时把输出重定向到被监视目录之外。
- 内核的 fanotify 能做全文件系统/递归监控，但需要 `CAP_SYS_ADMIN`。

## 8.6 其他常用文件操作

```c
chmod(path, mode);                 /* 修改权限 */
chown(path, uid, gid);             /* 修改所有者，通常需要 root */
truncate(path, len);               /* 截断/扩展 */
rename(old, new);                  /* 原子重命名 */
unlink(path);                      /* 删除目录项 */
mkdir(path, mode);
rmdir(path);
link(old, new);                    /* 硬链接 */
symlink(target, linkpath);         /* 符号链接 */
utimensat(AT_FDCWD, path, times, 0); /* 精确设置时间戳 */
```

删除一个打开的文件：

```c
unlink("/tmp/tmpfile");   /* 名字消失，inode 仍在，直到 fd 关闭 */
```

这是“匿名临时文件”的常用技巧：创建后立刻 `unlink`，进程崩溃时内核自动回收，不会残留。`O_TMPFILE` 更直接，但需要文件系统支持。

## 8.7 /proc 与 /sys：内核的窗口

- `/proc/<pid>/`：进程状态、fd、内存映射、环境变量、命令行；
- `/proc/sys/`：可调参数，如 `fs/file-max`、`net/ipv4/ip_forward`；
- `/sys/`：设备、驱动、电源等信息，sysfs 层次结构；
- `/dev/`：设备节点。

很多“系统信息”不需要专门 API，读文件即可，例如：

```sh
cat /proc/self/status
cat /proc/meminfo
cat /proc/loadavg
```

注意这些文本格式是内核接口，虽然稳定，但解析时要防御性编程。

## 8.8 本章示例

```sh
make
./bin/08-filesystem/statdemo README.md
./bin/08-filesystem/listdir .
./bin/08-filesystem/inotify_demo /tmp
```

做几个实验：

```sh
ln README.md /tmp/readme.hard
ln -s README.md /tmp/readme.soft
ls -li README.md /tmp/readme.hard /tmp/readme.soft
./bin/08-filesystem/statdemo /tmp/readme.soft
```

## 8.9 练习

1. 给 `listdir` 加 `-r` 递归选项，注意跳过 `.`、`..`，并处理符号链接成环（提示：限制深度或记录已访问 inode）。
2. 实现 `find` 的简化版：按名字通配、按大小、按修改时间过滤。
3. 写一个程序：创建临时文件，写入内容，`fsync`，然后 `rename` 到目标路径，模拟原子配置更新。解释为什么不能直接 `open` 目标文件写入。
4. 用 inotify 实现“目录被写入后自动编译”的小工具：监视 `IN_CLOSE_WRITE`，对 `.c` 文件调用 `gcc`。
5. 用 `openat` + `O_NOFOLLOW` 安全地读取某个目录下的文件，拒绝符号链接。
6. 解释：`/tmp` 的 sticky 位解决了什么问题？没有它会发生什么？

---

下一章：TCP 服务器如何同时处理多个客户端？`getaddrinfo`、`accept`、`poll`，以及那些必须处理的“短读短写”。
