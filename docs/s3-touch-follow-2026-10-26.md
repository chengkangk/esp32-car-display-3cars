# Touch 追帧优化（2026-10-26）

用户反馈：新路特斯素材下 Motion 比此前更流畅，但 Touch 拖动明显变卡。用户随后要求优化。本轮处理 Touch 请求、读取复用与刷新策略；本地构建和逻辑验证完成前不将候选描述为实物验收通过。

## 依据与实现

此前 Touch 固定等待进入 `take()` 时指定的索引，预读不匹配会被释放；读取期间最新目标继续更新，完成的旧目标仍可能被发布。Motion 则具有独立的有效路径复用和方向检查。素材更大可能放大读取等待，但不能单独解释两个模式的手感差异。

- 新增 `CarTouchReadPolicy.hpp`：Touch 用帧索引方向判断当前显示视角到最新目标之间的有效帧，允许有用中间帧持续推进；未来预测暂不显示；反向前未追上屏幕时优先接受精确目标。不会因每次目标更新都丢弃完成帧而饿死显示。
- `CarReadPipeline::takeTouch()` 在等待读取期间检查最新目标、方向和 epoch，优先选精确目标，否则选择最接近目标的有效已读槽；保留至多一个尚未请求到的未来槽，给精确目标留出空间。选中更先进的槽时释放落后的 ready 槽，防止 GUI 尚未消费时被较旧结果覆盖。
- Touch 只清理尚在 jobs 队列中的过时读取。已进入 SD 读取的槽不改索引、不释放、不重用，必须等待 ready 队列归还所有权；保持单读任务独占 FILE、两输入槽及现有 CRC 校验。
- worker 在读取后、解码后检查 Touch 帧是否仍有效；GUI 在发布后再次按当前目标检查。选择了有效中间帧后保证最新目标仍有请求，反向后的迟到帧被 GUI 拒绝时重提最终目标，避免松手后停在旧视角。
- 解码期间优先准备已出现的新目标，没有新目标时继续邻帧预读。Touch 使用现有分带变化比较，最多八个矩形，16 项备忘表改为缓存变化计划；GUI 继续核对基准引用、epoch、尺寸和图像源，不匹配就全刷。
- 新增低频 `TOUCH READ consumed/reused/obsolete` 累计计数，随现有五秒统计输出。`reused` 表示本次选取时仍有效的中间帧，不是缓存命中或 FPS。

Motion 的 `takeMotion()`、速度 2/3、滤波与方向控制保持原实现；Touch 两像素一帧、八像素手势阈值和最长 700 ms 惯性保持。正常 16/15 ms 定时、QSPI40、SD40/1 位、两压缩输入槽、八帧 LRU、JPEG/QOI 数据与容量限制保持。没有把存储或像素比较搬入 GUI 回调。

## 验证范围

测试由仓库指定的 `gpt-6-luna / high` tester 执行，证据目录：`artifacts/s3-touch-follow-2026-10-26-attempt-01/`。

- `tools/test_s3_touch_read.cpp`：编译期覆盖全部 720 起点、双向首尾、反向、持续更新请求、未来帧拒绝和最终精确目标。
- `tools/test_s3_touch_pipeline.cpp`：使用 host 队列/任务替身运行实际 `CarReadPipeline`，覆盖过时排队读取淘汰、正在读取缓冲的所有权、反向、新目标收敛、未来预测复用及输入槽不饿死、epoch/停止、串行回退、原精确读取和 Motion 分支。host 替身不验证真实 FreeRTOS、SD 或面板时序。
- 既有 Motion 读槽/控制、Touch 惯性、局部变化覆盖、旋转/读卡/LRU 的编译期回归，以及 ESP-IDF 5.5.5 完整构建。

已完成的本地结果：Motion 读槽、Motion 控制、Touch 惯性、新 Touch 读槽策略、变化区域覆盖和旋转/读卡/LRU 六组源码均通过 Xtensa GCC 14.2.0 的 C++17 编译期断言；ESP-IDF 5.5.5 完整构建退出码 0，镜像 3,889,744 字节，SHA256 `98bd659731466d1aa4f8dc887f38bab00dcf6984c8fcf15395881d2da501f206`，归档为证据目录 `s3_car_app.bin`，构建日志 `phase2_full_build.log`。`git diff --check` 通过。

host 队列运行也已通过：tester 在证据目录 `host-tools/` 内使用便携 Zig 0.14.1（不改变系统工具链），C++17 编译退出码 0，运行一次退出码 0。实际生产 `CarReadPipeline` 配合 host 队列/任务替身验证：读取序列为 `100 → 110`，过时排队 `101` 不读取；反向后拒绝旧 `105`，最终得到 `98`；两个未来槽不阻塞精确需求，保留的有效预测不重复读取；epoch/停止、串行回退、原精确读取及 Motion 读取用例通过。日志为 `host-tools/pipeline_compile.log`、`host-tools/pipeline_run.log`，汇总 `phase3_host_test_summary.txt`。此前 `phase2_pipeline_host_limitation.log` 仅记录补齐便携编译器之前的环境限制，以阶段三的实际结果为准。

候选源码与两份新增测试快照在证据目录 `candidate-source/`，对应 SHA256 为 `candidate-source-sha256.txt`。常驻变化计划备忘表仍为 16 项，相比仅缓存包围框约增加 2 KiB 对象存储；输入槽、帧缓存数量和像素缓冲容量均未扩大。host 替身验证不等价于真实 SD、FreeRTOS 或 DMA 时序测量。

## 用户授权烧录与实操交接

2026-10-26 用户要求“进行烧录，我实操测试”。tester 重新识别 COM8、MAC `44:bd:8d:78:bf:20`、ESP32-S3 rev0.2、16 MiB Flash / 8 MiB PSRAM，核对本会话完整备份 `backups/s3-v2-2026-10-26-44bd8d78bf20-material-02/manifest.json` 和候选镜像摘要后，仅写入 `0x200000` 应用。烧录脚本和随后 15 秒启动采集均退出码 0，证据保存在 `artifacts/s3-touch-follow-2026-10-26-flash-01/`。

`flash.log` 包含实际 `Writing at 0x00200000`、3,889,744 字节写入与 `Hash of data verified`；`flash.json` 的 `factory_backup_verified`、`write_md5_verified`、`manufacturer_storage_unchanged`、`sd_app_only` 为 true，`whole_flash_erase` 为 false。厂家资源 MD5 为 `abf3fc52ab8e8d557148cc656d014b26`，应用槽外两段摘要保持。

`startup.log` 确认从 `0x200000` 启动、SD 挂载、JPEG 50,141,723 字节和 QOI 81,729,068 字节、720 帧 448×368、原 JPEG 保留、`decoder=QOI565`，并出现新 `TOUCH READ` 状态计数。15 秒采集未发现 panic、看门狗或内存故障；既有 I²C pull-up 提示和 `No battery label` 日志仍存在。

采集完成后所有串口工具进程退出、COM8 释放，设备交给用户实操。本轮没有 SD 写入、FPS 基准、QOICHECK 或交互模拟；真实 Touch A/B 与 Motion 手感仍待用户反馈。人工验收重点为慢拖、快速连续拖动、急反向、跨首尾、松手惯性最终停止，以及 Motion、菜单/Home/PWR 回归。

随后用户实操反馈“touch流畅了很多”，确认本版 Touch 流畅度明显改善。此反馈不扩大为全部菜单/Home/PWR、Motion 或长期稳定性的验收。用户接着授权继续优化 Motion，新候选记录见 [Motion 队列与换向优化](s3-motion-follow-2026-10-26.md)。
