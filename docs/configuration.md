# 配置参考

[返回首页](../README.md)

配置文件为 [ezorsia/config.ini](../ezorsia/config.ini)，构建时会复制到输出目录。布尔值应写成 `true` 或 `false`，不要在值末尾添加分号。

## general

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

## optional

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

## debug

| 配置项 | 作用 |
| --- | --- |
| `debug` | 启用异常调用栈、内存快照和文件打开失败追踪，默认关闭 |
| `noPassword` | 解除客户端密码限制，需要同时开启 `debug` |
