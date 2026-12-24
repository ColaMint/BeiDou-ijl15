# MapleTV 媒体控制与退出修复

[返回首页](../README.md)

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
