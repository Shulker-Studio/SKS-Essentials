# SKS-Essentials

> SKS Essentials — Shulker Studio Suite (SKS)

Shulker Studio Suite（SKS）基础生存指令插件：提供统一传送点（`/home`、`/warp`、`/spawn`）、玩家传送（`/tpa`）、返回（`/back`）、异步安全随机传送（`/rtp`）、昵称（`/nick`）、自杀（`/suicide` / `/die`）与原生分页表单交互。

当前版本：**`v0.1.0`**（[Releases](https://github.com/Shulker-Studio/SKS-Essentials/releases)）｜适用环境：**Windows x64 Server · LeviLamina `26.60.*`**

## 核心功能

- **统一传送点模型（`sks_ess_waypoints`）**：整合主城出生点（`ID:1`，受保护）、公共地标（`2..999`，满后平滑溢入 `1000+`）与个人家（`1000+`），支持 `[ID:<id>] <name>` 展示、原地改名与 $O(1)$ 内存索引。
- **双重载零冲突指令**：`/home` 与 `/warp` 采用严格 Action 模式并提供 `<id: int>` / `<name: string>` 双重载，不限制 `#` 开头与纯数字名称。
- **自研 `TeleportEngine`**：内置热身/冷却、断线/崩溃回滚（`sks_ess_tp_rollbacks`）、摔落保护与对齐 `TeleportSystem` 的异步安全 `/rtp`（带 ActionBar 加载进度提示）。
- **高频生存工具**：`/tpa`（可选 `ModalForm` 一键同意/拒绝）、`/back`（死亡点/传送起点往返 + 虚空保护）、`/nick` 与 `/suicide`（别名 `/die`），内置 `zh_CN` / `en_US` 语言文件。
- **公开契约（`sks-essentials-api`）**：纯头文件导出 `IEssentialsService` 与 `PreTeleportEvent`。

## 依赖

- 必需：`LeviLamina 26.60.*`、`SKS-Core ^0.1.0`
- 可选：`SKS-Ranks`（控制权限、上限、冷却与热身；`SKS-Teams` 已预留供后续团队传送点联动）

## 安装

使用 [lip](https://github.com/futrime/lip) 安装（推荐，会自动安装 `SKS-Core`）：

```bash
lip install github.com/Shulker-Studio/SKS-Essentials
```

或前往 [GitHub Releases](https://github.com/Shulker-Studio/SKS-Essentials/releases) 下载 `SKS-Essentials-server-windows-x64.zip`，解压至服务器 `mods/` 目录。

## 指令

| 指令 | 权限节点 | 说明 |
| :--- | :--- | :--- |
| `/home` | `sks.essentials.command.home` | 无参打开我的家分页表单 |
| `/home <go\|del> <id\|name>` | `home` / `delhome` | 传送或删除指定家（支持数字 ID 与名称双重载） |
| `/home set <id\|name> [newName]` | `sks.essentials.command.sethome` | 创建/更新坐标，或带 `[newName]` 原子改名 |
| `/home list [player]` | `homes` / `homes.others` | 列出自己或他人的家（展示 `[ID:<id>] <name>`） |
| `/warp` | `sks.essentials.command.warp` | 无参打开公共地标分页表单 |
| `/warp <go\|del> <id\|name>` | `warp` / `delwarp` | 传送或删除地标（`ID:1` `spawn` 禁删） |
| `/warp set <id\|name> [newName]` | `sks.essentials.command.setwarp` | 创建/更新地标坐标，或带 `[newName]` 原子改名 |
| `/warp list` | `sks.essentials.command.warps` | 列出全部公共地标 |
| `/spawn` / `/spawn set` | `spawn` / `setspawn` | 传送至或设置主城出生点 |
| `/tpa <to\|here> <player>` | `tpa` / `tpahere` | 请求传送到对方或请对方传送过来 |
| `/tpa <accept\|deny> [target]` | `tpaccept` / `tpdeny` | 处理最新或指定的待处理请求 |
| `/tpa list` | 全员默认允许 | 列出当前收到的待处理传送请求 |
| `/back` | `sks.essentials.command.back` | 返回死亡点或上次传送起点 |
| `/rtp` | `sks.essentials.command.rtp` | 异步安全随机传送 |
| `/nick` | `sks.essentials.command.nick` | 查看自己当前昵称 |
| `/nick set <name>` / `/nick set <player> <name>` | `nick` / `nick.others` | 设置自己或他人昵称（含空格请加双引号） |
| `/nick reset [player]` | `nick` / `nick.others` | 清除自己或他人昵称 |
| `/suicide`（别名 `/die`） | `sks.essentials.command.suicide` | 生存模式自杀 |

## 导出 PAPI 占位符

- `sks_nick`：玩家当前昵称
- `sks_homes_count`：玩家当前已创建的家数量
- `sks_homes_max`：玩家最大可创建家数量上限

## 开发者接入

在下游插件的 `xmake.lua` 中引入纯头文件契约包 `sks-essentials-api`（零 `.lib` 链接）：

```lua
add_repositories("shulker-repo https://github.com/Shulker-Studio/xmake-repo.git")
add_requires("sks-essentials-api 0.1.0")
```

## 构建（Server）

```bash
xmake f -y -p windows -a x64 -m release --target_type=server
xmake
```

构建产物位于 `bin/` 目录。

## 许可证

本项目采用 [GNU Affero General Public License v3.0](LICENSE) 开源协议。
