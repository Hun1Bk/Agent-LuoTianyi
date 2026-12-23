# Sync Core 修复简报

## 改动

- 删除 `IPendingMaintenance` 的多余 `ServiceTraits` 显式特化，使用接口自身的 `kServiceId`。保留 `try_acquire()` 与 `release()`。
- 修复 `store_media()` 和 `get_media_path()` 中未闭合的 `try` 结构。移除 `apply_committed_message()` 错误使用的 pending 写入取消逻辑。
- pending 写入通过 RAII reservation 计数。reservation 由排队任务持有，在提交失败、身份校验失败、任务取消或正常结束时释放。
- 内存 Store 在新增 pending、确认回执、消息回执协调、删除 pending、切换账号或 epoch 后，根据 `pending_` 的真实内容刷新未确认状态。未确认项存在或有写入执行时拒绝维护，维护期间拒绝 pending 写入。
- 保留 `MemorySync::pending_maintenance()`，并将同一个维护状态传给 Memory Store。

## 静态检查

- 对照当前 `sync_service`、pending 队列、Store 和 executor/session 提交路径检查了 reservation 生命周期及状态刷新点。
- 检查了目标文件中的调用点和提交结构。没有运行构建或 ctest，按共享构建目录约束交由主代理验收。
- 本轮没有增加测试代码，因为测试由并行工作中的其他人员负责。

## 风险与限制

- 编译和运行时行为尚未由本轮构建验证。主代理需要在共享构建目录执行统一构建和测试。
- `PendingMaintenance` 的真实 pending 状态由内存 Store 串行写路径刷新。其他后端没有接入该内部维护对象。
