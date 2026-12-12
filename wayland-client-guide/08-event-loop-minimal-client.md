# 第 8 章 · 接入自己的事件循环与最小客户端

> [← 上一章](07-shm-buffer.md) · [返回目录](README.md)

本章代码：[`example/list_globals.c`](example/list_globals.c)。

## 先看代码：最小客户端

```c
int main(void)
{
    struct wl_display *display = wl_display_connect(NULL);
    if (display == NULL) {
        fprintf(stderr, "cannot connect\n");
        return EXIT_FAILURE;
    }

    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);

    wl_display_roundtrip(display);   /* 等 initial global 事件 */

    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return EXIT_SUCCESS;
}
```

完整流程：

```text
wl_display_connect
  → wl_display_get_registry
  → wl_registry_add_listener
  → wl_display_roundtrip
       ├─ flush 请求
       ├─ 读 socket
       └─ dispatch global 事件
  → 根据 interface bind
  → 使用对象（surface/buffer/...）
  → 销毁 proxy
  → wl_display_disconnect
```

## 接入自己的 poll

Wayland client 不强制使用它的 `wl_display_dispatch`。你可以把 display fd 接进自己的事件循环：

```c
int fd = wl_display_get_fd(display);

struct pollfd pfd = { .fd = fd, .events = POLLIN };

while (running) {
    /* 1. 准备读：如果队列已有事件，先分发 */
    while (wl_display_prepare_read(display) != 0) {
        if (wl_display_dispatch_pending(display) == -1)
            goto error;
    }

    /* 2. 把请求刷到 socket */
    if (wl_display_flush(display) == -1 && errno == EAGAIN) {
        /* 输出缓冲区满，等 POLLOUT；示例简化 */
        wl_display_cancel_read(display);
        poll(..., POLLOUT);
        continue;
    }

    /* 3. 等 fd 可读 */
    int ret = poll(&pfd, 1, -1);
    if (ret == -1) {
        wl_display_cancel_read(display);
        goto error;
    }

    /* 4. 读事件并入队 */
    if (wl_display_read_events(display) == -1)
        goto error;

    /* 5. 分发已入队事件 */
    if (wl_display_dispatch_pending(display) == -1)
        goto error;

    /* 6. 处理其他事件源/socket */
}
```

接入 `epoll` 也是同一套：

- 把 `wl_display_get_fd()` 加到 epoll；
- 可读时执行 `wl_display_read_events`；
- 分发 `wl_display_dispatch_pending`；
- 需要写时监听 `EPOLLOUT` 并 `wl_display_flush`；
- 不要直接 `epoll_wait` 后调用 `wl_display_dispatch`（会重复准备读）。

## 多线程与队列

- 一个 `wl_event_queue` 固定由一个线程分发；
- 不同 proxy 可以 `wl_proxy_set_queue()` 分到不同队列；
- 多个线程可以同时 `prepare_read`，但只有一个真正读 socket；
- 分发回调时 display 锁释放，回调可发请求；
- 不要在回调里销毁正在分发的 proxy。

更复杂的事件循环（例如工具包）通常：

1. 主线程创建 `wl_display`；
2. 为每个 worker 创建 `wl_event_queue`；
3. 把相应 proxy 分配到队列；
4. 各线程在自己的 loop 里 `prepare_read/poll/read_events/dispatch_pending`。

## 运行示例

```sh
cd wayland-client-guide/example
make
```

如果没有 Wayland 会话，先启动 hello server：

```sh
cd wayland-server-guide/example
make && ./server
# 另开终端
cd wayland-client-guide/example
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

预期：

```text
global name=1 interface=hello version=1
```

这证明：

- 客户端连接成功；
- `wl_display_get_registry` 创建了 registry；
- `roundtrip` 收到了 `wl_registry.global`；
- listener 回调被调用。

## 从最小客户端到真实应用

真实 Wayland 客户端还要：

- bind `wl_compositor`、`wl_shm`、`wl_seat`、`xdg_wm_base`；
- 创建 `wl_surface`、`xdg_surface`、`xdg_toplevel`；
- 创建 shm/dmabuf buffer，attach/commit；
- 处理 `wl_buffer.release`、`wl_surface.enter/leave`、`frame` 回调；
- 处理键盘/指针/touch；
- 处理配置事件、窗口 resize、缩放；
- 接入工具包/渲染 API（EGL/GL/Vulkan）。

推荐阅读：

1. 本仓库 [`wayland-zh/protocol/wayland.md`](../wayland-zh/protocol/wayland.md)；
2. `wayland-protocols` 的 `xdg-shell.xml`；
3. 一个最小合成器/客户端示例（例如 weston 的 simple-shm、wlroots 的 tinywl）；
4. 你常用工具包的 Wayland 后端。

## 调试清单

| 问题 | 检查 |
|------|------|
| 连接失败 | `WAYLAND_DISPLAY`、`XDG_RUNTIME_DIR`、socket 是否存在 |
| 看不到 global | 是否 `roundtrip`/dispatch 了 initial 事件 |
| bind 失败 | interface 名称/版本是否匹配 |
| 事件不触发 | 是否 prepare/read/dispatch，队列是否被正确分发 |
| 回调崩溃 | listener/user_data 是否活到 proxy 销毁 |
| 画面不更新 | 是否 attach+damage+commit，buffer 是否 release |
| 程序卡死 | 是否在 prepared read 状态下调用了 dispatch/roundtrip |

## 练习

1. 用 `poll` 改写 `list_globals`，手动 flush/read/dispatch。
2. 用 `epoll` 把 Wayland fd 和一个 timerfd 放进同一个循环。
3. 创建两个事件队列，把 registry 和另一个对象分到不同队列。
4. 连接 hello server，bind `hello` 并调用 `greet`，等 `greeting` 事件。
5. 在回调里发送新请求，验证 display 锁已释放。
6. 故意销毁正在分发的 proxy，观察崩溃/警告，并设计延迟销毁方案。

---

## 结语

读 `libwayland-client` 抓住三条线：

1. **连接线**：`wl_display` → socket → `wl_connection`；
2. **对象线**：`wl_registry` → bind → `wl_proxy` → 生成的 wrapper；
3. **事件线**：socket → `wl_closure` → 事件队列 → listener。

再配合 server 导读看同一条 wire format 的两端，你就能理解 Wayland 协议库的完整闭环。
