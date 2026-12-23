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

## R05

控制结果增加已生效伴清理失败、替换失败已恢复、回滚失败及部分生效。控制 35/35、IPC 生命周期 19/19、IPC 容量 11/11、UI 集成 47/47、调试面板 13/13。显示输入 14/14、设备健康 11/11、契约头通过。

arch-x86_64-headless 关闭 pairing 后默认启动及配置回归动态 3/3、静态 4/4。验证构建与安装目录，用户显式非法配置仍被拒绝。

## R06 最终结果

2026-12-24 在 WSL Arch Linux x86_64 上使用 GCC 16.2.1。先从 R05 提交独立解包并分别构建，third_party 指向本地已有依赖。首次动态 53/55，静态 40/40。动态失败项均可串行复现。

- message_meta 发现旧服务在图片或录音准备失败时缺少失败行。现由 UI 记录本地准备错误，旧服务提交后的事件独立合并。补充文件类型、尺寸、服务不可用和清空后迟到结果等回归。
- call_ipc 原场景仅丢弃一次 ACK，提交回显已能完成发送。现在 mock 为指定 ID 同时屏蔽提交回显与 ACK，保留原挂断时限。专项重复三十轮通过。

将差异文件更新到独立源码目录，逐一验证两个目录各 528 个文件与本地提交 c0df93c 一致。远端对应代码提交 ed2d708。完整重建和全量 CTest 结果如下。

| tspi3m-dev Debug | 配置 | CTest 通过 | 耗时 |
| --- | --- | --- | --- |
| 动态 | AGENTLUO_DYNAMIC_MODULES=ON | 55/55 | 100.62 秒 |
| 静态 | AGENTLUO_DYNAMIC_MODULES=OFF | 40/40 | 8.48 秒 |

在具备项目依赖的源码根目录执行以下命令可复验。

```bash
set -eu
for mode in ON OFF
do
  out=$(mktemp -d)
  cmake --preset tspi3m-dev -B "$out" -DCMAKE_CXX_FLAGS_DEBUG=-g0 -DAGENTLUO_DYNAMIC_MODULES="$mode"
  ninja -C "$out" -j6
  ctest --test-dir "$out" -j4 --output-on-failure
done
```

R05 代码上的专项复验共 151 次通过，45 次因后端不适用跳过。包括三次持续丢 ACK、不注入终止帧的自然回执检查，以及 UI 跨线程、缓存和裁剪启动。GCC ASan 与 UBSan 验证六个内核和同步测试目标，另重复事件总线 900 次及同步核心 120 次。TSan 验证事件总线 160 次，不含死亡测试。未发现消毒器报告。R06 最后的 UI 和通话测试修正仅由常规构建覆盖。

未执行 ARM64 真机、真实声卡和图形驱动联调、双账号端到端切换或 72 小时长稳测试。受保护的语音不会自动淘汰，容量耗尽后继续拒绝新增受保护文件。
