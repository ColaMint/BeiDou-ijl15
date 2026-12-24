# ResMan 缓存管理

[返回首页](../README.md)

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
