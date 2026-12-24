# NPC 商店买回

[返回首页](../README.md)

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
