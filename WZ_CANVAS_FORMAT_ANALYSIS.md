# WZ Canvas 图片格式支持分析

分析及实现日期：2026-12-17。范围为本地 BeiDou 客户端 DLL、本项目源码，以及 TurtleMS 的 `wz_node.cpp` / `wzlibcpp/src/Node.cpp`。已完成兼容层及原版 DLL 集成测试，未进行游戏内渲染或全量 WZ 格式统计。

## 结论

相对于参考 `WzNode::getCanvasRaw()`，原客户端缺少 **257（ARGB1555）和 517（16×16 色块 RGB565 缩略图）**。本项目已通过 `CanvasFormatHook.cpp` 的运行时 Hook 补齐加载支持，默认启用，不增加配置开关。

| 格式值 | 含义 | 参考 getCanvasRaw | 原客户端 Canvas / DX8 |
| --- | --- | --- | --- |
| 1 / 0x001 | ARGB4444 | 支持 | 支持 |
| 2 / 0x002 | ARGB8888 | 支持 | 支持 |
| 257 / 0x101 | ARGB1555 | 支持 | 拒绝 |
| 513 / 0x201 | RGB565 | 支持 | 支持 |
| 517 / 0x205 | 压缩 RGB565 缩略图 | 展开后支持 | 拒绝 |
| 1026 / 0x402 | DXT3 | 无对应分支 | 有加载和分配路径，最终格式依设备能力转换 |

原 DLL 的格式白名单也排除了其他格式值；本表的“缺少”以用户提供的参考实现为边界，不声称覆盖所有后续版本 WZ 格式。

## 反汇编证据

地址以 DLL 分析时首选基址计算；安装 Hook 时必须使用实际模块基址加 RVA。

### Canvas.dll（首选基址 0x50000000）

| RVA | 分析出的作用 | 行为 |
| --- | --- | --- |
| 0x10128 | Canvas Serialize | 读取尺寸、像素格式、magLevel；格式只允许 1、2、513、1026，否则抛出 ZException(1392) |
| 0x0B93D | Canvas Create | 显式格式只允许同样四种；其他格式返回 E_INVALIDARG |
| 0x0BB74 | AddRawCanvas | 同样的格式检查 |
| 0x0BD1C | put_pixelFormat | 同样的格式检查 |
| 0x04C14 | DIB raw canvas 初始化 | 依据格式与 magLevel 分配缓冲区，DXT3 有块压缩尺寸分支 |
| 0x10DC9 | 压缩像素流读写 | 经 ZLZ 流读取/写入行数据；DXT3 另有块行数及 allocator 转换路径 |

Serialize 的关键判断可概括为：

```cpp
if (format <= 0 || (format > 2 && format != 513 && format != 1026))
    throw ZException(1392);
```

其中格式检查位于 VA 0x5001026C / 0x50010274 附近。它发生在创建 raw canvas 和读取像素载荷之前。因此在 ResMan::GetObject 返回之后再尝试修复，无法覆盖这里已经抛出的异常。

### Gr2D_DX8.dll（首选基址 0x50400000）

`RVA 0x4869` 的 raw canvas allocator 只分配以下格式：

- 1：按设备能力选择 D3DFMT_A4R4G4B4（26）或 A8R8G8B8（21）。
- 2：按能力选择 A8R8G8B8（21）或 A4R4G4B4（26）。
- 513：按能力选择 R5G6B5（23）或 A4R4G4B4（26）。
- 1026：使用 DXT3（FOURCC 0x33545844）及设备能力相关处理。
- 其他值：进入 Unsupported pixel format 分支，返回 E_INVALIDARG。

`RVA 0x4B4C` 包含 DXT3 与替代纹理格式之间的尺寸处理。结合 Canvas 的读写和转换分支，DXT3 并非只有 IDL 枚举声明。

仅修改 Canvas 的白名单不能补齐 257、517：后续像素尺寸、转换和 DX8 分配仍需要正确处理。

## 当前插件状态

- `ezorsia/WzLib/IWzCanvas.idl:26` 只声明 1、2、513、1026；新增枚举本身不会改变原 DLL 的能力。
- `ezorsia/weathercanvas.cpp` 的局部像素读取只处理 8888、4444，且 `WEATHER_PIXEL_PATH_ENABLED` 默认是 0。它用于天气图片生成，不是 WZ Canvas 解码扩展。
- `ezorsia/ResManCacheHook.cpp` 调整资源缓存并挂载编号包；`NumberedWzMount.cpp` 处理 namespace 挂载；两者都没有转换图片格式。
- `ezorsia/dllmain.cpp` 默认调用 `HookCanvasFormats()`；PCOM 解析 Canvas 的 `DllGetClassObject` 时校验 DLL，并在首次创建对象之前安装兼容层。已经加载的 Canvas 也会立即检查。
- `_inlink` / `_outlink` 是图片引用机制，另于像素格式。参考代码有显式解析；本项目只有 `wvs/util.h` 中提到 inlink.cpp 的旧注释，没有对应实现，相关 `Hook_get_unknown` 调用也被注释。提供的 v83 IDB 中 `0x00414ADA` 是资源对象/UOL 解析辅助函数，不能把这个包装函数或旧注释视为已实现现代 Canvas 链接支持。

## 插件实现路径

已在 Canvas 反序列化阶段兼容输入，将新格式转换为旧引擎已经支持的格式，再使用原有 raw canvas / DX8 渲染链路：

1. **257 → 2**：读取小端 ARGB1555，最高位决定 alpha 0/255，各 5 位颜色按 `(v << 3) | (v >> 2)` 扩展为 8 位，输出 BGRA 字节序的 ARGB8888。这样可保留 1555 的颜色精度和透明语义。
2. **517 → 513**：在按 magLevel 算出的存储尺寸上，每个小端 RGB565 样本展开成对应的 16×16 色块。色块数量按各方向向上取整，边缘按存储尺寸裁剪；载荷长度必须匹配。
3. 输入经原生 ZLZ inflator 解码，保留原来的加密 key 和分块处理。转换结果封装成未加密的 zlib stored blocks，使用 key=0 交给原生像素加载函数，继续复用其分块 raw canvas 和 allocator 处理。仅使用客户端自带的解码库，不增加压缩 DLL 依赖。
4. 按实际加载基址加 RVA 安装三个 Hook：Serialize `+0x10128`、压缩整数读取 `+0x115F2`、像素流 `+0x10DC9`。三个 Hook 同一事务安装；校验 PE 时间戳、映像大小及三个入口的指令（含重定位后的 EH 地址），安装时固定模块生命周期。

Serialize Hook 使用线程局部上下文栈，只在当前 Canvas 的格式字段读取完成时归一化 257/517，magLevel 字段独立保留并校验。像素 Hook 只消费声明长度内的原始数据，再提供新的内存流；不依赖 archive rewind。嵌套 Canvas 各自保存上下文，原来的属性、origin 和对象生命周期仍由原函数处理。保存时写出归一化后的原生格式与原 magLevel。

原生 Create 在读取像素之前使用归一化后的格式分配 raw canvas，转换后的像素再交给原生加载函数；无需让 DX8 allocator 原生认识 257、517，也无需修改磁盘 WZ。转换器限制 magLevel 为 0～30（避免 32 位移位溢出），逻辑宽高小于 65536；新格式的压缩输入与像素缓冲区各限制 256 MiB。

### 参考代码的头部解释差异

`wzlibcpp/src/Node.cpp:230` 将第二个压缩整数称为 format2，参考 `getCanvasRaw()` 使用 `format + (format2 << 8)`。但本次分析的原 Canvas Serialize 将两个字段分别作为 **pixelFormat 和 magLevel** 读取，并分别传给 Create；像素流逻辑也用后者进行尺寸右移。

兼容层保留原生协议的独立 magLevel，同时支持下面已由实际资源验证的高位格式头；不能一概认定第二字段必然属于其中一种布局。

### 实际马赛克资源与修正

只读查询本地 `beidou` 数据库确认，角色“我要验牌”（id=1）装备栏 position=4 是物品 **1050480**，来自 `Character.wz/Longcoat/01050480.img/info/iconRaw`（Character2.wz 没有此 IMG）。

该图片的头为 `(format=1, second=1)`，逻辑尺寸 26×31，压缩数据 456 字节，解压得到 **1612 字节**。v83 将 second=1 当作 magLevel，只读取 `ceil(26/2)×ceil(31/2)×2=416` 字节，并按 ARGB4444 解码，导致行宽和颜色解释同时错误，显示条纹。按 `1+(1<<8)=257` 的 ARGB1555 解码全部 806 个像素，可以恢复完整的红色圣诞套装。这证明这份资源采用格式高位编码；它不是像素数据损坏。

最初版本只处理第三字段直接写入 257/517 的资源，漏掉了这种分段格式头。当前兼容层对 `(1,1)`、`(1,2)`、`(2,4)` 比较真实解压长度：匹配原生缩放像素长度时保留原格式和 magLevel；只匹配高位格式的完整像素长度时，重建为对应原生格式、magLevel=0，再加载正确像素。两者长度一致时优先原生处理。`(5,2)` 直接识别为 517，因为格式 5 本身不在 v83 原生白名单中。DXT3 高位格式候选要求宽高为 4 的倍数，避免将原生字节布局误作标准块压缩布局。

例如 `(1,1)` 的真实 26×31 缩放图片若解压为 416 字节，仍按 magLevel=1 原样加载。格式值 513 配 magLevel=4 也继续按原生协议处理，不会被误认成 517。

## 样本与验证边界

原始文件未改动。使用 `/tmp/beidou-canvas-analysis/` 下的 DLL / v83.i64 副本进行 IDA 分析，结束后已关闭数据库，避免占用用户原 IDB。

SHA-256：

```text
Canvas.dll
9a14ea054cbde05ac42838047bf5057ccf6847ef78a8551da2d0f31cfe1fbb73
Gr2D_DX8.dll
ab1c942229af33da04d913ed1157ab322bff0812f7368bcf745d64b98698d34d
```

验证结果：

- `tests/WzCanvasCodecTests.cpp`：macOS Clang + ASan/UBSan，通过全部 65536 个 ARGB1555 位模式、magLevel 0～30 的尺寸计算、517 四色色块及不足 16 像素的边缘、长度和分配上限，以及独立系统 zlib 对压缩流/校验和的验证。
- `tests/CanvasFormatNativeTests.cpp`：交叉编译 Win32 fixture，在 CrossOver 下加载用户提供的原版 PCOM/Canvas/ZLZ DLL。通过格式 1、2、257、513、517、1026 在 magLevel 0/1/2/4 下的重复加载、保存和重新加载；257/517 另测 65×69 逻辑尺寸和 ZLZ 原生生成的加密数据。
- 增加四种分段格式头的加载与保存重载回归；使用 1050480 的真实 iconRaw 解压数据，在原版 Canvas.dll 中验证输出格式为 2、magLevel=0，锁定的 ARGB8888 缓冲区全部 806 个像素与正确解码逐字节一致。
- 原有 DXT3 回归覆盖反序列化和保存重载，不将 DIB 的 Getpixel 当作 DX8 的 DXT3 渲染结果。其他格式检查逻辑尺寸、magLevel、像素格式及角落像素。
- 新 Hook 翻译单元通过 MinGW Win32 的 `-Wall -Wextra -Werror` 编译（排除 Windows GetProcAddress 常规转换的 cast-function-type 告警）。VS 项目已加入源文件；本机未进行完整 MSVC 插件构建。

原版 DLL 集成 fixture 使用仅针对三个已校验入口的测试跳转实现，不链接项目的 MSVC Detours 静态库，也不验证 GetProcAddress 追踪 Hook。尚未验证游戏内 DX8 显示、实际 WZ 文件遍历、资源缓存淘汰或完整 MSVC DLL 的启动；未替换客户端中的 ijl15.dll。
