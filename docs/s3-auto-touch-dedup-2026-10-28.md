# 共用 Touch 路径上的 Auto 去重恢复（2026-10-28）

用户反馈共用 Touch 版本比之前更卡，并授权按方案逐项恢复旧优化。本轮仅恢复 Auto 发布/显示去重，不调整请求节奏、预测读取或呈现周期；未执行硬件操作。

## 行为

- worker 在分配 Pending、计算变化区域之前，判断成功帧是否已经在相同 epoch 显示；相同则释放本次引用。
- worker 在 pending 锁内检查待显示帧，只对相同 epoch、相同索引且无错误的画面去重。引用释放在锁外进行。
- GUI 取得待显示帧后再次检查，避免交接期间重复发布导致同视角再次处理；`_force_full` 为 true 时保留重绘。
- 以上仅用于正常 Auto；Touch 和 USB benchmark 不启用这些去重分支。错误帧不参与去重。
- 屏幕恢复路径使 `_presented_epoch` 失效或增加 `_epoch`，GUI 强制重绘仍有效。
- 保留当前 13.5 秒一圈、整数余数累计、Touch 公共读取/缓存/预取/发布路径与既有手势。

## 验证与限制

由专用 tester（gpt-6-luna/high）进行本地回归、代码边界复核和 ESP-IDF 构建，证据目录 `artifacts/s3-auto-touch-dedup-2026-10-28/local-01/`。验证完成：

- `git diff --check` 退出码 0。
- Auto/Touch 生产读取流水线 host 编译与运行均通过；Auto 13.5 秒转速边界及 Touch 惯性静态断言编译通过。
- 完整 ESP-IDF 构建退出码 0。
- 镜像副本 `local-01/s3_car_app.bin` 为 3,890,576 字节，SHA256 `f034d0402242da7efdcf854ab9a10e155336abe1926fdc35a3ac7d58a290a6c0`。
- 去重条件与锁内指针访问、锁外释放、恢复重绘路径经 tester 只读复核。现有 host 流水线用例不运行真实 GUI，不能替代实机重绘/交互验收。

本轮没有正常 Auto 的重复发布计数或面板完成间隔测量，不能确认去重是此前退步的根因，也不能声称流畅度已改善。设备上次安装的共用 Touch 版仍保存在 `artifacts/s3-auto-touch-shared-2026-10-28/flash-02/`；更早相对流畅的去重版保存在 `artifacts/s3-auto-scheduling-2026-10-28/flash-04-restore/`。
