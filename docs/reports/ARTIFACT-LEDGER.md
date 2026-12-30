# 大文件产物登记账本（ARTIFACT-LEDGER）

> 依据大文件门槛（原 `AGENTS.md` §6 D4；2026-12-31 规则精简后条文见 git 历史）：单个 ≥50 MB 或单目录 ≥200 MB 的生成物必须在此登记
> （路径 / 用途 / 到期轮次）；未登记即删。`GPCP_RTL/third_party/`、`GPCP_RTL/build/`
> 等被 `.gitignore` 排除的可重建缓存不在此登记。

| 路径 | 用途 | 大小 | 登记轮次 | 到期 / 处置 |
|---|---|---|---|---|
| （当前无 ≥50 MB 的跟踪产物） | — | — | 2026-12-30（S6） | — |

检查命令：`find . -type f -size +50M -not -path './.git/*' -not -path './GPCP_RTL/third_party/*'`
