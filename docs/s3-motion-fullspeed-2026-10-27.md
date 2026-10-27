# Motion 100% 速度与偶发停顿优化（2026-10-27）

用户实操确认前一版 Motion 有改善，仍有偶发掉帧感，并明确要求将速度从 2/3 改为 100%。本轮在尚未提交的采样/交接优化上继续修改，保留此前工作；新速度要求覆盖 AGENTS.md 与历史记录中的 2/3 限制。

后续实操反馈：用户认为本版与上一版基本没有区别，快速 Touch 仍更丝滑，Motion 保持固定倾角持续旋转也会卡住几帧。本版的代码/写入校验通过不能作为流畅度改善结论。新的源码差异复核与建议见 [Touch 与 Motion 持续播放差异复核](s3-motion-touch-analysis-2026-10-27.md)。

## 代码调整

- `CarMotionControl` 恢复原始增益 `count/180` 与上限 `count/6`。720 帧时，扣除 ±2° 死区后，7°/12°/17°对应目标 20/40/60 视角每秒，峰值 120 视角每秒；与前一版相同倾角相比为 1.5 倍。峰值目标转一圈需 6 秒。这里是控制器速度，不是实际显示 FPS。
- 当前解码帧落后于真实目标时，下一输入槽先读取已经需要的目标；解码追平才使用原有读卡/解码时间预测。此前总是读取目标更前方的预测帧，在读卡耗时或速度变化时可能先读一个尚未到达的视角，再读当前需求。新策略保留两槽和同方向有效结果复用，不显示未来角度。
- 正常播放的采样、解码、显示周期日志改为 DEBUG，GUI 定时器不再自动输出多行 `PERF INTERACTIVE`。显式 USB 性能诊断的报告和完成统计保留，原有计数器继续工作。
- 新增可重复厂家补丁 `tools/patch_s3_status_bar.py` 并接入构建。`showBatteryPercent`/`hideBatteryPercent` 在配置禁用电量标签时直接成功返回；配置启用却缺少对象时仍保留原错误检查。当前版本启动日志确认原先每秒输出一次 `No battery label`；调用者 `system_status::updateStatusBar` 在持有 LVGL 锁时执行这些函数。

## 对偶发停顿的判断

读卡/解码耗时变化仍可能产生显示间隔波动。本次处理了两处代码中可确认的额外等待风险：落后时先读未来帧，以及持有 GUI 锁输出常规日志。当前工程使用 USB Serial/JTAG 控制台；本地 ESP-IDF 5.5.5 的无驱动发送实现，在发送 FIFO 不能及时清空时存在 50 ms 等待上限。这证明日志路径可能等待，不证明用户观察到的每次卡顿都来自它，也不承诺移除日志即可消除全部掉帧。

未改变 Touch、25 ms Motion 滤波、死区/校准/换向规则、素材和 Clock 资源、SD/QSPI 频率、GUI/刷新周期与缓存容量。没有通过限速、延迟完成帧或图像插帧掩盖问题。100% 速度提高了真实目标前进速度；实际输出受读卡、解码和屏幕吞吐限制时可能跨过更多素材帧。

## 验证与交付

委派固定 `tester / gpt-6-luna / high` 执行本地验证。证据目录：`artifacts/s3-motion-fullspeed-2026-10-27-attempt-01/`。

计划覆盖：完整速度/回正/换向/六秒目标周期断言；720 起点双向需求优先策略；真实两槽 Motion host 测试中的 120 视角每秒需求与预测保护；Touch、读取、惯性、变化区域与旋转回归；补丁重复执行；完整固件构建、资源摘要与候选镜像归档。

实际验证：七项 Xtensa GCC 14.2/C++17 编译期回归全部退出码 0；Motion、Touch 两份真实流水线 host 测试各编译并运行一次，均退出码 0。Motion 新用例确认 120 视角每秒正反方向在解码落后时，空闲槽直接读取真实需求；既有未来槽不提前显示、换向、停止、epoch 和所有权检查保留通过。状态栏补丁运行两次后字节一致，show/hide 各一个完整 guard；启用标签缺失对象仍报错由源码顺序复核。

ESP-IDF 5.5.5 完整构建和应用分区容量检查通过，`git diff --check` 退出码 0。30 项素材/图标/Clock 资源构建前后摘要一致，16 项源码快照与构建后相同。构建中的既有 `M_PI` 重定义及 `ESP_IDF_VERSION` 环境提示未导致失败。

最终候选：`artifacts/s3-motion-fullspeed-2026-10-27-attempt-01/candidate-s3_car_app.bin`，3,893,472 字节，SHA256 `42b468174ab09aa0a26d32546c3f617c9bc34a174a185167e1eca6431aff806c`，与 `build-s3-app/s3_car_app.bin` 一致。实际命令、退出码和摘要见同目录 `final-verification.json`、`xtensa-static-regression.log`、`zig-host-pipelines.log`、`build.log` 和补丁副本。

本轮候选随后按用户要求烧录到重新识别的 COM9 / ESP32-S3（MAC `44:bd:8d:78:be:dc`，16 MiB Flash、8 MiB PSRAM）。所用匹配备份 SHA256 为 `06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047`。只写入应用分区 `0x200000`，未整片擦除或写 SD；`write_md5_verified=true`、`manufacturer_storage_unchanged=true`、`sd_app_only=true`。启动采集显示 Car Display 自动打开、SD 挂载并选中 QOI companion，素材就绪为 720 帧、448×368，采集后释放串口。独立写入及启动证据见 `artifacts/s3-motion-fullspeed-2026-10-27-attempt-01/flash-COM9-2026-10-27/`。本次没有硬件 benchmark 或实物手感验收，实际 Motion 流畅度与 FPS/P95 仍需用户实操确认。
