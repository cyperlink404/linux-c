# 第 7 章 · wl_shm、buffer 与共享内存

> [← 上一章](06-events-listener-closure.md) · [返回目录](README.md) · [下一章：事件循环与最小客户端 →](08-event-loop-minimal-client.md)

本章源码：生成的 `wayland-client-protocol.h`（`wl_shm_create_pool`、`wl_shm_pool_create_buffer`、`wl_buffer_listener`）；`src/connection.c` 的 fd 传递；`src/wayland-shm.c`（服务端辅助，注意 client 不直接使用它）。

## 先看代码

绑定 `wl_shm`：

```c
if (strcmp(interface, wl_shm_interface.name) == 0) {
    state->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    wl_shm_add_listener(state->shm, &shm_listener, state);
}
```

创建共享内存池和 buffer：

```c
int fd = memfd_create("wayland-buffer",
                      MFD_CLOEXEC | MFD_ALLOW_SEALING);
ftruncate(fd, size);

void *data = mmap(NULL, size, PROT_READ | PROT_WRITE,
                  MAP_SHARED, fd, 0);

struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
struct wl_buffer *buffer =
    wl_shm_pool_create_buffer(pool, 0,
                              width, height, stride,
                              WL_SHM_FORMAT_XRGB8888);
wl_shm_pool_destroy(pool);   /* buffer 仍持有池引用 */
```

提交：

```c
wl_surface_attach(surface, buffer, 0, 0);
wl_surface_damage_buffer(surface, 0, 0, width, height);
wl_surface_commit(surface);
```

等 release：

```c
static void buffer_release(void *data, struct wl_buffer *buffer)
{
    bool *busy = data;
    *busy = false;
}
static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};
wl_buffer_add_listener(buffer, &buffer_listener, &busy);
```

## 逐段解析

### 1. `wl_shm` 是协议，不是客户端库的 helper

`wayland-shm.c` 主要实现服务端的 `wl_shm` 协议和 `wl_shm_buffer` 辅助函数（例如 compositor 读取客户端 buffer）。**客户端**使用的是生成的 `wl_shm`/`wl_shm_pool`/`wl_buffer` wrapper，自己负责分配共享内存。

所以 client 侧要做：

1. 创建共享内存 fd（`memfd_create` 或 `shm_open`）；
2. `ftruncate` 到足够大小；
3. `mmap` 得到可写像素内存；
4. `wl_shm_create_pool(shm, fd, size)` 把 fd 传给 compositor；
5. `wl_shm_pool_create_buffer()` 创建 buffer；
6. attach/commit；
7. 等 `wl_buffer.release` 后复用。

### 2. fd 通过 SCM_RIGHTS 传递

`wl_shm_create_pool` 的参数里有 `fd`。Wayland wire format 的 `h` 类型不写入普通字节流，而是通过 Unix socket 的 `SCM_RIGHTS` 辅助数据发送。

`connection.c` 维护 `fds_out` 队列，`wl_closure_send`/`flush` 时用 `sendmsg` + cmsg 发送。接收端用 `recvmsg` 取 fd。

这意味着：

- 传 fd 不是 `dup` 到服务端，而是内核复制引用；
- 发送后客户端仍持有自己的 fd，可以关闭或继续用；
- fd 用完要关，否则泄漏。

### 3. 内存布局：width、height、stride、format

`wl_shm_pool_create_buffer(pool, offset, width, height, stride, format)`：

- `offset`：在 pool 中的字节偏移；
- `width/height`：像素尺寸；
- `stride`：一行字节数，通常 `width * 4`（ARGB8888）；
- `format`：`WL_SHM_FORMAT_ARGB8888`/`XRGB8888` 等。

buffer 大小至少：

```text
stride * height
```

不要用 `width * height * 4` 盲目计算，`stride` 可能因对齐而更大。

### 4. buffer 是双缓冲/异步释放

`wl_buffer` 提交后，compositor 可能还在使用它。客户端收到 `wl_buffer.release` 之前**不能重写**这块像素，否则会撕裂/竞态。

典型双缓冲：

- buffer A 正在显示；
- 客户端画 buffer B；
- attach B + commit；
- 等 B 的 release，再复用 B。

如果只有一个 buffer，必须等 release 后再画；这会影响帧率。

### 5. pool 与 buffer 的生命周期

协议规定：

- buffer 创建后，pool 可以立即销毁（buffer 持有底层映射的引用）；
- 但客户端自己的 `mmap` 映射必须保留到 buffer 不再使用；
- `wl_buffer_destroy` 后，不能再 attach；
- `wl_shm_pool_destroy` 不会立即释放服务端映射，直到所有 buffer 消失。

### 6. `wl_shm.format` 事件

绑定 `wl_shm` 后，服务端会发一个或多个 `format` 事件，列出支持的像素格式。客户端应选择支持的格式，而不是假设 ARGB8888 一定可用（虽然通常可用）。

### 7. 共享内存创建方式

Linux 常用：

```c
int fd = memfd_create("buffer", MFD_CLOEXEC | MFD_ALLOW_SEALING);
```

或 POSIX：

```c
int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
shm_unlink(name);   /* 名字删除，fd 仍有效 */
ftruncate(fd, size);
```

`memfd` 更简单，不会在 `/dev/shm` 留名字；`MFD_ALLOW_SEALING` 可以配合 `F_ADD_SEALS` 防止 buffer 被修改。

### 8. SIGBUS 与大小

如果客户端写的像素超过映射大小，会触发 `SIGSEGV`/`SIGBUS`。确保：

- `ftruncate` 大小 >= `stride * height`；
- `mmap` 长度一致；
- 不越界写。

## 常见坑

| 现象 | 原因 |
|------|------|
| buffer 花屏/撕裂 | release 前复用了像素 |
| compositor 报 invalid format | 使用了未公布的格式 |
| 创建 pool 失败 | fd 无效、大小 0、权限不够 |
| fd 泄漏 | 没有 close，或没有 CLOEXEC |
| 越界崩溃 | stride/height 计算错误，映射太小 |
| release 不来 | 没有 commit，或 surface 不可见 |

## 自己验证

```sh
WAYLAND_DEBUG=client ./your-shm-client
strace -f -e trace=memfd_create,ftruncate,mmap,sendmsg,recvmsg ./your-shm-client
```

用 gdb 在 `wl_shm_create_pool`/`wl_buffer_add_listener` 下断点，观察 fd 和 buffer 生命周期。

## 练习

1. 用 `memfd_create` 创建 800x600 ARGB8888 buffer，填充颜色并 attach。
2. 实现双缓冲，等 `release` 后再画下一帧。
3. 用 `shm_open` 替代 `memfd_create`，比较生命周期。
4. 用 `F_ADD_SEALS` 防止 buffer 被写，观察 compositor 行为。
5. 解释 `wl_shm_pool_destroy` 后 buffer 为什么还能用。

---

下一章：把 Wayland fd 接进自己的 `poll`/`epoll`，并跑通最小客户端。
