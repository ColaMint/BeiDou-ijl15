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

启动后可在游戏目录下的 `ijl15.log` 查看 Hook 状态；详细排查方法见[日志与异常排查](docs/debugging.md)。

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
- 修正影分身技能选择和未学习时的伤害处理，详见[影分身伤害修正](docs/shadow-partner.md)。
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

### 资源与角色表现

- 支持 NPC 商店买回和服务端同步的天气、昼夜系统。
- 支持高版本披风按角色动作选择特效，并独立循环播放。
- 支持编号 WZ 自动挂载、资源缓存管理和流式读取。
- 提供 Canvas 格式适配、宠物装备掩码保护和缺失音效保护。

## 配置

配置文件为 [ezorsia/config.ini](ezorsia/config.ini)，构建时复制到输出目录。布尔值使用 `true` 或 `false`。完整配置项见[配置参考](docs/configuration.md)。

## 功能文档

| 文档 | 内容 |
| --- | --- |
| [配置参考](docs/configuration.md) | `general`、`optional`、`debug` 配置项 |
| [日志与异常排查](docs/debugging.md) | Hook 状态、异常日志、封包诊断与登录故障注入 |
| [NPC 商店买回](docs/npc-shop-buyback.md) | 使用规则、UI 资源与服务端协议 |
| [天气与昼夜](docs/weather.md) | 天气表现、昼夜同步与服务端依赖 |
| [高版本披风独立特效](docs/equipment-effects.md) | EquipEff 格式、播放挂载、资源转换和维护工具 |
| [影分身伤害修正](docs/shadow-partner.md) | 技能等级选择与零级记录保护 |
| [ResMan 缓存管理](docs/resman-cache.md) | 缓存有效期、配置与内存观察 |
| [编号 WZ 自动挂载](docs/wz-auto-mount.md) | 分包命名、资源覆盖与挂载日志 |
| [WZ 图片格式兼容](docs/wz-canvas.md) | Canvas 格式转换、尺寸规则与校验 |
| [NameSpace 流式读取](docs/namespace-streaming.md) | 映射回退、预取、小文件缓存与统计 |
| [MapleTV 媒体控制与退出修复](docs/mapletv.md) | 媒体下载、渲染开关与模块清理 |
| [宠物装备掩码保护](docs/pet-equipment-guard.md) | 下标越界保护与适用范围 |
| [缺失音效保护](docs/missing-sound-guard.md) | 声音资源缺失时的处理 |

## 推荐服务端

- 当前天气、灯光和 HP/MP 同步：TurtleMS Server `gms-server`
- 原始 BeiDou 服务端：https://github.com/SleepNap/BeiDou
