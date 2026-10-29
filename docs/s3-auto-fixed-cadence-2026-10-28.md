# Auto 固定步长与固定节拍（2026-10-28）

**结果：已撤回。** 用户实机反馈固定步长版本（step 2 与 step 3）都比原版更卡。全部源码改动已
`git checkout -- .` 还原到 HEAD `4d40356`，设备重新烧录该版本；镜像见 `local-03-revert/`、
`flash-03-revert/`（3,893,248 字节，SHA256 `c64d6864…`，与撤回前的 `7dd3cb5e…` 仅相差内嵌构建
时间/ELF 校验等 76 字节）。本文只作为被否方案与证据记录，不代表当前实现；下面“当前”均指该实验版本。

用户选择“固定步长 + 固定节拍，迟到顺延”，随后在实机前把步长定为 3（每次 1.5°）。本轮只改正常 Auto
的视角推进方式，不调整 Touch、读取器、解码、缓存、局部刷新、素材和硬件参数。

## 依据

- 本板启动日志显示 QOI 伴随包 42,926,465 字节 / 720 帧（约 59.6 KiB/帧），JPEG 包 35,374,964 字节。
  Auto 读取耗时沿用此前实测 21.0～56.4 ms、解码 13.3～19.0 ms；读取器串行读卡，供给上限约等于
  1/读取时间（最好约 47 帧/秒，典型约 28～33 帧/秒）。
- 原方案按 13.5 秒一圈（720 帧 = 53.3 视角/秒）用实际时间推进目标，超出供给时只能每次跳 2～3 个视角，
  且跳几步随读取时间波动。
- 2026-10-28 的时间轴版本通过加大角步维持 13.5 秒，恰好放大了跳步，已被用户反馈为更卡。

## 实现

- `CarAutoSchedule.hpp` 改为 `CarAutoPacer`：`CAR_AUTO_STEP = 3`（每帧 1.5°）、
  `CAR_AUTO_CADENCE_MS = 48`（16 ms GUI 定时器的整数倍）。目标只由“已显示视角 + 固定步长”得出，
  不再按经过时间积分。
- GUI 定时器：准备好的 Auto 帧在其节拍到期前留在 pending（`hold_auto`），到期才消费并显示；
  显示成功后以实际显示时刻重新锚定下一次节拍。迟到的帧一到达就显示，并把后续节拍整体后移，
  不会压缩下一间隔，也不会增加步长。
- worker：Auto 解码期间准备的下一输入由“相邻视角”改为“下一固定步”，避免读一个永远不会显示的视角
  并占用下一次显示所需的读卡时间。Touch 和 BENCH8/9 的预读规则不变。
- 方向约定：GUI 使用 `next()`（Auto 方向，正值索引递减），worker 使用 `advance()`（读取器方向，
  正值索引递增），两者互为相反数，host 断言校验两条路径指向同一视角。
- 换向、暂停后恢复、设置页/息屏/亮屏恢复：从当前已显示视角重新取一个固定步长，epoch 使旧读取失效；
  Auto→Touch 切换从已显示视角开始，避免带着 Auto 的一步跳变进入拖动。
- BENCH8/9 仍走固定速率诊断路径，不使用新的 Auto 节拍。
- 启动日志改为 “Auto supply: fixed view step and cadence…”，不再声称恒速输入。

## 数值与取舍

- 当前名义转速：`720 / 3 * 48 ms = 11.52 s` 一圈，约 20.8 次呈现/秒，每步 1.5°。
  比原 13.5 秒快约 15%，且每帧步长恒定。
- 中间版本 step 2（1.0°）为 17.28 秒一圈，用户认为过慢后改为 step 3；`CAR_AUTO_STEP` 仍是一个常量。
- 48 ms 是 16 ms 定时器的整数倍，实际节拍不会被量化成 32/48 交替。若要 40 ms 节拍，需要把 GUI
  定时器改为 8 ms，属于另一项呈现侧改动，本轮未做。
- 读取 P95 超过 48 ms 时该帧顺延到下一个 16 ms 栅格（约 64 ms），之后立即恢复 48 ms 节拍。

## 验证状态

用户明确授权本会话执行构建、测试与烧录（本环境没有 `gpt-6-luna`/high 的 tester，结果不记作 tester 验证）。
证据目录 `artifacts/s3-auto-fixed-cadence-2026-10-28/`。

- host 回归（`local-01` 为 step 2，`local-02` 为 step 3）：`auto_schedule`、`auto_publish`、
  `touch_read`、`dirty_plan`、`perf_algorithms` 编译退出 0；`auto_pipeline` 与 `touch_pipeline`
  运行退出 0。断言覆盖固定步长双向/首尾/可逆、GUI 与 worker 方向一致、48 ms 节拍与迟到顺延、
  时钟回绕，以及“下一固定步”预读。
- 完整构建：`local-02/build.log` 退出 0，镜像 3,893,616 字节，
  SHA256 `358d5c376c68bbace64a8be67fda6a6f90b6f4641b9f88328f20d96bdcf19497`。
  `local-01` 的 step 2 镜像为 `52d29db8…`，仅作为该次迭代证据保留。
- 烧录：`flash-02/`（step 3 实验版本，已撤回），COM9、MAC `44:bd:8d:78:be:dc`、备份
  `backups/s3-v2-2026-10-27-44bd8d78bedc`，仅写 `0x200000`，写入 3,893,616 字节；
  `write_md5_verified`、`manufacturer_storage_unchanged`、`sd_app_only` 为 true，
  两个保留区摘要不变，`whole_flash_erase` 为 false。`flash-01/` 为 step 2 的历史烧录。
- 启动：`flash-02/startup.log`，从 `0x200000` 加载，720 帧 448×368、QOI 565 解码、
  新的 “fixed view step and cadence” 日志出现，无 panic/看门狗。串口已释放。
- 撤回：`local-03-revert/build.log` 退出 0，镜像 3,893,248 字节、SHA256 `c64d6864…`；
  `flash-03-revert/` 仅写应用区并校验通过；`startup.log` 恢复旧 “constant-speed input” 文案，
  无 panic/看门狗，串口已释放。

### 构建环境注意

在 Git Bash 中直接调用 `tools/build_s3_car_app.ps1` 时，继承的 `MSYSTEM=UCRT64` 会让 `idf.py`
打印 “MSys/Mingw is no longer supported” 并**以退出码 0 结束而不编译**（`local-01/build-attempt-01-msys.log`，
镜像时间戳和 SHA256 均未变化）。本环境下 `env -u MSYSTEM` 无效，必须用
`powershell -NoProfile -Command "Remove-Item Env:MSYSTEM; & '<repo>\tools\build_s3_car_app.ps1'"`。
判断构建是否真的发生要看镜像时间戳/摘要，不能只看退出码。

### 尚未验证

实机 Auto 流畅度、呈现索引增量是否恒为 3（跨首尾除外）、间隔 P50/P95、顺延次数、>80 ms 长间隔，
以及换向、暂停/恢复、Auto↔Touch、设置页和 Home 的人工回归。构建、host 测试和启动日志不能代替
这些结论。
