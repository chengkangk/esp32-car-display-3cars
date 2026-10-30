# Motion 队列与换向优化（2026-10-26）

用户确认上一轮 Touch“流畅了很多”，随后要求继续优化 Motion。本轮基于已烧录的 Touch 优化版（SHA256 `98bd659731466d1aa4f8dc887f38bab00dcf6984c8fcf15395881d2da501f206`）处理 Motion 路径，保留其 Touch 行为。

## 本轮修改

- `takeMotion()` 在最新方向和目标下检查尚未开始的 jobs，清理反方向、过期 epoch 或已落后于进度的工作。取消、回正或换向时清理排队工作；正在进行的 FILE 读取继续持有原输入槽，完成后才释放。单读任务、两槽所有权和 CRC 路径保持。
- 同方向仍有用的预测不会因每次目标变化被全部删除。两个已读槽都落在未来时，仅保留较近的一个，留出当前需求所需的槽位；`offerMotion()` 也避免再把另一槽占成第二个未来预测。
- 从 ready 槽中选出更先进的有效帧后，释放更落后的 ready 帧，并再次清理其后的排队读取，避免 GUI 还没消费较新帧就被落后结果覆盖。
- 换向时控制任务和 GUI 的目标更新可能相差一个 tick。此时不重复读取与新方向不符的旧目标；仍按原来的循环方向和有向路径判断保留有效中间帧，不强求每帧都命中不断变化的最新索引。
- worker 在读取后、解码前再次判断 Motion 目标/方向；在缓存命中发布前和解码后发布前重新检查。选到中间帧或丢弃失效帧后，仅在当前目标确实需要推进时补回最新请求，不覆盖更新的请求。消费者已跟随新目标时清除同一索引的重复请求。
- 解码后丢弃的 Motion 帧也保留一个 tick 的 IDLE 机会，不关闭看门狗。GUI 原有的反向/回正迟到帧检查继续保留。

`MOTION READ` 低频累计统计新增 `queued`、`decode_skipped`、`late`：分别记录淘汰的排队读取、解码前跳过的失效结果，以及发布前淘汰的迟到结果（含缓存命中）。原 `consumed/reused/obsolete` 继续记录输入槽选取与淘汰。这些计数不是 FPS 或触摸/倾斜端到端延迟。

## 保持项与比较边界

Motion 速度 2/3、增益与上限、滤波/校准、IMU 采样和目标积分不变；没有加入按性能预算限速。Touch 的 `takeTouch()`、`offerTouch()` 和方向/惯性策略保持上一轮实现；分带刷新、16/15 ms 正常周期、SD40/1 位、QSPI40、输入槽容量和帧缓存数量保持。既有用户改动与旧版镜像、备份、素材均保留。

本轮改进预期集中在急换向、回正、预测落空和减速后的追帧。稳定单向播放是否提速，需要同镜像、素材、SD 卡和速度的实际测量，不能把逻辑测试或旧版 Motion 数字当成本轮收益。

## 本地验证

按照 `AGENTS.md` 由 `gpt-6-luna / high` tester 执行，证据使用独立 `artifacts/s3-motion-follow-2026-10-26-attempt-01/` 目录。

- 新 `tools/test_s3_motion_pipeline.cpp` 通过 host 队列/任务替身运行实际 `CarReadPipeline`，覆盖读取中换向、回正/epoch/停止取消与 Touch 交接、两个未来槽为当前目标留空间、选择新 ready 后不退回落后结果、保留有效预测、串行回退与首尾。通过等待屏障和超时判定验证实际队列行为，不能当作真实 SD/FreeRTOS/DMA 时序或性能结果。
- 原 `tools/test_s3_touch_pipeline.cpp` 用例继续执行；公共 host 夹具提取到 `tools/test_s3_pipeline_fixture.hpp`，用于共享可控存储、队列等待和超时处理。
- 编译期回归覆盖 Motion 读槽与控制、Touch 读槽与惯性、变化区域覆盖、旋转/读卡/LRU；完成 ESP-IDF 5.5.5 构建并保存镜像副本、SHA256、源码快照及日志。

已完成的本地结果：

- 两份 host 运行测试各执行一次，编译、运行退出码均为 0。`host-tests/motion-run.log` 和 `host-tests/touch-run.log` 保存实际生产流水线的 Motion 与 Touch 用例通过记录；Motion 用例包括读取中取消及 Touch 交接、保留有效预测、未来槽不饿死当前需求、较新 ready 选择和串行回退/首尾。
- 六组 Xtensa GCC 14.2.0 / C++17 编译期断言通过，逐文件记录在 `compile-time/`。
- `git diff --check` 通过；`AGENTS.md` 为任务开始前的用户改动，单独检查也通过并保持原样。
- ESP-IDF 5.5.5 完整构建退出码 0，日志 `full-build.log`。候选 `s3_car_app.bin` 为 3,893,136 字节，SHA256 `4571b8531dfc5e3ee2221f79e5cc4974cf4979bdbf8626b7cdc8634a790409ad`，与 `build-s3-app/s3_car_app.bin` 一致；比上一轮 Touch 镜像增加 3,392 字节。镜像身份记录在 `candidate-image.json`。
- 旧 Touch 候选镜像保留，基线快照在 `baseline/`，本轮源码快照及摘要在 `candidate-source/` 和 `candidate-source-sha256.txt`。

## 授权烧录与启动交接

用户随后明确要求“进行烧录”。tester 使用 esptool 5.3.1 重新识别到 COM8、MAC `44:bd:8d:78:bf:20`、ESP32-S3 rev0.2、16 MiB Flash / 8 MiB PSRAM，核对同会话完整备份、候选与构建镜像均为上述 SHA256 后，仅写 `0x200000` 应用。证据目录为 `artifacts/s3-motion-follow-2026-10-26-flash-01/`。

`flash.log` 包含实际写入和 `Hash of data verified`，烧录退出码 0。`flash.json` 确认 `write_md5_verified`、`factory_backup_verified`、`manufacturer_storage_unchanged`、`sd_app_only` 为 true，`whole_flash_erase` 为 false；厂家资源 MD5 为 `abf3fc52ab8e8d557148cc656d014b26`，两段受保护区域摘要不变。

随后一次 15 秒启动采集退出码 0。`startup.log` 确认应用从 `0x200000` 启动、SD 挂载、JPEG 50,141,723 字节 / QOI 81,729,068 字节、720 帧 448×368、原 JPEG 保留及 `decoder=QOI565`；新 `MOTION READ` 已包含 `queued/decode_skipped/late` 字段。采集中未发现 panic、看门狗或内存故障；原有 I²C pull-up 提示和 `No battery label` 日志仍在。

烧录与采集工具退出后释放串口，将设备交给用户实操。本轮没有 SD 写入、QOICHECK、FPS 基准或交互模拟。新版 Motion 急换向、回正、持续倾斜及 Touch/Home/PWR 手感仍待实操确认，启动日志中的闲置 `PERF` 输出不是性能基准。
