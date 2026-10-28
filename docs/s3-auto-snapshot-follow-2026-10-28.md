# Auto 对照成功 Touch 快照（2026-10-28）

基线：artifacts/s3-touch-follow-2026-10-26-attempt-01/candidate-source/components/CarDisplay，镜像98bd6597...，用户随后反馈Touch流畅了很多。用户要求逐段比较并在Auto实现对应优化。本轮只做源码修改与本地验证，不进行硬件操作。

## 对照结果

1. CarTouchReadPolicy原内容一致：精确目标优先、有向路径有效中间帧、未来帧不显示、反向未追上显示位置时只认精确目标。当前Auto通过mode0进入此策略。
2. 快照takeTouch当前被包装到takeLatest(..., nullptr)：精确目标优先、最接近目标的有效ready槽、最多保留一个未来槽、选中先进槽后释放落后ready槽，均保留。Motion额外stop/sign guard不传入正常Auto。
3. 旧jobs淘汰仍只作用于排队工作，不能重用in-flight输入；单FILE reader、双输入槽、CRC所有权未改。
4. worker取最新目标、读取后和解码后有效性检查、有效中间帧后的最新目标接续、解码期间优先准备最新目标/否则邻帧，当前Auto均已有。
5. GUI发布后再检查最新目标和方向，拒绝后重提交需求；dirty bands最多八矩形、16项变化计划缓存、基准不一致全刷均保留。
6. 后续变化：原Touch函数被抽为共享实现；加入epoch/rate取消支持、Auto去重、pending互斥保护、阶段计时；常规周期日志降为DEBUG。没有恢复INFO周期日志或旧Motion控制，因为这不是旧Touch成功调度所需条件。

## 本轮补强

- 原策略保护ready槽进度，但publish仍是无条件替换pending。本轮正常Auto在最终pending交接锁内再次比较：相同epoch的成功待显示帧若仍有效且比新结果更接近最新目标，则保留待显示帧。最新精确目标始终优先；旧方向/未来pending不能阻止新有效结果。错误帧和新代次不受此保护拦截。
- Auto缓存命中绕过解码末尾的follow_touch_target，现在在缓存命中发布后也检查最新目标，CAS保留接续请求，避免目标在命中期间变化而漏掉接续。不会覆盖已有更新请求。
- 保留Auto去重和强制重绘；Touch交互参数、13.5秒目标转速、读取与解码底层不改。

以上是从成功Touch策略意图延伸到最终发布/缓存命中的边界补强，并非证明旧优化被整体移除，或证明它是目前跳帧的根因。此前31.86秒Auto窗口的WORK差分为零，不能预计本轮边界保护必有稳定FPS收益。

## 验证

测试由tester gpt-6-luna/high执行，证据artifacts/s3-auto-snapshot-follow-2026-10-28/local-01/。新增发布策略断言覆盖全部720起点、双向跨首尾、先进pending保留、精确目标优先、未来pending与换向。验证完成：Auto publish/schedule、Touch read/dirty plan/perf algorithms断言编译通过，Auto/Touch流水线实际运行通过，diff-check和完整ESP-IDF构建退出0。镜像3,893,248字节，SHA256 `7dd3cb5ef3c8eb4dd6a4ec7efff892c9f549fb6ee108ddcea62d72d04fb0beb6`。host日志 `local-01/host-tests.log`，完整日志及报告同目录。host断言验证策略，不替代实际GUI/FreeRTOS并发时序验收。
