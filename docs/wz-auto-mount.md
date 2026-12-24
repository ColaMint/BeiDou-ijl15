# 编号 WZ 自动挂载

[返回首页](../README.md)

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
