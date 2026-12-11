# 最小 Wayland server/client 示例

配套 [第 8 章](../08-minimal-server.md)。

```sh
make
./server
# 另开终端，使用 server 打印的 WAYLAND_DISPLAY
WAYLAND_DISPLAY=wayland-0 ./client
```

需要一个运行中的 Wayland 会话不是必需的：server 自己创建 socket。client 通过 `WAYLAND_DISPLAY` 连接它。

清理：

```sh
make clean
```

生成文件（`hello-*-protocol.h`、`hello-protocol.c`）和二进制已被 `.gitignore` 忽略。
