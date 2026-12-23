# C++ 修复简报

## 改动

- ModuleGraph 的依赖排序和降级刷新现在能识别宿主 ServiceRegistry 中由宿主 owner 注册的服务。宿主注册表没有接口版本信息，因此只满足 min_version == 1。
- 已加载模块 manifest 对同一服务 ID 的声明优先用于版本判断，宿主条目不会改变该版本判断。
- 由非空 module owner 注册的服务不会作为宿主服务计入，避免旧模块条目解除加载后仍影响依赖诊断。
- 新增集成回归覆盖宿主 required 服务、旧 module owner 服务，以及低版本模块服务与同 ID 宿主服务并存的情形。替换预检继续通过同一依赖排序规则验证版本。

## 静态检查

- 已检查目标实现、服务注册表及集成测试的当前源码，并确认 sort_modules 与 refresh_degraded 的调用点均已更新。
- 未运行构建或 ctest，按共享构建目录约束留给主代理统一验收。

## 风险与限制

- ServiceRegistry 不记录接口版本，宿主服务只按 v1 处理。宿主若要声明 v2 或更高版本，需要现有服务契约补充版本信息后再扩展判断。
- 工作树存在大量并行改动。本次改动限于 module graph、module transaction、服务注册表头文件、指定集成测试和本简报，未触碰 module_manager.cpp、owner_queue.cpp 或存储保护代码。
