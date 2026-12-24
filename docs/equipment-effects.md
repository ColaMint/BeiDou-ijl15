# 高版本披风独立特效

[返回首页](../README.md)

支持 `1102097–1103241` 范围内本次迁移的 301 件独立特效披风，名单见
[ezorsia/equip_effect_ids.inc](../ezorsia/equip_effect_ids.inc)。普通披风仍由客户端原有的装备动画绘制。
需要同时安装配套的 `Character.wz`、`Effect.wz` 和 `String.wz`；商城还需要
配套的 `Etc.wz`。WZ 二进制资源不随本仓库分发。

## 装备特效 WZ 格式

披风将装备本体和独立循环的特效分开：本体位于
`Character/Cape/<八位道具ID>.img`，独立特效采用以下结构：

```text
Effect/EquipEff/<道具ID>.img/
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
`pos`、`z`、`fixed`，覆盖 IMG 根节点上的通用参数。高版本资源还可能使用
`_inlink`、`_outlink` 引用其他帧或分片 `_Canvas` 中的图片，以及需要转换的
Canvas 像素格式。仅复制看到的图片节点，可能丢失真实图片、原点或播放时长。

## 本次资源转换

1. 从 `Cape_000.wz` 覆盖范围内实际存在的 830 个披风 IMG 到客户端
   `Character.wz/Cape`，同步导出服务端装备 XML。
2. 将 301 件独立特效写入 `Effect/EquipEff/<道具ID>.img`，动作和通用参数直接位于 IMG 根节点。
   每件装备单独一个 IMG，按装备按需读取。以 CMS 230 预览元数据快照
   恢复原点、帧时长、挂载参数和动作别名，将共享动作展开为连续编号的 Canvas 帧。
   原资源 5,857 个非空图片帧均有对应引用，展开后共 18,923 个动作帧条目。
3. 解析 `_inlink`、`_outlink` 和本地分片引用，内联真实像素并移除 Canvas 链接。
   本地缺少的小帧使用迁移报告中保存的参考图片；元数据明确表示的空帧保留透明占位。
   无法解析的非空帧会中止迁移。
4. 保留 v83 可读的像素格式；不兼容格式解码后转为格式 `2`（BGRA8888）并重新压缩。
   本次实际转换了 80 个格式 `2050` 的画布。这是离线资源转换，运行时没有新增通用
   `2050` 解码器。写入时还规避所用 WZ 库的长 ASCII 字符串长度标记兼容问题。
5. 从新版 `String.wz/Eqp.img/Eqp/Cape` 覆盖 822 个有效名称及描述节点。
   源数据缺失或名称为空的 13 件不覆盖对应条目，不补造名称。客户端 WZ 与服务端 XML
   同步生成；迁移脚本校验属性、像素及未修改 IMG 的原始字节，并保存备份和报告。

源 String 缺失或空名的 ID 为：`1102490`、`1102493`、`1102613`、`1102614`、
`1102878`、`1102879`、`1102880`、`1102881`、`1102882`、`1102883`、
`1102952`（空名）、`1103073`、`1103116`。其中 6 件保留了已有名称，另 7 件仍缺名。

商城根据 `Category.img` 的“装备 → 披风”分类，使用 `211` 前缀的商品 SN。
本次新增 323 条商品、恢复 5 条已有商品的上架状态，其余已有商品条款保持不变；
新增商品为 888 点、9,999 天、数量 1。最终范围内有有效装备与双端名称的 899 件可上架。
缺装备或缺有效名称的道具跳过，范围外商品保持原样。

当前客户端资源目录如下，每件装备的 IMG 根节点直接包含动作和通用参数，按装备按需读取：

```text
Effect.wz/
  EquipEff/
    1102097.img/
      default/0, 1, ...
    1103241.img/
      default/0, 1, ...
      ladder/0, 1, ...
      rope/0, 1, ...
```

服务端对应 `wz/Effect.wz/EquipEff/<道具ID>.img.xml`，IMG 名称使用未补零的道具 ID。
动作节点的 `pos/z/fixed` 优先于 IMG 根节点的同名通用参数。

## 客户端播放与挂载

[EquipEffectHook.cpp](../ezorsia/EquipEffectHook.cpp) 在角色更新时选择同名动作；攀爬动作未命中时先尝试
`backDefault`，最后回退到 `default`。按本次 CMS 230 元数据，`backDefault`
用于背向姿态；不会与 `default` 无条件同时播放。不同角色动作解析到同一序列时
继续当前循环，只有序列变化才重新创建图层，因此走路不会按角色步频加速翅膀。

`pos=0` 绑定角色身体原点，`pos=1` 绑定角色脸部原点，两者均包含角色在坐骑上的
偏移；特效不会挂到坐骑或地面控制点。图层使用角色相对层级，跟随角色翻转、显示状态、
颜色与透明度；`fixed` 可固定翻转。角色销毁、换装和变身时会释放或隐藏对应特效。

创建图层及插入帧参数显式使用 `VT_I4`，匹配 v83 Gr2D 对参数类型的要求，避免
`VT_EMPTY` 创建失败或 `VT_INT` 使帧时长变成无限期而停在第一帧。动画由独立图层
按每帧 `delay` 循环，仅按需读取 `EquipEff/<道具ID>.img`。运行日志保留安装状态和限频错误，不输出逐帧、逐动作诊断。

配套 TurtleMS 服务端将披风 String 分类判断扩展到完整的 `110xxxx`，否则
`1103241` 等道具即使已有 XML，也会因名称查询失败被命令判为不存在。
这项 Java 修改需要重新构建服务端；单独替换 XML 并重启旧程序不会更新代码。

## 资源维护工具

[tools/migrate_cape_range.py](../tools/migrate_cape_range.py) 执行装备、特效、String 及服务端 XML 的成套迁移；
依赖 `wz-python` 和带 Pillow 的 Python 环境。`--cape-dir` 下需要源 WZ、
`wz-python`、`Cape.wz` 及其分片；`--report-dir` 必须已有本次核实的
`inventory.json`、`effect_metadata/`、`reference_small_frames.json` 和参考图片目录，
脚本不会自动获取这些快照。备份、验证结果和输出写入报告目录中的新运行子目录。

以下命令从项目根目录执行：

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
