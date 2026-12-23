# 验收依据

每项记录实际命令、构建形态、通过和失败数量。历史动态 54 项、静态 39 项仅用于对照。新增测试必须进入对应测试目标。

- 在失效与撤销竞态下保留订阅句柄也不会触发新回调。
- 服务端提交但持续丢 ACK 时保留已确认回执，不误报失败。后续已接受的消息可以恢复。
- 媒体删除失败时新记录不可见，统计不超限。受保护媒体饱和时双后端行为一致。
- UI 发送不依赖同步回调所在线程，动作分发保留线程、权限和生命周期约束。
- 裁剪 pairing 后默认配置可启动，用户提供的非法配置仍报告错误。
- 动态与静态完整运行 CTest，记录针对性重复测试、可用的消毒器结果和设备验证边界。

## R01 与 R02

基线新增回归稳定暴露内核失效订阅、回执丢失、离线排队、媒体超限及两后端容量行为差异。动态 Debug 下，修复后 test_kernel_modules 46/46，EventBus 九项重复一百轮通过。test_chat_audio 31/31，聊天身份回归通过，迟到 ACK 用例屏蔽提前送达的提交回显后重复五轮通过。test_embedded_memory 24/24，test_sync_core 6/6，test_sync_media_identity 44 通过、10 项因后端不适用跳过。

内置后端通过 IPendingCancellation 定点查询并串行执行条件删除。旧同步实现缺少此能力时，保留记录避免误删。Memory 失败前已完成的淘汰不会撤销，索引同步更新。

## R03

动态测试 test_live2d 18/18，test_storage_audio 17/17，test_audio_replay_pause_failure 2/2，test_chat_audio 31/31，聊天身份回归通过。改动局限于私有名称、调用点和注释。

## R04

execute 直接进入 chat_send_action，去掉 dispatch_action 和回调两层。发送按请求 ID 关联，旧媒体服务使用事件合并。test_ui_shell 38/38，test_ui_shell_integration 46/46，其中五项新增用例重复十轮通过。test_chat_audio 33/33。账号清空通过事件模拟，未做双账号真机切换。
