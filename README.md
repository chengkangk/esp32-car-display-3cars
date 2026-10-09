# ESP32 触控汽车摆件

当前阶段：2026-10-09 用户暂停硬件项目，可能更换开发板。微雪 ESP32-C5-Touch-LCD-1.69 的 RGB 显示、触摸坐标、单张 Supra 图片，以及横屏居中和拖动方向已通过用户观察，卡顿有所改善。车身周围白点仍未解决，左右倾斜模式尚未验收；当前代码为诊断原型。完整 16 MB 出厂 Flash 备份保留在本地。

## 从 GitHub 获取

仓库：https://github.com/chengkangk/esp32-c5-car 。保留原有 README 提交历史，源码、360 张原始 JPEG、素材工具、依赖锁文件和测试记录纳入 Git。

构建目录、下载的组件、Flash 备份、固件二进制、重复压缩包、生成的 `frames.carpack` 和视频诊断图不上传；这些文件在本机保留。克隆后先用 `tools/build_frame_pack.py` 生成素材包，再按 [横屏原型说明](docs/car-rotation.md) 构建和烧录。素材工具依赖见 `tools/requirements-assets.txt`。README 下方的工具链绝对路径和 COM3 是本机配置，其他电脑需按实际安装位置调整。

日常修改后，在仓库根目录执行；提交前先核对 `git status` 和暂存内容：

```powershell
git add .
git diff --cached --stat
git commit -m "说明这次修改"
git push
```

## 打开工程

在 VS Code 中选择“文件 → 从文件打开工作区”，打开根目录的 `esp32-car-display.code-workspace`。

工作区直接打开官方 ESP-IDF 工程，并设置构建目录为 `E:/project/esp32-car-display/build`、串口为 `COM3`。使用较短的输出路径，避免 Windows 文件路径过长。如果移动工程，需要同步修改工作区中的构建目录。如果重新插拔后端口变化，请重新选择实际端口。

## 本机命令

在 VS Code 的 PowerShell 终端执行：

```powershell
. 'C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1'
$env:PATH = 'C:\Espressif\tools\git\cmd;' + $env:PATH
Set-Location 'E:\project\esp32-car-display\vendor\ESP32-C5-Touch-LCD-1.69-main\example\esp-idf'
idf.py -B 'E:\project\esp32-car-display\build' build
```

出厂 Flash 已完成备份。当前应用和汽车素材使用独立分区；完整安装需要同时写入素材包，命令与测试步骤见 [横屏汽车视角原型](docs/car-rotation.md)。本机使用 esptool 5.3.1 的 legacy stub。

```powershell
$env:ESPTOOL_STUB_VERSION = '1'
idf.py -B 'E:\project\esp32-car-display\build' -p COM3 monitor
```

当前代码启用横屏原型：280×240 显示黑底红色 Toyota Supra，默认左右拖动切换视角；长按约 1 秒打开设置，选择 Tilt 后静置约 2 秒，再左右倾斜。素材包约 4.12 MB，保留原始尺寸，详情见 [素材检查说明](docs/toyota-supra-assets.md)。若烧录校验已通过但画面没有出现，只按一下 RST（不按 BOOT）启动。

此前 RGB 示例每秒切换红、绿、蓝，已通过用户观察及日志验证；固件产物在本机保留于 `artifacts/rgb-test-2026-10-09/`。触摸测试已通过用户观察，并捕获按下、移动、松开日志，操作见 [触摸测试说明](docs/touch-test.md)，本机固件位于 `artifacts/touch-test-2026-10-09/`。单张汽车图片固件在本机位于 `artifacts/car-image-2026-10-09/`。Git 仓库只保存这些固件的参数和摘要记录。用 `Ctrl+]` 退出日志监视器。

如果烧录提示串口占用，退出已有串口监视器再执行。若提示连接失败，先检查实际 COM 号、数据线和供电；仍失败时，按住 BOOT，按一下 RST，松开 BOOT，检查下载模式下的端口再重试。不要使用 `erase-flash`。

## 工程来源和修改

- 官方仓库：https://github.com/waveshareteam/ESP32-C5-Touch-LCD-1.69
- 板卡资料：https://docs.waveshare.net/ESP32-C5-Touch-LCD-1.69/
- 获取日期：2026-10-09；下载的是当日 `main` 分支 ZIP，不是已固定的 Git 提交。
- 原始压缩包：`waveshare-official-main.zip`；SHA256 为 `06D33581471C0DF03F2FFA7DE9831F6C8C732BC8B8D2754A1E003C9FC2B8D8FF`。
- 官方源码和许可证保留在 `vendor/ESP32-C5-Touch-LCD-1.69-main/`。
- `main/main.c` 当前启用 `EXAMPLE_CAR_ROTATION=1`，其余示例宏均为 `0`；RGB、触摸和单张图片示例已验证并保留。下载的原始代码启用蜂窝界面。
- 新增 `examples/08_Touch_Coordinates/`，沿用官方 BSP 和 LVGL 输入，不修改板级触摸坐标变换；显示 5 个目标、当前落点和按下/松开状态。
- 新增 `examples/09_Car_Image/`，仅为硬件诊断嵌入一张 98,880 字节 RGB565 图片；不将全部图片编译进固件作为产品素材方案。
- 新增 `examples/10_Car_Rotation/`，实现有界素材读取、CRC 校验、后台 JPEG 解码、横屏触摸和倾斜模式。`partitions_car.csv` 提供 2 MiB 启动/应用预算与两个 7 MiB 素材分区；尚未实现厂商素材导入。
- `CMakeLists.txt` 将最低 CMake 版本改为 3.16，并将对象路径上限从 128 改为 240；实际构建输出放在工程根目录，处理已复现的 Windows 路径过长错误。
- `sdkconfig.defaults` 删除了不适用于 C5 的三个 ESP32-S3 缓存选项和当前 LVGL 不识别的 `LV_BUILD_DEMOS`；保留官方 C5 屏幕、Flash 和 PSRAM 配置。
- 板级组件 `components/esp32_c5_touch_lcd_1_69/CMakeLists.txt` 显式声明 `esp_driver_ledc`、`esp_driver_i2s` 和 `esp_driver_tsens`，修复 ESP-IDF 6.0.2 下驱动头文件不可见的问题。板级引脚保持官方示例配置。
- `dependencies.lock` 记录本次实际解析的依赖版本，应与工程一起保留；不要手工修改 `managed_components`。

## 设备与验证记录

详见 `docs/bring-up.md`。出厂界面的显示和触摸初步通过，自行编译的 RGB 显示、触摸位置、拖动和松手状态、单张汽车图片完整显示已通过真机观察；未进行正式触摸精度或长时间稳定性验收。

## 出厂备份与恢复

2026-10-09 已成功备份实际设备的完整 Flash：

- 文件：`backups/factory-flash-2026-10-09.bin`，16,777,216 字节。
- SHA256：`8371710ea951251c48c80cee9d0e31bfc8351317f04af1b1b81536eaad7039cf`，另存于同名 `.sha256` 文件。
- esptool 已核对全量传输 MD5；备份前缀与此前已校验的 720,896 字节及独立读取的前 1 MB 完全一致。
- 当前使用的 vivo Type-C 线已完成本次全量读取，可继续使用。
- 备份完成后已烧录 RGB 测试；备份文件保持原样，恢复操作尚未实测。备份包含设备配置，应保留在本地。

默认 stub 的全量读取在工具环境和 VS Code 直接执行时均停在约 770 KB。使用 esptool 5.3.1 内置 legacy stub（参数 `--stub-version 1`）完成全量读取，耗时 154.8 秒。此配置在当前设备上读取成功，随后 RGB 测试烧录与写入校验也成功，原读取失败的根因尚未确认。

本次成功命令如下；再次执行前另选输出文件名，避免覆盖现有备份：

```powershell
Set-Location 'E:\project\esp32-car-display'
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32c5 --port COM3 --stub-version 1 --before default-reset --after hard-reset read-flash --no-progress 0x0 0x1000000 .\backups\factory-flash-2026-10-09.bin
```

若自动连接失败，保持 USB 连接，按住 BOOT，按下并松开 RST，等 1 秒后松开 BOOT；核对 COM 号，再将命令中的 `--before default-reset` 改为 `--before no-reset`。

`tools/backup_flash.py` 和 `.partial.bin` 保留为早期诊断记录，分块脚本未完成全量验证；现在优先使用上述已成功的官方 CLI。项目内 `tools/esptool-5.5.0/` 是独立安装的备用工具，未用于本次成功备份，未改动 ESP-IDF 自带的 5.3.1 环境。

需要恢复时，在工程根目录执行以下命令。它会覆盖设备 Flash 全部内容，仅用于恢复本次备份的同一设备；恢复流程尚未实测。

```powershell
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32c5 --port COM3 --stub-version 1 --before default-reset --after hard-reset write-flash 0x0 .\backups\factory-flash-2026-10-09.bin
```

官方另提供恢复镜像，在本机保留于 `vendor/ESP32-C5-Touch-LCD-1.69-main/firmware/`，未上传 Git；该镜像与实际设备备份前缀不同，不能当作本次设备的原样备份。
