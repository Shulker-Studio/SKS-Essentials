# SKS-Essentials

> SKS Essentials — Shulker Studio Suite (SKS)

Shulker Studio Suite（SKS）基础生存指令插件：提供 `/home`、`/warp`、`/tpa`、`/back`、`/rtp` 等高频实用功能与表单交互。

> 当前仓库已完成模板初始化，核心功能待开发。

## 依赖

- 必需：`LeviLamina`、`SKS-Core`
- 可选：`SKS-Ranks`（控制上限/冷却/热身/权限）、`SKS-Teams`

## 构建（Server）

```bash
xmake f -y -p windows -a x64 -m release --target_type=server
xmake
```

构建产物位于 `bin/` 目录。

## 许可证

本项目采用 [GNU Affero General Public License v3.0](LICENSE) 开源协议。
