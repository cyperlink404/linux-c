# Wayland 源码快照

本目录包含 [Wayland](https://gitlab.freedesktop.org/wayland/wayland) 的完整源码快照，供 [`wayland-server-guide/`](../wayland-server-guide/README.md) 离线阅读和对照。

## 版本与来源

| 项目 | 值 |
|------|-----|
| 上游 | <https://gitlab.freedesktop.org/wayland/wayland> |
| 版本 | `1.26.0` |
| Tag | `1.26.0` |
| Commit | `87cc8a8728a923fc57938faa81ba0e74f34ecdc7` |
| 获取方式 | `git archive --format=tar.gz --prefix=wayland-1.26.0/ 1.26.0` |
| 内容 | 仅 Git 跟踪文件，不含 `.git`、构建目录或生成文件 |

快照目录：`vendor/wayland-1.26.0/`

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
- 更新上游时，建议重新用 `git archive` 生成快照，并同步检查导读中的行号。
