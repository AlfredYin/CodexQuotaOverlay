# CodexQuotaOverlay 额度重置接口实测

## 项目应该用哪些接口

| 要显示的内容 | 数据来源 | 建议 |
| --- | --- | --- |
| 当前账户的 5 小时、7 天额度何时恢复 | OpenAI Codex App Server 的 `account/rateLimits/read`，取各窗口的 `resetsAt` | 继续使用现有额度行和倒计时。这个字段是 Unix 时间戳，单位为秒。 |
| 下一次公开额度重置大概什么时候发生 | TiboSay `GET /api/codex/v1/status`，取 `data.oracle.windowStartUtc` 和 `data.oracle.windowEndUtc` | 在完整详情中单独显示「公开重置预测（TiboSay）」，用时间范围表达。 |
| 看以前发生过哪些公开重置 | TiboSay `GET /api/codex/v1/resets` | 有历史记录功能时再接入。预测展示只需请求 `status`。 |

当前项目通过 `codex app-server` 的标准输入输出获取账户额度，按 `windowDurationMins` 区分窗口，并在到达 `resetsAt` 后重新查询。`account/rateLimits/updated` 通知也可触发现有刷新逻辑。TiboSay 跟踪公开消息并提供预测，公开请求未携带账户标识或凭据，因此该预测没有当前账户的适用性和到账保证。 [OpenAI App Server 额度字段](https://learn.chatgpt.com/docs/app-server#6-rate-limits-chatgpt) · [项目额度解析](../src/quota.cpp#L38) · [项目刷新逻辑](../src/viewmodels/quotaviewmodel.cpp#L184) · [TiboSay API 文档](https://tibosay.com/cli)

## 公开 HTTP 接口实测

测试于 2026-12-06 10:30–10:31（北京时间），使用 `curl` 向 `https://tibosay.com` 发送匿名 GET。对 JSON、SVG 和 RSS 解析了响应体，对纯文本和 Markdown 检查了实际内容。下表记录当时返回的数据。

| 接口 | HTTP | 响应类型 | 实测结果 |
| --- | --- | --- | --- |
| [`/api/codex/v1/status`](https://tibosay.com/api/codex/v1/status) | 200 | `application/json` | 32,545 字节。`data.oracle` 有预测起止时间和概率，`data.latest_reset` 有最近一次公开重置记录，`data.scheduled_reset` 为 `null`。 |
| [`/api/codex/v1/resets?limit=20`](https://tibosay.com/api/codex/v1/resets?limit=20) | 200 | `application/json` | 首次返回 20 条。带 `pagination.next_cursor` 再查返回 20 条，两页 ID 无重复，均有下一页。样本包含 `regular` 和 `banked` 两种记录。 |
| [`/api/codex/v1/releases`](https://tibosay.com/api/codex/v1/releases) | 200 | `application/json` | `data.site_version` 为 `1.0.36`，`data.releases` 有 37 条，是 TiboSay 网站版本历史。 |
| [`/api/codex/card`](https://tibosay.com/api/codex/card) | 200 | `image/svg+xml` | SVG 仪表盘卡片，适合嵌入页面。 |
| [`/api/codex/badge`](https://tibosay.com/api/codex/badge) | 200 | `image/svg+xml` | SVG 徽章，适合仓库 README 或签名。 |
| [`/api/codex/rss`](https://tibosay.com/api/codex/rss) | 200 | `application/rss+xml` | 解析到 30 个 RSS 条目，适合订阅。 |
| [`/api/codex/ansi?mode=statusline`](https://tibosay.com/api/codex/ansi?mode=statusline) | 200 | `text/plain` | 单行状态文本，含重置编号、距上次多久和预测状态，适合终端状态栏。 |
| [`/api/codex/markdown`](https://tibosay.com/api/codex/markdown) | 200 | `text/markdown` | 包含公开预测和历史记录。本次返回的预测时段及概率与 `status` 一致，适合阅读。 |

历史分页的 `next_cursor` 是字符串，下一次请求把它原样作为 `cursor` 参数并进行 URL 编码。实测游标为 19 位数字字符串，保留字符串可避免转成浮点数时丢失精度。

截图里的 stdio MCP 入口也做了单独测试。从 npm 注册表取得 `latest` 版本 `tibosay@1.0.0`，校验发布包完整性后直接运行临时入口并发送 JSON-RPC `initialize` 和 `tools/list`。进程退出码为 0，标准输出是 20 行终端文本，JSON-RPC 响应为 0。该版本入口源码也没有处理 `--mcp`。悬浮窗接公开预测用 HTTP `status` 即可。 [TiboSay MCP 用法页](https://tibosay.com/cli) · [npm 发布元数据](https://registry.npmjs.org/tibosay/latest)

## `status` 的预测字段实测

以下是北京时间 10:30:51 的样本。第二次查询的 `meta.generated_at` 为北京时间 10:31:27，两次预测窗口和概率相同。

| JSON 路径 | 样本值 | 用途 |
| --- | --- | --- |
| `data.oracle.windowStartUtc` | `2026-12-06T03:00:00.000Z` | 预测窗口开始，北京时间 12/06 11:00。 |
| `data.oracle.windowEndUtc` | `2026-12-06T09:00:00.000Z` | 预测窗口结束，北京时间 12/06 17:00。 |
| `data.oracle.chance6h` | `26` | TiboSay 给出的未来 6 小时重置概率，展示为 26%。 |
| `data.oracle.chance24h` | `44` | TiboSay 给出的未来 24 小时重置概率，展示为 44%。 |
| `data.oracle.updatedAt` | `2026-12-06T02:30:51.982Z` | 预测数据时间，可用于显示更新时刻。 |
| `data.scheduled_reset` | `null` | 两次查询均无计划重置记录，本次没有验证非空对象的结构。 |
| `data.latest_reset.announced_at` | `2026-12-03T07:47:17.000Z` | 上次公开重置的公告时间，适合历史展示。 |
| `meta.generated_at` | `2026-12-06T02:30:51.984Z` | 整个接口响应的生成时间，适合诊断和比对。 |

本次 `status` 响应的 `Cache-Control` 为 `no-store, no-cache, must-revalidate`。本次测试覆盖接口可读性、字段和分页，预测命中率需要用持续采样与后续事件对照评估。

## 建议的悬浮窗显示方式

完整详情可以单独加一行，例如 **公开重置预测（TiboSay）　12/06 11:00–17:00　未来 24 小时 44%**。显示值来自上述样本，运行时将接口中的 UTC 时间转换成设备本地时区。账户额度行继续显示各自的官方重置时间和倒计时。两个概率对应各自的未来时长，预测窗口显示起止时间即可。

预测可在展开完整详情时按需查询，保持展开时每 5 分钟刷新一次作为初始间隔。校验开始时间、结束时间及两者顺序，窗口已经结束时显示「预测已过期」并尝试刷新。请求失败或数据缺失时显示「预测暂不可用」，账户额度刷新继续按现有逻辑运行。

## 复测命令

```sh
curl -fsSL --max-time 15 https://tibosay.com/api/codex/v1/status |
  python3 -c 'import json, sys; d = json.load(sys.stdin); o = d["data"]["oracle"]; print({k: o.get(k) for k in ("windowStartUtc", "windowEndUtc", "chance6h", "chance24h", "updatedAt")}); print("scheduled_reset:", d["data"].get("scheduled_reset"))'
```
