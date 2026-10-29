# AGENTS.md — ESP32 触控电子汽车摆件

在本仓库使用中文沟通。先检查现有工程、当前改动和任务范围，再推进工作。历史决策与旧版实验记录已归档到 `docs/AGENTS-history-2026-10-15.md`；以下仅列当前有效的约束与操作入口。

## 当前设备与版本

- 目标板型是 **ESP32-S3-Touch-AMOLED-1.8 V2**，预期 16 MiB Flash、8 MiB PSRAM。每次新硬件会话重新枚举 COM，并实时读取芯片、MAC 和 Flash 容量；历史 COM/MAC 仅作线索，不固定使用旧端口。目标以本次明确指定设备或唯一可确定的已授权兼容设备为准，多个目标有歧义时询问。
- 用户明确指定新板时按实测 MAC 绑定该板的独立已验证备份，无适用备份则先备份并验证后继续；不因与历史 MAC 不同而拒绝，也不套用旧板清单。同一连续会话且设备未换接、端口未变、无异常时可复用刚取得的实时身份；换接、端口变化、断连或异常、身份歧义、新会话必须重新识别。
- 历史 COM5 板（MAC `44:bd:8d:78:21:64`）备份清单：`backups/s3-v2-2026-10-14-44bd8d782164/manifest.json`。保留原引导、分区、模型、NVS 和厂家资源；通常只写 `0x200000` 应用分区。
- 历史版本：2026-10-15 烧录镜像在 `artifacts/s3-time-calendar-2026-10-15/`，SHA256 `504f8e784d7287b0e9abf936bd3b0beac571cc975384ec9b2c4aa41c079455b2`。写入及应用槽外摘要通过，启动日志记录到 Time 页面打开，COM5 已释放。年月日→星期→时分滚轮、保存和重启保时仍待用户真机确认；详见 `docs/s3-time-settings.md`。
- 当前素材是 car-3：720 帧、448×368，SD 上 JPEG `frames.carpack` 和与之配对的 QOI `frames.qoipack`。素材与图标记录见 `docs/s3-car-3-material.md`。

## 工作边界

- 用户说“先不要动代码”“不做测试”“先研究”时严格保持分析范围。涉及烧录、串口测试或其他硬件操作，先确认本次授权；用户结束硬件会话或准备拔 USB 时停止并释放串口。
- 当前汽车交互模式为 Auto 和 Touch，Motion/IMU 控制已移除。保留当前已确认的 Auto 目标转速、滑动换向、单击暂停/恢复，以及 Touch 拖动方向、位移映射、手势阈值和惯性参数；具体参数以当前源码和用户最新要求为准。素材更新不得恢复历史 Motion 控制或覆盖现有读取、缓存、发布及刷新优化。
- 不要顺手恢复已暂停的黑屏、静止抖动、帧率或旧板任务。继续 Auto/Touch 性能工作前读 `docs/s3-auto-snapshot-follow-2026-10-28.md`、`docs/s3-storage-profile-2026-10-28.md`，并检查当前源码与本轮版本记录。`docs/s3-motion-fps.md`、`docs/s3-performance.md` 中的旧 Motion 速度和诊断数据仅供历史参考，不作为当前 Auto 参数或实机性能结论。
- QOI 最终验证必须取得当前运行实际选中 RGB565 QOI 解码路径的明确证据，可使用 `decoder=QOI565`、当前源码中成功选用 QOI 后的专用日志或活动解码器状态字段，并确认随后素材就绪且没有回退 JPEG。不强求历史日志字面量；文件存在、QOI 校验通过不代替运行时选用证据。
- 区分源码检查、构建、写入摘要、启动日志、性能测量和实物交互验收。新镜像不能自动继承旧镜像的视觉或手感确认；温缓存或合成数据不能充当正常播放 FPS。
- 保留用户已有工作，先看 `git status`，集中修改。厂家源码被 Git 忽略时，通过 `tools/patch_s3_*.py` 和 `tools/s3_*` 模板维护可重复补丁，并检查重复运行结果。GUI 回调不做阻塞的 RTC、I²C、网络或文件操作。
- 不默认加入远程 OTA、付费服务器或未确认的产品功能。面向厂商的素材导入应尽量无需修改源码；硬件参数和容量以实际板卡、分区和素材测量为准。

## 测试 Subagent 分工

- 每次需要编译、测试或执行验证命令时，主 Agent 必须委派给 `tester` Subagent，固定使用 `gpt-6-luna`，推理强度为 `high`。此规则适用于单元测试、回归测试、构建验证、配置与素材校验，以及已获授权的硬件测试。
- 专用代理配置位于 `C:/Users/ck/.codex/agents/tester.toml`，其中设置 `model = "gpt-6-luna"` 和 `model_reasoning_effort = "high"`；仅测试代理采用此配置，主 Agent 和其他代理保持各自的模型设置。
- 主 Agent 负责需求分析、实现、测试范围与通过标准、失败修复和最终复核。委派时明确工作目录、代码版本、允许执行的命令、输出位置和本次授权边界；等待测试结果后再形成结论。
- 如果当前工具不能按名称选择 `tester`，创建测试 Subagent 时必须显式指定 `model = "gpt-6-luna"`、`reasoning_effort = "high"`，并传入专用代理的测试职责与约束；使用支持独立模型选择的上下文模式，避免继承主 Agent 模型。模型不可用或无法确认指定设置时，报告限制，不擅自改用其他模型执行测试。
- `tester` 直接执行所分配的测试，不再创建测试代理，避免递归委派；不修改源码、测试或配置，仅生成必要的构建产物、临时文件和日志。返回实际命令、退出码、结果及证据路径，失败交由主 Agent 分析和修复。
- 用户说“不做测试”“先研究”或暂停时，不启动测试；此分工不扩大硬件授权。烧录、串口测试和 SD 写入继续遵守本文件的授权与设备识别要求；同一构建目录、串口和 SD 卡不得被多个代理并发操作。

## 实际目标设备应用烧录

仅在用户授权范围内执行。先枚举并识别实际目标，将 `$port` 绑定到本次实测串口，将 `$backupManifest` 绑定到与本次 MAC 匹配且已验证的本板清单；变量须来自本次识别，不直接复制历史值。检查当前工作区和待写镜像。ESP-IDF 5.5.5 构建命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_s3_car_app.ps1
Get-FileHash -Algorithm SHA256 build-s3-app\s3_car_app.bin
```

为每次烧录换一个新的 `$flashOut` 目录并保存镜像副本。烧录脚本使用 **esptool 5.3.1** 的 Python 环境；不同版本的 `write_flash` 调用接口不兼容：4.12 接受参数对象，5.3.1 接受 `addr_data` 和关键字参数。不要把 4.12 的参数对象调用方式传给 5.3.1，否则会在真正写入前报 `TypeError: 'Namespace' object is not iterable`。脚本应按接口签名选择调用方式，并兼容检查过的两个版本。

### 烧录失败排查记录

- 本次首次失败发生在 `write_flash` 参数解析阶段，日志没有 `Writing at ...`，也没有生成 `flash.json`；因此该次没有进入应用分区写入。判断失败是否已写入时，必须依据本次日志和产物确认，不能只看进程退出码。
- 保留失败日志；修复后使用新的 `$flashOut` 目录重试，避免覆盖失败证据或混淆不同尝试的镜像与结果。
- 成功后检查 `flash.json` 的 `write_md5_verified`、`manufacturer_storage_unchanged` 和 `preserved_regions`。只有这些写入证据不能代替启动日志或屏幕交互验收。

```powershell
$flashOut = 'artifacts\s3-app-本次日期与用途'
New-Item -ItemType Directory -Force -Path $flashOut | Out-Null
Copy-Item -LiteralPath 'build-s3-app\s3_car_app.bin' -Destination "$flashOut\s3_car_app.bin"
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' tools\flash_s3_car_app.py --sd-app-only --port $port --backup-manifest $backupManifest --output-dir $flashOut 2>&1 | Tee-Object -FilePath "$flashOut\flash.log"
if ($LASTEXITCODE -ne 0) { throw 'S3 应用烧录失败' }
```

脚本会再次核对芯片、MAC、Flash 容量、备份、分区表与厂家资源，仅写应用分区。检查产物目录 `flash.json` 中的 `write_md5_verified`、`manufacturer_storage_unchanged` 和 `preserved_regions`；需要启动证据时再运行下列命令，完成后释放本次 `$port`：

```powershell
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' tools\capture_s3_startup.py --port $port --output "$flashOut\startup.log"
```

## 详细记录入口

- 时间与 RTC：`docs/s3-time-settings.md`；桌面和 Clock：`docs/s3-desktop-single-page.md`、`tools/s3_clock/`。
- SD 素材、QOI 与图标：`docs/s3-car-3-material.md`；当前 Auto/Touch：`docs/s3-auto-snapshot-follow-2026-10-28.md`、`docs/s3-storage-profile-2026-10-28.md`。历史性能和 Motion：`docs/s3-performance.md`、`docs/s3-motion-fps.md`。
- 电源与屏幕：`docs/s3-display-power.md`；板卡与出厂备份：`docs/s3-migration.md`、`docs/s3-factory-backup.md`。
- 旧版决策、验收和建议：`docs/AGENTS-history-2026-10-15.md`。旧记录中标为“最新”的版本只在其当时日期有效，以本文件和当前用户指示为准。
