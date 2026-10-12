# ESP32-S3 1.8 寸 AMOLED 换板准备

日期：2026-10-11。

## 当前证据

- 用户已换开发板。2026-10-11 背面照片明确标注 `ESP32-S3-Touch-AMOLED-1.8 V2`、CO5300、CST820、16 MB Flash、8 MB PSRAM，型号和 V2 版本已确认；具体 SKU 未确认。
- 正面照片显示厂家主界面已启动，包含 Calculator、DrawPanel、Gravitysphere、Clock 图标；不能据此标记触摸精度、IMU、音频或其他应用已验收。
- 用户设备管理器截图显示 `USB 串行设备 (COM4)`；本机执行 `serial.tools.list_ports -v` 同样列出 COM4，USB VID:PID 为 `303A:1001`。端口枚举不能确认芯片型号、Flash 容量或板卡版本。
- 已检查现有工程：目标为 `esp32c5`，板级组件为 `esp32_c5_touch_lcd_1_69`，原工作区使用 COM3 和根目录 `build`。这些配置仅适用于旧板。
- 新板屏幕与触摸官方 quickstart 已用 ESP-IDF 6.0.2 构建通过，目标 `esp32s3`；BSP 固定为 2.0.3。应用二进制为 `build-s3/bsp_quickstart.bin`，大小 732,336 字节；未烧录。
- 厂家 Brookesia 完整应用工程与 quickstart 使用不同依赖：官方 V2 厂家工程明确要求 ESP-IDF `>=5.5,<6.0`，其文档指定 5.5.5。不能将 quickstart 在 6.0.2 上构建成功当作厂家应用工程也构建通过。
- 用户恢复 App 测试后，已补齐目标构建所需子模块并建立独立 Python 环境，使用
  ESP-IDF 5.5.5 与 Xtensa GCC `esp-14.2.0_20260121` 构建汽车 App 系统通过。
  未启用的 OpenThread 子模块仍未补齐，因此源码版本字符串带 `-dirty`；不将该
  目录描述为所有平台和可选功能都已安装齐全的工具链。
- 当前汽车素材配置仍为 `assets/active-material.json` 中的白色 MPV，现有素材及 C5 原型保留。

## 官方标称参数与版本差异

以下来自官方资料，不代表本机硬件实测。

| 项目 | 官方资料 |
| --- | --- |
| 主控 | ESP32-S3，双核 Xtensa LX7，最高 240 MHz |
| 内存 | 16 MB Flash、8 MB PSRAM |
| 屏幕 | 1.8 寸 AMOLED，368×448，QSPI |
| V1 显示 / 触摸 | SH8601 / FT3168 |
| V2 显示 / 触摸 | CO5300 / CST820 |
| IMU | QMI8658 |
| 电源管理 | AXP2101 |
| 存储扩展 | 板载 microSD 卡槽；用户已选择完整汽车素材放 SD 卡 |

官方说明通过产品背面的标签区分 V1/V2。不能根据购买日期推定版本，也不能只把 C5 的编译目标和串口改成 S3/COM4 后烧录。

## 工程组织决定

继续使用 `E:\project\esp32-car-display` 和现有 Git 仓库。已建立驱动验证工程 `firmware/s3-amoled-1.8`、工作区 `esp32-s3-amoled.code-workspace`（COM4）及构建目录 `build-s3`。这些是驱动验证示例，不是最终汽车应用系统。

- 可以复用：汽车 JPEG、素材配置与打包工具、帧包格式、视角循环和旋转控制逻辑。
- 需要适配：板级初始化、屏幕 / 触摸驱动、电源初始化、横屏坐标、显示缓冲与传输方式、分区及启动 / 烧录配置。
- 横屏目标逻辑尺寸为 448×368，现有图片为 280×240。先按原尺寸居中验证，再决定是否等比例缩放；显示变大不会增加素材原始细节。
- C5 的出厂备份只用于原 C5；新板需要独立备份，文件名和设备身份记录分别保存。

## 最新产品行为和开发范围

用户明确要求开机保留应用主界面，汽车展示作为一个 App，点击图标后进入程序，退出后回到主界面。素材独立于应用可执行文件；不采用开机直接进入汽车播放的独占固件。

官方厂家源码可注册 Brookesia App 并处理 run/back/close/pause/resume 生命周期。官方完整固件分区已分配整个 16 MB Flash，当前厂家资源约占满其 6 MB SPIFFS；现有汽车包另外需要 4,895,264 字节。

2026-10-11 用户选择汽车素材放 SD 卡，并说明卡尚未到货，要求先备份厂家固件，后面再开发 SD 卡方案。因此本次完成备份后暂停应用开发和硬件测试，等待用户后续恢复。

本地已取得官方源码提交 `78e13f852929c2ab4f9d5e0ad1c50ea378dbf2b4`。备份完成时
`components/CarDisplay` 还只是未集成草稿；预定 SD 文件位置为 `/cars/frames.carpack`，
厂商导入流程尚未实现。驱动 quickstart 仍未烧录。

同日厂家备份完成后，用户重新插拔 USB 解决黑屏，并明确要求烧录白色汽车测试。
现已建立 `firmware/s3-car-app` 并注册汽车 App，ESP-IDF 5.5.5 构建通过。SD 卡未到
时使用独立 Flash 分区的 90 帧测试包，已通过 COM4 写入并通过摘要校验；用户确认
汽车能显示、Home 能返回。完整 360 帧仍按 SD 方案，旧草稿状态由本次记录取代。
实际写入和真机结果见 `docs/s3-car-app-test.md`。

## 后续顺序与验证状态

1. 型号、V2 标签与驱动示例构建已确认。
2. 新板厂家 Flash 完整备份已完成：16,777,216 字节，esptool 完整传输 MD5、前缀一致性、分区表及 SHA256 均完成核验；未烧录新固件。具体结果和成功命令见 `docs/s3-factory-backup.md`。
3. 汽车 App 已在独立工程中构建和烧录；显示与 Home 返回由用户确认。
4. 等待 SD 卡到货后完成全量素材接入，验证缺卡、缺文件、拔卡及资源释放。
5. 继续按用户恢复范围逐项验收横屏、自动旋转、拖动和运行稳定性。

旧板白点诊断、倾斜验收及其他暂停功能不因换板自动恢复。新板触摸、PSRAM 分配及显示性能未真机验收。

## 资料来源

- [微雪产品文档与版本说明](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.8/)
- [微雪 ESP-IDF 开发说明](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.8/ESP-IDF/)
- [官方资料入口](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.8/Resources-And-Documents/)
- [官方示例仓库](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8)
