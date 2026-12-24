# NameSpace 流式读取

[返回首页](../README.md)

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
