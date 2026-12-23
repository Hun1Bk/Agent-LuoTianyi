# 交接记录

2026-12-23 重构前本地提交 94b0163，远端 Hun1Bk/Agent-LuoTianyi 的 client-for-linux 分支由 d015c4d 更新至 d0b6da6。已通过 GitHub 核对子目录树 33f3e47e9802be64a663abe827e36df08a1316a6。

以磁盘源码及任务板为准。独立构建目录放在仓库外。历史复现程序只用于确认原始现象，长期回归须使用仓库内的测试和本地模拟服务。

## 2026-12-24 验收交接

六个专项均已完成。详见 [验收记录](ACCEPTANCE.md) 和 [任务板](TASK_BOARD.md)。任务板使用多项目仓库的提交编号。当前目录独立仓库和多项目仓库的提交编号不同，源码树相同。

| 专项 | 独立仓库 | 多项目仓库 |
| --- | --- | --- |
| R01 | 07a6760 | b2582aa |
| R02 | c5a8a17 | 119725f |
| R03 | 96f3a36 | 3401ad5 |
| R04 | ec008de | a96382e |
| R05 | 5aed7f7 | 1d5fd97 |
| R06 | c0df93c | ed2d708 |

后续定位发送问题时，从 UI 的 chat_send_action 进入 send_chat，按同一个 client_msg_id 追踪 DeliveryOutbox 和同步回执。媒体发送优先使用 ITrackedMediaSender。旧媒体实现以服务事件为准。查询回执和条件取消通过 IPendingCancellation，显式 remove_pending 仍可删除确认记录。

既有控制调用者可用 applied() 判断最终状态是否已生效，用 ok() 判断是否无警告。PartiallyApplied 需要重新查询模块清单。显示控制仍复用原事件载体，生产代码通过 display_events 区分用途。

后续设备验证优先覆盖语音缓存满额后的显式回收、真实账号切换、ARM64 音频和图形驱动联合运行。
