# Wayland 官方文档中文翻译

本目录收录 Wayland 官方文档的简体中文翻译，便于离线阅读。

## 与 `/docs/html/` 的对应关系

你提供的 [https://wayland.freedesktop.org/docs/html/](https://wayland.freedesktop.org/docs/html/) 是 2012 年由 Publican/DocBook 生成的旧版手册，结构为：

- Preface
- Appendix A：Wayland Protocol Specification（23 个核心接口）
- Appendix B：Client API（libwayland-client 生成的 C API 参考）
- Appendix C：Server API（libwayland-server 生成的 C API 参考）

截至 2026-12，公开渠道未找到这份旧版 `/docs/html/` 手册完整、可核验的中文译本。现有中文资料要么是 Wayland 书籍/教程的翻译，要么只覆盖协议 XML，未覆盖 B/C 的 C API 参考。为便于阅读，本目录补译了 **Appendix C：Server API**；Appendix B 仍无中文翻译。

本目录同时收录与官方当前文档对应的中文翻译：

| 官方文档 | 本目录 | 状态 |
|----------|--------|------|
| 当前官方 mdbook（`/docs/book/`） | [`book/`](book/SUMMARY.md) | 已翻译 9 篇正文 + 目录 |
| Appendix A：核心协议规范（23 个接口） | [`protocol/wayland.md`](protocol/wayland.md) | 已翻译 |
| Appendix B：Client API | — | 无中文翻译，请读[官方英文](https://wayland.freedesktop.org/docs/html/apb.html) |
| Appendix C：Server API | [`html/apc.md`](html/apc.md) | 已补译（AI 辅助，待人工校对） |

> `/docs/html/` 是旧版手册；Wayland 官方当前推荐的文档形式是 [`/docs/book/`](https://wayland.freedesktop.org/docs/book/) 和 `protocol/wayland.xml`。本目录的 `book/` 正对应前者，`protocol/wayland.md` 对应后者的核心协议部分。

## 阅读顺序

1. [前言](book/Foreword.md)
2. [Wayland 架构](book/Architecture.md)
3. [Wayland 协议与运行模型](book/Protocol.md)
4. [消息定义语言](book/Message_XML.md)
5. [核心协议规范](protocol/wayland.md)（查阅接口、请求、事件、枚举）
6. [旧版 Server API](html/apc.md)（`wl_client`、`wl_display`、`wl_event_loop`、`wl_resource` 等 C 接口）
7. 其余章节：[引言](book/Introduction.md)、[合成器的种类](book/Compositors.md)、[X11 应用程序支持](book/Xwayland.md)、[内容更新](book/Content_Updates.md)、[颜色管理](book/Color.md)

完整目录见 [`book/SUMMARY.md`](book/SUMMARY.md)。

## 翻译来源与版本

| 项目 | 信息 |
|------|------|
| `book/` + `protocol/` 中文翻译 | [Jesse205/specs-translations](https://gitcode.com/Jesse205/specs-translations)，`wayland/` 子目录 |
| 该翻译提交 | [`d042750`](https://gitcode.com/Jesse205/specs-translations/commit/d0427503dcabf541399666925c970c52c821d239)（2026-09-09） |
| 该翻译的英文基准 | [`165504a`](https://gitlab.freedesktop.org/wayland/wayland/-/commit/165504a90edd7d6e51dd42d11f9dd0e8c9384609)（2023-10-09） |
| `html/apc.md` 中文翻译 | 本仓库补译，AI 辅助（2026-12-11） |
| 英文上游 | [wayland/wayland](https://gitlab.freedesktop.org/wayland/wayland) |
| 许可证 | MIT，见 [`LICENSE`](LICENSE) 与 [`NOTICE.md`](NOTICE.md) |

上游英文原文：

- 旧版 HTML 手册：<https://wayland.freedesktop.org/docs/html/>
- 当前 mdbook：<https://wayland.freedesktop.org/docs/book/>
- 协议 XML：<https://gitlab.freedesktop.org/wayland/wayland/-/blob/main/protocol/wayland.xml>

## 重要说明

- 这份中文翻译由 AI 模型生成，其中 `book/` 与 `protocol/wayland.md` 来自 Jesse205/specs-translations，`html/apc.md` 为本仓库补译；均标注为 **“待人工校对”**，可能存在术语或语义偏差。
- 技术标识符（`wl_display`、`wl_surface`、请求/事件/枚举名、C 函数名、环境变量等）保留英文，这是 Wayland 文档的通用做法。
- 涉及协议行为、版本兼容性和 API 细节时，请以英文原文为准。
- `book/Protocol.md` 中部分接口链接指向官方英文 `/docs/html/apa.html`；本目录也有对应的中文 [`protocol/wayland.md`](protocol/wayland.md)，可按接口名检索。
- `html/apc.md` 对应旧版手册的 Appendix C，页面结构按原文保留；其中 “Functions” 章节是重复的函数签名索引，译文按名称去重后整理为[函数索引](html/apc.md#sec-functions)。
- 翻译文本按上游 MIT 许可证分发；原始英文版权归 Wayland 项目贡献者所有。详见 [`NOTICE.md`](NOTICE.md)。

> 想从协议文档继续读实现？见源码导读：[`wayland-server-guide/`](../wayland-server-guide/README.md)。
