# cfs：用 Zig 实现的 C 跨平台文件操作库

`cfs` 是一个 **C ABI 的文件系统库**，实现语言是 Zig。目标不是做完整的 C++ `std::filesystem`，而是提供一套 C 友好的、跨 Linux/macOS/Windows 的文件/目录操作：

- 打开/读写/追加/复制/重命名/删除；
- 创建目录/递归创建目录；
- 目录迭代器；
- 统一的错误码；
- 线程局部错误消息；
- 静态库 + 动态库；
- C 头文件 `cfs.h`，C/C++ 都能直接使用。

它和 C++ `filesystem` 的相似点是“按路径操作 + 目录迭代 + 错误结果”；不同点是 C 没有异常、没有 `path` 类、没有 `std::vector`，所以 API 采用 **status + out 参数 + 显式 buffer**。

## 快速开始

```sh
cd cfs
zig build -Doptimize=ReleaseSafe

# 产物：
#   zig-out/lib/libcfs.a
#   zig-out/lib/libcfs.so (Linux) / .dylib / .dll
#   zig-out/include/cfs.h
```

用 C 编译测试：

```sh
zig cc -std=c11 -Wall -Wextra -I include \
    tests/test_c.c zig-out/lib/libcfs.a -o /tmp/cfs_test
/tmp/cfs_test
```

C 程序：

```c
#include "cfs.h"

cfs_status st = cfs_init();
if (st != CFS_OK) {
    fprintf(stderr, "%s\n", cfs_last_error());
    return 1;
}

cfs_buffer data = {0};
if (cfs_read_file("README.md", &data) == CFS_OK) {
    fwrite(data.data, 1, data.len, stdout);
    cfs_buffer_free(&data);
}

cfs_dir *dir = NULL;
if (cfs_dir_open(".", &dir) == CFS_OK) {
    cfs_dirent ent;
    while (cfs_dir_next(dir, &ent) == CFS_OK)
        printf("%s (type=%d)\n", ent.name, ent.type);
    cfs_dir_close(dir);
}

cfs_deinit();
```

## API 设计

### 统一错误码

```c
typedef enum cfs_status {
    CFS_OK = 0,
    CFS_END = 1,
    CFS_ERR_INVALID_ARGUMENT = 2,
    CFS_ERR_NOT_FOUND = 3,
    CFS_ERR_ALREADY_EXISTS = 4,
    CFS_ERR_ACCESS_DENIED = 5,
    CFS_ERR_NOT_A_DIRECTORY = 6,
    CFS_ERR_IS_A_DIRECTORY = 7,
    CFS_ERR_NOT_EMPTY = 8,
    CFS_ERR_NO_SPACE = 9,
    CFS_ERR_NAME_TOO_LONG = 10,
    CFS_ERR_INVALID_PATH = 11,
    CFS_ERR_IO = 12,
    CFS_ERR_NO_MEMORY = 13,
    CFS_ERR_UNSUPPORTED = 14
} cfs_status;
```

每个函数返回 `cfs_status`。失败时用 `cfs_last_error()` 取当前线程的可读描述；成功不保证清空旧错误，和 `errno` 的习惯一致，**看返回值，不要看错误字符串判断成功**。

### 结果缓冲区

```c
typedef struct cfs_buffer {
    uint8_t *data;
    size_t len;
    size_t cap;      /* 内部使用；调用者不要修改 */
} cfs_buffer;
```

- `cfs_read_file` 分配一块内存，`len` 是实际数据长度（二进制安全，不附加 `\0`）；
- `cfs_path_join` 返回 NUL 结尾的字符串，`len` 不含 NUL，`cap` 是分配大小；
- 用完必须 `cfs_buffer_free`；不要用 `free()` 释放。

### 目录迭代器

```c
typedef struct cfs_dirent {
    const char *name;      /* 生命周期到下一次 next/close */
    cfs_file_type type;
} cfs_dirent;
```

`cfs_dir_next` 返回：

- `CFS_OK`：`out` 有效；
- `CFS_END`：目录结束；
- 其他：错误。

`name` 指向迭代器内部缓冲区，下一次 `cfs_dir_next` 或 `cfs_dir_close` 后失效。需要长期保存就自己 `strdup`。

### 初始化

```c
cfs_status cfs_init(void);
void cfs_deinit(void);
```

`cfs_init` 可以省略：第一次调用其他 API 时会自动初始化。`cfs_deinit` 应在所有文件操作结束后调用；不要在其它线程还在使用时销毁。

## 跨平台

Zig 的 `std.Io` 负责屏蔽 POSIX/Win32 差异。已验证：

```sh
# Linux 本机
zig build -Doptimize=ReleaseSafe

# Windows x86-64（交叉编译）
zig build -Dtarget=x86_64-windows-gnu -Doptimize=ReleaseSafe \
    --prefix /tmp/cfs-win

# macOS ARM64（交叉编译）
zig build -Dtarget=aarch64-macos -Doptimize=ReleaseSafe \
    --prefix /tmp/cfs-macos
```

产物：

| 平台 | 静态库 | 动态库 | 头文件 |
|------|--------|--------|--------|
| Linux | `libcfs.a` | `libcfs.so` | `include/cfs.h` |
| Windows | `cfs.lib` | `cfs.dll` | `include/cfs.h` |
| macOS | `libcfs.a` | `libcfs.dylib` | `include/cfs.h` |

平台注意事项：

- 路径使用 **UTF-8**。Windows 上 Zig 的路径约定是 WTF-8；绝大多数 UTF-8 路径可直接用，复杂 Unicode/未配对代理项需要调用方自行转换。
- `cfs_stat.mode` 在 Windows 上为 0；POSIX 上是权限位。
- 文件时间 `mtime_ns` 可能因平台/文件系统精度不同而不完全一致。
- 符号链接目前按目标统计（`follow_symlinks=true`），没有单独的 `symlink_status`。
- 没有实现 ACL、扩展属性、稀疏文件、原子替换、文件锁。
- 没有检测“源路径和目标路径是同一个文件”的复制；这种调用可能先截断源文件，和部分平台的 `cp` 行为不同。
- `cfs_rename` 的覆盖语义依赖平台：POSIX 通常覆盖目标，Windows 可能返回已存在错误。
- `cfs_remove_all` 对不存在的路径返回 `CFS_ERR_NOT_FOUND`，而不是像 C++ `remove_all` 那样返回 0。

## 线程模型

- `std.Io.Threaded` 全局实例在首次 `cfs_init` 时创建；
- 初始化用原子状态 + 自旋等待，避免多线程同时初始化；
- `cfs_last_error` 是 `threadlocal`，每个线程独立；
- 文件操作本身没有额外的全局可变状态；但本原型未做多线程压力测试，正式使用前请自行验证；
- `cfs_deinit` **不是**线程安全的，必须在所有操作结束后调用。

## 和 C++ filesystem 的对应

| C++ `std::filesystem` | `cfs` |
|-----------------------|-------|
| `exists(p)` | `cfs_exists(p, &out)` |
| `is_regular_file(p)` | `cfs_stat_path` + `type == CFS_TYPE_FILE` |
| `file_size(p)` | `cfs_stat_path` 的 `size` |
| `read`/`ifstream` | `cfs_read_file` |
| `ofstream` | `cfs_write_file` / `cfs_append_file` |
| `copy_file` | `cfs_copy_file` |
| `rename` | `cfs_rename` |
| `remove` / `remove_all` | `cfs_remove` / `cfs_remove_all` |
| `create_directory` / `create_directories` | `cfs_create_dir` / `cfs_create_dirs` |
| `directory_iterator` | `cfs_dir_open` / `cfs_dir_next` / `cfs_dir_close` |
| `path` | 普通 C 字符串 + `cfs_path_join` |
| `error_code` | `cfs_status` + `cfs_last_error` |

## 实现要点

- 所有 `export fn` 使用 C ABI；
- `cfs_dir` 是不透明句柄，内部是 `std.Io.Dir` + `Iterator` + 名字缓冲区；
- 错误映射把 Zig 的 error 名转成稳定的 C 状态码；
- `cfs_read_file` 先 `stat` 再分配，读短了会 `realloc` 收缩；
- `cfs_copy_file` 用 64 KiB 缓冲循环，处理短读/短写；
- `cfs_rename` 先把路径解析成绝对路径，再用 `renameAbsolute`，避免相对/绝对混用；
- 静态库和动态库共用同一份 Zig 源码，构建脚本生成两套产物。

## 测试

```sh
cd cfs
zig build -Doptimize=ReleaseSafe
zig cc -std=c11 -Wall -Wextra -I include \
    tests/test_c.c zig-out/lib/libcfs.a -o /tmp/cfs_test
/tmp/cfs_test
```

`tests/test_c.c` 覆盖：

- 初始化/反初始化；
- 递归建目录、建子目录；
- 写/追加/读/stat/exists；
- 复制（覆盖与非覆盖）、重命名；
- 目录迭代到 `CFS_END`；
- 路径拼接；
- 删除文件、递归删除目录。

## 可以继续扩展

1. `cfs_symlink_status` / `cfs_read_link` / `cfs_symlink`；
2. `cfs_set_permissions` / `cfs_last_write_time`；
3. 原子替换 `cfs_replace_file`（临时文件 + rename + fsync）；
4. `cfs_dir_walk` 递归遍历；
5. 文件锁 `cfs_lock`（对应 `fcntl` 专题）；
6. Windows 长路径/UTF-16 显式转换；
7. 用 Zig 的 `test` 块给内部函数加单元测试；
8. 在 CI 里实际运行 Linux/Windows/macOS 测试，而不是只交叉编译。

## 许可证

本目录代码按 MIT 许可证使用。Zig 标准库和系统 API 的版权归各自项目所有。
