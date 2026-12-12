# 最小 Wayland 客户端

编译：

```sh
make
```

连接任意 Wayland compositor 并列出 registry：

```sh
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

如果当前没有 Wayland 会话，可以先启动 server 导读里的 hello server：

```sh
cd ../../wayland-server-guide/example
make && ./server
# 另开终端
cd ../../wayland-client-guide/example
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

不需要 `wayland-scanner`，这个客户端只使用核心 `wl_display`/`wl_registry`。
