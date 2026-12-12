# Wayland 源码快照

本目录包含 [Wayland](https://gitlab.freedesktop.org/wayland/wayland) 的完整源码快照，以及用 `wayland-scanner` 生成的核心协议代码，供 [`wayland-client-guide/`](../wayland-client-guide/README.md) 和 [`wayland-server-guide/`](../wayland-server-guide/README.md) 离线阅读和对照。

## 版本与来源

| 项目 | 值 |
|------|-----|
| 上游 | <https://gitlab.freedesktop.org/wayland/wayland> |
| 版本 | `1.26.0` |
| Tag | `1.26.0` |
| Commit | `87cc8a8728a923fc57938faa81ba0e74f34ecdc7` |
| 获取方式 | `git archive --format=tar.gz --prefix=wayland-1.26.0/ 1.26.0` |
| 内容 | 上游 Git 跟踪文件（不含 `.git` 和构建目录），另附 `generated/` 下的 scanner 产物 |

快照目录：`vendor/wayland-1.26.0/`

## 生成的协议代码

[`wayland-1.26.0/generated/`](wayland-1.26.0/generated/) 保存 `protocol/wayland.xml` 经 `wayland-scanner 1.26.0` 生成的只读产物，参数与上游 `src/meson.build` 一致（`-s` 开启 DTD 校验）：

| 文件 | 生成命令 | 在上游中的用途 |
|------|----------|----------------|
| `wayland-client-protocol.h` | `wayland-scanner -s client-header` | 安装给客户端，包含核心协议 wrapper |
| `wayland-client-protocol-core.h` | `wayland-scanner -s client-header -c` | `libwayland-client` 内部编译使用 |
| `wayland-server-protocol.h` | `wayland-scanner -s server-header` | 安装给服务端 |
| `wayland-server-protocol-core.h` | `wayland-scanner -s server-header -c` | `libwayland-server` 内部编译使用 |
| `wayland-protocol.c` | `wayland-scanner -s public-code` | client/server 共享的接口元数据 |

`-c` 只把 include 从 `wayland-client.h`/`wayland-server.h` 换成对应的 `*-core.h`，其余内容相同。核心协议的 `wayland-protocol.c` 使用 `public-code` 以导出 `wl_*_interface` 符号；自定义协议通常用 `private-code`。

重新生成：

```sh
cd vendor/wayland-1.26.0
wayland-scanner -s client-header protocol/wayland.xml generated/wayland-client-protocol.h
wayland-scanner -s client-header -c protocol/wayland.xml generated/wayland-client-protocol-core.h
wayland-scanner -s server-header protocol/wayland.xml generated/wayland-server-protocol.h
wayland-scanner -s server-header -c protocol/wayland.xml generated/wayland-server-protocol-core.h
wayland-scanner -s public-code protocol/wayland.xml generated/wayland-protocol.c
```

生成文件的许可证与上游 `protocol/wayland.xml` 相同（MIT）。`wayland-scanner` 版本需要与快照版本一致，否则输出可能随 scanner 版本变化。

## 许可证

Wayland 以 **MIT（Expat）** 许可证发布，完整文本见 [`wayland-1.26.0/COPYING`](wayland-1.26.0/COPYING)。版权归 Wayland 项目贡献者所有。

## 构建

需要 Meson、Ninja、libffi、expat 等依赖：

```sh
cd vendor/wayland-1.26.0
meson setup build -Dlibraries=true -Dscanner=true
ninja -C build
```

也可以只读源码，不构建。导读中引用的行号以本快照的 `1.26.0` 为准。

## 说明

- 这是上游源码的只读快照，不建议在本目录直接修改；实验请在副本或独立 clone 中进行。
- 更新上游时，建议重新用 `git archive` 生成快照，重新生成 `generated/`，并同步检查导读中的行号。
