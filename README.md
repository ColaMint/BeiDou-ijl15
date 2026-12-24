# BeiDou-ijl15

BeiDou v83 客户端插件。项目基于主分支 v1 继续开发，面向 BeiDou/TurtleMS 客户端，包含中文环境适配、分辨率修正、战斗与交互扩展，以及由服务端同步的昼夜和天气系统。

主分支 v2 在部分环境中进入登录界面时会崩溃，因此本分支不再与主分支同步。

## 构建

使用以下 Windows 编译环境：

- Visual Studio 2019，安装“使用 C++ 的桌面开发”工作负载
- Windows 10 SDK
- MSVC v142（VS 2019）C++ x86/x64 生成工具，项目使用 C++17
- Windows PowerShell；MIDL 和 C++ 编译器由上述 SDK 和生成工具提供

编译步骤：

1. 使用 Visual Studio 打开项目根目录下的 `ezorsia.sln`。
2. 将解决方案配置设为 **Release**，解决方案平台设为 **x86**（对应项目平台 `Win32`）。客户端是 32 位程序，不要使用 x64 配置。
3. 在“生成”菜单中选择“生成解决方案”。生成后可在 `out/Release` 目录下找到 `ijl15.dll` 和配置文件。

如使用较新版本的 Visual Studio，请在 Visual Studio Installer 中另外安装 v142 工具集和 Windows 10 SDK，以匹配当前项目配置。

天气模块使用的 WzLib COM 头文件会在预生成事件中通过 MIDL 和 PowerShell 自动生成，不再依赖 Python。构建结果位于：

```text
out/Release/ijl15.dll
out/Release/config.ini
```

`detours.pdb` 缺失产生的 `LNK4099` 只表示 Detours 没有调试符号，不影响 Release DLL 使用。

## 安装

1. 将客户端原有的 `ijl15.dll` 重命名为 `2ijl15.dll`。
2. 将生成的 `out/Release/ijl15.dll` 放入客户端目录。
3. 将 `out/Release/config.ini` 放入同一目录。
4. 天气系统还需要配套的 WZ 资源和服务端天气代码，两端自定义 opcode 必须一致。

DLL 使用固定的 v83 客户端地址，仅适用于本项目对应的 BeiDou 客户端版本。

插件每次启动会清空游戏目录下的 `ijl15.log`。各功能的 Hook 状态统一写入该文件。
开启 `[debug] debug=true` 后，还会记录异常调用栈和内存快照；当 `ZException`
来自文件打开失败时，异常块还会记录同线程最近失败的 `CreateFileA/W` 路径及参数。
调试模式还会在通用收包入口保存最近一包的完整内容，异常块和最终错误弹窗记录中
会打印 opcode、包长、收包线程、距收包的时间及十六进制内容。异常发生在该包处理期间时，
还会打印读取偏移和剩余字节数。平时只保留内存副本，不逐包写日志；同一包触发多次异常时，
十六进制内容仅首次打印，最终错误弹窗会再打印一次。最近一包仅供关联排查，不表示它一定导致异常。
封包副本包含服务端下发的原始业务数据，分享日志前请检查其中的账号或角色信息。

配套服务端支持登录封包故障注入。客户端先开启上述调试开关，再在服务端
`gms-server` 目录运行：

```sh
JAVA_TOOL_OPTIONS="-Dbeidou.debug.malformedLoginPacket=true" make run
```

点击登录时，服务端会在处理账号密码前返回仅包含 opcode `00 00` 的登录响应。
v83 随后的结果字段读取会触发 `ZException(0x26)`；日志应包含
`Packet opcode: 0x0000`、十六进制 `00 00` 和剩余字节数 `remaining=0`。
移除该环境变量并重启服务端即可恢复正常登录。该开关默认关闭。

## 功能

### 客户端与中文环境

- 支持中文输入和中文角色名，并提供两种 IME 修复方案。
- 中文文字资源加载和界面汉化。
- 修复 Eqp、Etc 汉化后崩溃及 Use 汉化后药品无声音的问题。
- 修复中文字符串在物品、技能说明中的换行异常。
- 调整装备提示、有效期文字和日期显示格式。
- 修复滚轮异常、好友申请、学院窗口和气泡提示位置。
- 长快捷键栏移到界面右侧。
- 世界地图扩展并居中，交易中心和部分窗口位置适配宽屏。
- 保存窗口位置，修正 Tooltip 超出游戏窗口的问题。
- 支持高刷新率显示器，修复刷新率高于 60 Hz 时客户端无法启动。
- 默认启用 d3d8to9 兼容补丁，无需配置项。
- Wine 下选择角色崩溃修复。开启后服务端无法取得客户端的正确 MAC 地址。

### 界面与数值

- 自定义分辨率、登录框布局、窗口模式和启动 Logo。
- Boss HP 百分比显示。
- 物理攻击、魔攻/魔防、命中、回避、移动、跳跃和实际输出上限调整。
- 物理伤害计算始终查询 `4111002` 和 `14111000`，使用等级较高的影分身技能数据；同级时沿用职业选择规则。两种技能均未学时跳过本次分身追加伤害，避免读取第 0 级记录。此修正直接启用，无需配置，启动日志标记为 `[ShadowPartner]`。
- 爬绳速度固定倍率或随移动速度自适应。
- HP/MP 警报设置与服务端双向同步：客户端保存时上报，服务端也可下发恢复。
- 可配置拍卖行最低价、最高价和未税价格显示。

### 可选玩法调整

- Tubi 连续操作机制。
- 允许重复发言并调整发言间隔。
- 弓手、标飞近身攻击时不挥拳。
- 允许丢弃现金道具、忽略装备性别限制。
- 自由分配技能点、攻击不停和对话文字立即显示。
- 宽或高超过可配置阈值的大型宠物显示在角色、怪物和掉落物后面。
- 调试模式下可解除客户端密码限制，仍需服务端配合。

## NPC 商店买回

客户端插件支持在 NPC 商店中显示“买回”标签。玩家出售给 NPC 的物品会由服务端在当前在线会话内保存，并可在任意 NPC 商店按出售时实际获得的金币原额买回。服务端默认按角色保留最近 30 条记录，换频道不会丢失，登出后清空。

买回列表复用客户端原生 NPC 商店界面，因此物品图标、名称、价格、提示框和滚动列表均由客户端原生逻辑显示。客户端与服务端使用以下协议：

- `NPC_SHOP (0x3D)` mode `4`：显示买回列表。
- `NPC_SHOP (0x3D)` mode `5`：返回 NPC 原商品列表。
- `NPC_SHOP (0x3D)` mode `0`：买回模式下购买所选记录。
- `SHOP_BUYBACK_MODE (0x168)`：服务端同步当前标签和是否存在买回记录。
- `OPEN_NPC_SHOP (0x131)`：承载普通商品或买回列表。

按钮需要在 `UI.wz` 中添加两张 `45×15 RGBA` 图片：

```text
UIWindow.img/Shop/TabBuy/enabled/4   <- ButtonEnabled.png
UIWindow.img/Shop/TabBuy/disabled/4  <- ButtonDisabled.png
```

该功能必须搭配包含 `SoldItemStorage`、买回封包和 NPC 商店处理逻辑的 TurtleMS 服务端使用；客户端和服务端的 opcode 必须保持一致。

## 天气与昼夜

天气状态由服务端管理，通过 `0x373D` 封包同步；客户端只负责渲染和本地平滑过渡。进入地图会立即同步，在线期间服务端也会定时校准。

当前支持九种天气：

- 晴天 `CLEAR`
- 下雨 `RAIN`
- 下雪 `SNOW`
- 阴天 `OVERCAST`
- 暴雨 `STORM`
- 暴雪 `BLIZZARD`
- 落叶 `LEAVES`
- 花瓣 `BLOSSOM`
- 沙尘暴 `SANDSTORM`

已接入的表现包括：

- 服务端统一昼夜时钟、黎明和黄昏渐变。
- 按区域设置夜间色调和天气权重。
- 云层、雨雪、花瓣、落叶、沙尘、暴雪雾层和沙尘天空。
- 暴雨闪电和雨后彩虹，多客户端按服务端种子同步节奏。
- 风向和粒子横向漂移。
- 雨声、风声等循环环境音。
- 路灯、灯光渐变及场景局部照明。
- 雨滴飞溅、水洼及逐渐干燥。
- 积雪、落叶、花瓣堆积和脚印。
- 积雪达到一定程度后的湿滑移动效果。

植被、树木、绳索和吊挂物摇摆的实现仍保留在代码中，但当前三个启用调用点已注释，因此本版本不会显示摇摆效果。

`weatherSystem=false` 会关闭整个客户端天气系统：不安装天气、昼夜、地面效果、环境音和路灯相关 hook，收到 `WEATHER_SYNC` / `LAMP_PREVIEW` 也会直接丢弃，不更新客户端天气状态。

### 服务端依赖

天气功能需要配套的 TurtleMS 服务端实现：

- `WEATHER_SYNC`：`0x373D`
- `LAMP_PREVIEW`：`0x373F`
- HP/MP 警报同步：`0x1000`

服务端会每分钟广播状态，并约每 15 分钟按区域重新抽取天气。昼夜完整循环为现实时间 4 小时。GM 强制天气或时间期间会暂停相应的自动状态，超时后恢复。

## 配置

配置文件为 [ezorsia/config.ini](ezorsia/config.ini)，构建时会复制到输出目录。布尔值应写成 `true` 或 `false`，不要在值末尾添加分号。

### general

| 配置项 | 作用 |
| --- | --- |
| `imeType` | 中文输入修复方案，支持 `0` 和 `1` |
| `width` / `height` | 游戏分辨率 |
| `ServerIP_Address` / `serverIP_Port` | 服务端地址和端口 |
| `SwitchChinese` | 加载中文文字替换 |
| `MsgAmount` | 右下角消息显示数量 |
| `EzorsiaV2WzIncluded` | UI.wz 是否包含 Ezorsia v2 资源 |
| `CustomLoginFrame` | 是否使用分辨率对应的登录框资源 |
| `bigLoginFrame` | 是否按大登录框布局界面 |
| `WindowedMode` | 强制窗口模式 |
| `RemoveLogos` | 跳过启动 Logo |
| `UseVirtuProtect` | 写入客户端内存前是否调整页面保护 |
| `fixWine` | 修复 Wine 下选择角色崩溃 |

### optional

| 配置项 | 作用 |
| --- | --- |
| `setDamageCap` | 物理攻击面板上限 |
| `setMAtkCap` | 魔攻/魔防面板上限 |
| `setAccCap` / `setAvdCap` | 命中和回避上限 |
| `setAtkOutCap` | 实际输出上限 |
| `speedMovementCap` / `jumpCap` | 移动和跳跃上限 |
| `climbSpeedAuto` / `climbSpeed` | 爬绳速度模式和基础倍率 |
| `useTubi` | 连续操作机制 |
| `ownLoginFrame` / `ownCashShopFrame` | 使用自行修改的登录/商城背景 |
| `talkRepeat` / `talkTime` | 重复发言和发言间隔 |
| `closeRangeShooting` | 远程职业近身不挥拳 |
| `dropCashItem` | 允许丢弃现金道具 |
| `ignoreGender` | 忽略装备性别限制 |
| `freeSPAllocation` | 自由分配技能点 |
| `nonStopAttack` | 攻击不停 |
| `instantTextDisplay` | 对话文字立即显示 |
| `largePetBehindEntities` / `largePetSizeThreshold` | 将宽或高超过阈值（默认 100 像素）的宠物动作层放到角色、怪物和掉落物后面 |
| `petEquipMaskGuard` | 拦截超出 v83 宠物装备 128 位适配掩码的下标，防止栈越界写入，默认开启 |
| `auctionMinPrice` / `auctionMaxPrice` | 拍卖行价格范围 |
| `auctionTaxFree` | 拍卖行显示卖家未税标价 |
| `weatherSystem` | 天气系统总开关；关闭时不注入天气/昼夜逻辑，也不处理天气同步封包，默认关闭 |
| `resManCacheExpiry` | 将 ResMan 的无限缓存改为有限时间，默认开启 |
| `resManRetainTimeMs` | 序列化对象缓存保留时间，默认 60000 毫秒 |
| `resManNameSpaceCacheTimeMs` | namespace/reparse 缓存保留时间，默认 60000 毫秒 |
| `nameSpaceStreaming` | 禁止 NameSpace.dll 整文件映射 WZ，改用其内置流式读取回退路径，默认开启 |
| `nameSpaceStreamingReadAheadKiB` | 流式回退的小读预取窗口，默认 32 KiB；设为 0 可关闭预取 |
| `nameSpaceStreamingSmallFileCacheMiB` | 允许自适应整文件缓存的 WZ 大小上限，默认 16 MiB；设为 0 可关闭 |
| `fixRefreshRate` | 修复高刷新率显示器启动失败，默认关闭 |
| `disableMapleTVMedia` | 禁用 MapleTV 的 SWF 下载和渲染，默认开启 |
| `skipMissingSounds` | 声音资源不存在或类型错误时静默跳过，避免 `PlaySE` 抛出 `E_POINTER`，默认开启 |

### debug

| 配置项 | 作用 |
| --- | --- |
| `debug` | 启用异常调用栈、内存快照和文件打开失败追踪，默认关闭 |
| `noPassword` | 解除客户端密码限制，需要同时开启 `debug` |

### ResMan 缓存测试

v83 客户端原本调用 `SetResManParam(0x11, -1, -1)`，启用资源对象缓存和
namespace/reparse 缓存，但不按时间淘汰。本插件在 ResMan 初始化完成后再次调用该方法，
将两类缓存的保留时间改为配置值。即使 `config.ini` 不存在或没有写这三个配置项，也会使用：

```ini
resManCacheExpiry=true
resManRetainTimeMs=60000
resManNameSpaceCacheTimeMs=60000
```

启动后可在 `ijl15.log` 中确认安装和调用结果。只有开启 `[debug] debug=true` 时，
才会在 ResMan 初始化结果后附加详细的 `Memory snapshot`：

```text
[ResManCache] hook=OK retain=60000 ms namespace=60000 ms
[ResManCache] object=0x........ param=0x11 retain=60000 ms namespace=60000 ms HRESULT=0x00000000
```

`HRESULT=0x00000000` 表示参数修改成功。到期项没有后台线程主动清理，而是在后续
`GetObject` 请求中检查并淘汰。释放后的内存也可能继续保留在进程 heap 中，因此应观察
长时间运行时内存是否趋于稳定，不能只以任务管理器中的工作集是否立即下降来判断效果。
设置 `resManCacheExpiry=false` 可恢复客户端原有的无限保留参数。

### 编号 WZ 自动挂载

插件在资源初始化完成后自动扫描**游戏 EXE 所在目录**，将文件名末尾的数字去掉，
挂载到对应的已有资源命名空间。该功能始终启用，无需配置开关或 mount 规则，
也不受 `resManCacheExpiry` 或 `nameSpaceStreaming` 开关影响。

例如：

| 文件 | 游戏中的资源目录 |
| --- | --- |
| `Character2.wz`、`Character10.wz` | `Character` |
| `Mob1.wz`、`Mob2.wz` | `Mob` |
| `Map3.wz` | `Map` |

原来的 `Character.wz` 等主包继续加载。分包内部保持主包的相对结构，例如
`Character2.wz/Cap/01008150.img`，游戏仍通过 `Character/Cap/01008150.img` 访问。
同名目录用于合并查找；相同路径的 IMG 以编号较大的分包优先，未提供的 IMG 回退到
其他分包或原包。覆盖以完整 IMG 为单位，不将两个同名 IMG 的内部属性逐项合并。

仅识别**末尾连续数字**，按数值排序（2 在 10 之前），扩展名和主包匹配不区分大小写；
前导零按相同数值处理，同号时按文件名确定顺序。必须存在对应的无编号 `.wz` 文件，
且该资源目录已由客户端挂载；`CharacterExtra.wz`、`Character2Copy.wz` 不符合此命名规则。
扫描不递归进入子目录。

这项功能不会拆分、重写或压缩 WZ 文件。各分包必须使用兼容的 v83 格式，并小于
2 GiB；达到 2 GiB 的额外包会记录并跳过。原主包也应保持在 2 GiB 以下。
当前已超过限制的 `Character.wz` 仍需要恢复备份或重新拆分，单纯增加编号分包不会
修复旧文件的高偏移问题。

日志可查看扫描、挂载结果和失败阶段：

```text
[WzAutoMount] hook=OK mode=numbered-packages
[WzAutoMount] parentLookup=OK offset=0x762C protectRestored=1 cacheFlushed=1
[WzAutoMount] directoryEnum=OK offset=0x28CB protectRestored=1
[WzAutoMount] file=Character2.wz target=Character stage=mount priority=-1 HRESULT=0x00000000
[WzAutoMount] mounted=1 candidates=1
```

挂载使用客户端资源初始化时保存在 `0x00BF14A4` 的原始命名空间节点，并与原流程一样
通过独立的 `NameSpace#Package` 包装层接入。旧引擎在第二次挂载时通过普通资源查询
`..` 检查上级，可能误入已挂载的包并以 `0x80030002` 失败。插件校验原版 DLL 指令后，
仅在自动挂载的父级检查期间改用真实上级接口；到达顶层时按原循环要求保留稳定对象标识。
其他资源查询沿用原行为。子目录枚举也会合并各包本地条目并去重，避免只列出最高优先级包。
这两处运行时修正不会修改磁盘上的 `NameSpace.dll`；不匹配的版本会记录 `UNSUPPORTED`
并跳过自动挂载。日志中的 `create-wrapper`、`mount-wrapper` 和 `mount` 分别表示包装层
创建、包装层内部挂载及最终挂载阶段。

### WZ 图片格式兼容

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
长度不合法时返回加载失败。分析依据及验证范围见 [WZ_CANVAS_FORMAT_ANALYSIS.md](WZ_CANVAS_FORMAT_ANALYSIS.md)。

### NameSpace 流式读取测试

`NameSpace.dll` 默认会尝试使用 `MapViewOfFile` 将整个 WZ 映射到进程虚拟地址空间。
开启 `nameSpaceStreaming` 后，插件只拒绝该 DLL 发出的零长度整文件映射请求，使其进入
原有的文件流读取回退路径；其他 DLL 的映射和显式指定长度的映射不受影响。即使
`config.ini` 不存在或没有该配置项，也默认启用：

```ini
nameSpaceStreaming=true
nameSpaceStreamingReadAheadKiB=32
nameSpaceStreamingSmallFileCacheMiB=16
```

启动后可在 `ijl15.log` 中确认 Hook 和回退次数：

```text
[NameSpaceStreaming] hook=OK mode=whole-file-map-fallback readAhead=32 KiB smallFileCache=16 MiB
[NameSpaceStreaming] fallback #1 caller=NameSpace.dll+0x........ mapping=0x........ offset=0x0000000000000000
[NameSpaceStreaming] stats phase=InitializeResMan elapsedMs=... fallback=15 logicalCalls=... logicalBytes=... cacheHits=... backendCalls=... backendBytes=...
[NameSpaceStreaming] stats phase=CLogin::Init elapsedMs=... fallback=... logicalCalls=... logicalBytes=... cacheHits=... backendCalls=... backendBytes=...
[NameSpaceStreaming] file phase=CLogin::Init name=UI.wz logicalCalls=... backendCalls=... backendBytes=...
```

ResMan 初始化后的 `Memory snapshot` 中，`mapped` 应当由约 1076 MiB 降到接近初始化前
水平。DLL 自带的回退会为每次小读同步调用 `SetFilePointer`/`ReadFile`；预取窗口会把
相邻的小读合并，且每个打开的 WZ 只保留一个窗口。Hook 同时维护逻辑文件位置，让 DLL
反复执行的零偏移 `FILE_CURRENT` 查询不再进入内核，并只在缓存未命中时同步实际文件
位置。受管句柄的 seek 也只移动逻辑位置，直到缓存未命中时才同步到底层句柄。
`cacheHits`、`backendCalls`、`virtualPositionQueries`、`virtualSeeks` 与 `physicalSeeks` 可用于
判断实际收益。设置 `nameSpaceStreaming=false` 可恢复 `NameSpace.dll` 原来的整文件映射
行为；后续的 `file` 行会按 WZ 文件给出同一组累计指标。小文件只有在累计窗口读取超过
文件大小两倍后才晋升为整文件缓存。预取值最大限制为 4096 KiB，小文件上限最大为
128 MiB。

### 禁用 MapleTV 媒体

`GR2D_DX8.dll` 使用 `WzFlashRenderer.dll` 播放主城 MapleTV 大屏的 SWF 媒体，客户端的
`CMapleTVMan` 会通过 FTP 把媒体列表和 `*.swf` 下载到用户目录下的
`Nexon\\MapleStory\\MapleTV`。默认启用 `disableMapleTVMedia` 后，插件会让 MapleTV 的
FTP 连接入口按客户端原有的失败路径结束，因此不会下载媒体列表或 SWF；同时屏蔽
`RenderFlash`，避免没有媒体对象时在 `WzFlashRenderer.dll+0x1298` 重复触发访问异常。
下载入口会校验已知 v83 客户端的代码，不匹配的客户端版本不会被修改。

插件还会在解析 `WzFlashRenderer.dll` 的 `ReleaseFlash` 导出时，校验并移除
`GR2D_DX8.dll+0x35F0` 的重复清理调用。原流程连续两次清理同一个 Flash 模块，
第一次 `FreeLibrary` 卸载模块后，第二次可能跳到已释放的 `ReleaseFlash` 地址，
导致退出时触发执行访问异常。补丁保留第一次清理，并按 DLL 实际加载基址定位，
不匹配的指令不会被修改。此退出修复不受 `disableMapleTVMedia` 开关影响。
启动日志中的 `[FlashCleanup] exportHook=OK` 表示导出追踪已安装；随后出现
`[FlashCleanup] duplicateCall=REMOVED offset=0x35F0 protectRestored=1 cacheFlushed=1`
表示修复已应用。

### 宠物装备掩码越界保护

v83 的 `CItemInfo::EQUIPITEM::IsItemSuitedForPet` 使用 `petID % 1000`
作为栈上 `UINT128` 的位下标，没有检查是否小于 128。新宠物 `5000470`
产生下标 470，写入对象外第 14 个 DWORD 的 `0x200` 位。在此次现金槽 14 的
`1802048` 装备检查中，这将返回地址 `0x0077E97B` 改为 `0x0077EB7B`，
随后把指令中间的字节当成特权指令执行，产生 `0xC0000096`。

默认启用 `[optional] petEquipMaskGuard=true` 后，插件在该检查入口拒绝超出
掩码容量的宠物下标，走原有的装备不适用路径，避免越界写入。合法下标继续调用
原函数。此修正不扩展适配列表，也不直接修改服务端背包数据；新宠物专属装备的
完整支持仍需要扩展旧版掩码机制。启动日志应出现
`[PetEquipGuard] guard=OK maskBits=128`。
入口指令不匹配的客户端不会安装此 Hook。设为 `false` 可恢复原行为。

### 缺失音效保护

`CSoundMan::PlaySE` 原本会在 WZ 路径没有解析到 `IWzSound` 时主动抛出
`E_POINTER (0x80004003)`。默认启用 `skipMissingSounds` 后，该空对象分支会沿用客户端
已有的“无声音句柄”返回语义，直接返回 `0`，不再产生异常。有效的声音对象仍按原路径
播放。补丁会校验已知 v83 客户端的完整空指针分支，不匹配的客户端版本不会被修改。

## 高版本披风独立特效

支持 `1102097–1103241` 范围内本次迁移的 301 件独立特效披风，名单见
`ezorsia/equip_effect_ids.inc`。普通披风仍由客户端原有的装备动画绘制。
需要同时安装配套的 `Character.wz`、`Effect.wz` 和 `String.wz`；商城还需要
配套的 `Etc.wz`。WZ 二进制资源不随本仓库分发。

### 新旧 WZ 格式

旧版 `Effect/ItemEff.img` 存在数字分组、直接帧序列和特殊分支等不同结构，例如
`1112001/0/0`、`2022108/0`、`2270002/fail/0`，分别由原客户端相应逻辑消费。
高版本披风将装备本体和独立循环的特效分开：本体位于
`Character/Cape/<八位道具ID>.img`，独立特效采用以下结构：

```text
Effect/ItemEff.img/<道具ID>/effect/
  pos, z, fixed                 可选的通用参数
  default/                      未匹配指定动作时使用的动画
    0, 1, 2, ...                Canvas 帧，与角色动作帧数独立
      origin                   帧的绘制原点，Vector
      delay                    本帧持续时间，毫秒
      a0, a1, z0, z1           可选的透明度、缩放参数
  stand1/, walk1/, proneStab/   指定角色动作的动画
  ladder/, rope/               攀爬动画
  backDefault/                 背向姿态的备用动画
```

实际节点随道具不同，并非每件装备都有以上全部动作。动作节点也可以设置
`pos`、`z`、`fixed`，覆盖 `effect` 上的通用参数。高版本资源还可能使用
`_inlink`、`_outlink` 引用其他帧或分片 `_Canvas` 中的图片，以及旧版不支持的
Canvas 像素格式。仅复制看到的图片节点，可能丢失真实图片、原点或播放时长。

### 本次资源转换

1. 从 `Cape_000.wz` 覆盖范围内实际存在的 830 个披风 IMG 到旧
   `Character.wz/Cape`，同步导出服务端装备 XML，避免沿用旧移植数据中的角色帧动画。
2. 将 301 件独立特效写入新增的 `Effect/EquipEff.img/<道具ID>/effect`。
   保留旧 `ItemEff.img` 的原始结构，避免与旧解析规则混用。以 CMS 230 预览元数据快照
   恢复原点、帧时长、挂载参数和动作别名，将共享动作展开为连续编号的 Canvas 帧。
   原资源 5,857 个非空图片帧均有对应引用，展开后共 18,923 个动作帧条目。
3. 解析 `_inlink`、`_outlink` 和本地分片引用，内联真实像素并移除 Canvas 链接。
   本地缺少的小帧使用迁移报告中保存的参考图片；元数据明确表示的空帧保留透明占位。
   无法解析的非空帧会中止迁移。
4. 保留 v83 可读的像素格式；不兼容格式解码后转为格式 `2`（BGRA8888）并重新压缩。
   本次实际转换了 80 个格式 `2050` 的画布。这是离线资源转换，运行时没有新增通用
   `2050` 解码器。写入时还规避所用 WZ 库的长 ASCII 字符串长度标记兼容问题。
5. 从新版 `String.wz/Eqp.img/Eqp/Cape` 覆盖 822 个有效名称及描述节点。
   源数据缺失或名称为空的 13 件保留旧数据，不补造名称。客户端 WZ 与服务端 XML
   同步生成；迁移脚本校验属性、像素及未修改 IMG 的原始字节，并保存备份和报告。

源 String 缺失或空名的 ID 为：`1102490`、`1102493`、`1102613`、`1102614`、
`1102878`、`1102879`、`1102880`、`1102881`、`1102882`、`1102883`、
`1102952`（空名）、`1103073`、`1103116`。其中 6 件保留了已有名称，另 7 件仍缺名。

商城根据 `Category.img` 的“装备 → 披风”分类，使用 `211` 前缀的商品 SN。
本次新增 323 条商品、恢复 5 条已有商品的上架状态，其余已有商品条款保持不变；
新增商品为 888 点、9,999 天、数量 1。最终范围内有有效装备与双端名称的 899 件可上架。
缺装备或缺有效名称的道具跳过，范围外商品保持原样。

### 客户端播放与挂载

`EquipEffectHook.cpp` 在角色更新时选择同名动作；攀爬动作未命中时先尝试
`backDefault`，最后回退到 `default`。按本次 CMS 230 元数据，`backDefault`
用于背向姿态；不会与 `default` 无条件同时播放。不同角色动作解析到同一序列时
继续当前循环，只有序列变化才重新创建图层，因此走路不会按角色步频加速翅膀。

`pos=0` 绑定角色身体原点，`pos=1` 绑定角色脸部原点，两者均包含角色在坐骑上的
偏移；特效不会挂到坐骑或地面控制点。图层使用角色相对层级，跟随角色翻转、显示状态、
颜色与透明度；`fixed` 可固定翻转。角色销毁、换装和变身时会释放或隐藏对应特效。

创建图层及插入帧参数显式使用 `VT_I4`，匹配旧版 Gr2D 对参数类型的要求，避免
`VT_EMPTY` 创建失败或 `VT_INT` 使帧时长变成无限期而停在第一帧。动画由独立图层
按每帧 `delay` 循环。优先读取 `EquipEff.img`，兼容回退只接受 `ItemEff.img` 中
明确存在的现代 `/effect` 树。运行日志保留安装状态和限频错误，不输出逐帧、逐动作诊断。

配套 TurtleMS 服务端将披风 String 分类判断扩展到完整的 `110xxxx`，否则
`1103241` 等道具即使已有 XML，也会因名称查询失败被命令判为不存在。
这项 Java 修改需要重新构建服务端；单独替换 XML 并重启旧程序不会更新代码。

### 资源维护工具

`tools/migrate_cape_range.py` 执行装备、特效、String 及服务端 XML 的成套迁移；
依赖 `wz-python` 和带 Pillow 的 Python 环境。`--cape-dir` 下需要源 WZ、
`wz-python`、`Cape.wz` 及其分片；`--report-dir` 必须已有本次核实的
`inventory.json`、`effect_metadata/`、`reference_small_frames.json` 和参考图片目录，
脚本不会自动获取这些快照。备份、验证结果和输出写入报告目录中的新运行子目录。

```sh
"$CAPE_DIR/.venv/bin/python" tools/migrate_cape_range.py \
  --cape-dir "$CAPE_DIR" --client-dir "$CLIENT_WZ_DIR" \
  --server-wz "$SERVER_WZ_DIR" --report-dir "$MIGRATION_REPORT_DIR"

"$CAPE_DIR/.venv/bin/python" tools/add_cape_commodities.py \
  --cape-dir "$CAPE_DIR" --client-dir "$CLIENT_WZ_DIR" \
  --server-wz "$SERVER_WZ_DIR"
```

以上变量分别指向源资源目录、客户端 WZ 目录、服务端 `gms-server/wz` 和已有迁移快照目录。
商城工具根据当前装备和 String 筛选条目，修改 `Etc.wz/Commodity.img` 后导出
`Etc.wz/Commodity.img.xml`，保存备份并验证已有记录和 SN 唯一性。
工具会实际写入指定目录，维护时须使用相互匹配的客户端资源、服务端 XML 和元数据快照。

## 推荐服务端

- 当前天气、灯光和 HP/MP 同步：TurtleMS Server `gms-server`
- 原始 BeiDou 服务端：https://github.com/SleepNap/BeiDou

## 近期更新

- 支持高版本披风的独立动作特效，迁移装备、String、商城及配套服务端 XML。
- 加入服务端同步的区域天气和昼夜系统。
- 加入路灯、地面积累、环境音、风力、闪电和彩虹效果。
- 统一自定义服务端封包分发，避免登录阶段错误路由。
- 加入 HP/MP 警报收发同步。
- 修复 Wine 选择角色崩溃。
- 修复高刷新率显示器启动失败。
- 增加拍卖行价格上下限和未税价格显示。
- 增加攻击不停、自由分配技能点和对话文字速显。
