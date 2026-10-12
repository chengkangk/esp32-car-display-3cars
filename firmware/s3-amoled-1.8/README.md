# ESP32-S3-Touch-AMOLED-1.8 V2 初始工程

这是同一汽车摆件仓库中的独立 S3 工程。当前为官方 `00_bsp_quickstart` 示例，用于准备显示、触摸和亮度的首次验证；尚未接入汽车播放。

## 来源和依赖

- 官方仓库：<https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8>
- 固定提交：`78e13f852929c2ab4f9d5e0ad1c50ea378dbf2b4`。
- 来源目录：`examples/esp-idf/00_bsp_quickstart`。
- 原始示例及 Apache-2.0 许可证保留；本地将 BSP 依赖从 `^2.0.3` 固定为 `2.0.3`。传递依赖以本工程生成的 `dependencies.lock` 为准。
- 当前工具链：ESP-IDF 6.0.2，目标 `esp32s3`。
- 用户背面照片明确标注 V2、CO5300、CST820、16 MB Flash、8 MB PSRAM；照片不是 Flash / PSRAM 实测。

## 本机工作区和构建

在 VS Code 中打开仓库根目录的 `esp32-s3-amoled.code-workspace`。它选择 COM4，构建目录为根目录 `build-s3`。C5 的原工作区继续使用其原配置。

```powershell
. 'C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1'
$env:PATH = 'C:\Espressif\tools\git\cmd;' + $env:PATH
Set-Location 'E:\project\esp32-car-display\firmware\s3-amoled-1.8'
idf.py -B 'E:\project\esp32-car-display\build-s3' build
```

该命令只编译，不烧录。新板烧录前应先独立备份当前 Flash；旧 C5 备份不能用于 S3。

## 示例预期行为

官方示例以原生竖屏显示运行内存、亮度滑块和 SD 状态；可通过触摸调整亮度。它会尝试挂载 SD 卡，如果插入了可用卡，会写入或覆盖卡根目录的 `bsp.txt`；首次仅验证显示与触摸时不需要插卡。SD 卡测试不属于汽车项目当前已选定的存储方案。

默认保留官方验证分区（8 MB 应用、4 MB SPIFFS），不能据此判断现有汽车素材已经能安装。接入素材前需要重新核算分区和固件预算。

首轮验收观察：画面完整、颜色正常、触摸亮度滑块跟随手指、调整后亮度变化。首次显示验证通过后再做汽车横屏及触摸坐标适配。构建成功不能代替这些真机检查。

换板背景、官方参数和迁移范围见仓库根目录 `docs/s3-migration.md`。
