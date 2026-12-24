# WZ 图片格式兼容

[返回首页](../README.md)

插件默认启用 WZ Canvas 格式兼容，无需配置开关：

- `257 / ARGB1555` 转为 `2 / ARGB8888`。
- `517 / RGB565 色块缩略图` 展开为 `513 / RGB565`。

原生格式中的 `pixelFormat` 和 `magLevel` 分开处理。逻辑尺寸保持原值，实际存储尺寸按
`ceil(width / 2^magLevel)`、`ceil(height / 2^magLevel)` 计算；转换在存储尺寸上进行，
再由原引擎按原来的 `magLevel` 显示。517 的每个样本覆盖存储图片中的 16×16 色块，
边缘不足 16 像素的部分按实际尺寸裁剪。普通与分块加密输入均由原版 ZLZ 解码。

部分导入资源使用第二字段保存格式高位，例如 `(1,1)` 表示 ARGB1555，而非
ARGB4444 加 `magLevel=1`。插件按解压后的数据长度区分这两种布局：匹配原生缩放尺寸时
保留 magLevel；匹配完整图片的高位格式布局时，恢复对应格式并以 magLevel=0 加载。
同时兼容 `(1,2)` 的 RGB565、`(5,2)` 的色块缩略图和尺寸为 4 的倍数的 `(2,4)` DXT3。
两种布局的数据长度都相同时优先保留原生语义。

兼容层只在内存中转换，不改写 WZ 文件。原有 1、2、513、1026 格式继续走原引擎路径。
插件会在首次创建 Canvas 对象前检查 DLL 版本和入口指令，不匹配时跳过安装并记录
`[CanvasFormat] module=UNSUPPORTED`。成功时日志包含：

```text
[CanvasFormat] exportHook=OK mode=always-on
[CanvasFormat] hooks=OK formats=257,517 header=auto magLevel=native error=0
[CanvasFormat] converted=257->2 header=(1,1) logical=26x31 magLevel=0 layout=split-format
```

转换日志只记录前 8 次。新增格式的压缩输入和像素缓冲区各限制为 256 MiB，尺寸或数据
长度不合法时返回加载失败。分析依据及验证范围见 [WZ_CANVAS_FORMAT_ANALYSIS.md](../WZ_CANVAS_FORMAT_ANALYSIS.md)。
