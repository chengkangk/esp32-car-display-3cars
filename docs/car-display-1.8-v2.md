# 1.8 V2 Car Display 开发记录

2026-11-05 用户确认本项目现在使用与 `E:/project/esp32-car-display` 相同的 ESP32-S3-Touch-AMOLED-1.8 V2，并指定 `E:/project/esp32-car-display/car-material/2026-11-2` 为素材来源。当前只保留 Car Display，不从另一仓库复制源码。

## 本次改动

- 启用本仓库已有的 `firmware/s3-car-app` 和 `components/CarDisplay`，开机自动进入 Car Display。保留该实现已有的 Touch 拖动惯性、手势控制 Auto、后台解码与缓存。
- 启动入口只注册 Car Display。应用内的设置页可切换 Auto/Touch 和调整亮度。
- `assets/car-apps.json` 只配置一个汽车实例。素材 `mr2.rar` 从用户指定目录独立复制到本仓库的忽略目录，解出 720 张原始 JPEG；`assets/active-material.json` 定义 `1,720,719,...,2` 的播放顺序和 448×368 尺寸。

## 验证边界

`python tools/build_frame_pack.py` 已生成并校验 720 帧、448×368 的素材包，大小 34,860,372 字节，SHA-256 为 `6ef9d0d1c32520364966cdb1a2701e86604fe5312b89d553df6ab6cccf7c7663`，日志为 `artifacts/car-only-2026-11-05/material-build.log`。

`tools/build_s3_car_app.ps1` 首次运行因本仓库原脚本指向不存在的 ESP-IDF 路径，在构建前退出；脚本改为使用已安装的共享 ESP-IDF 5.5.5 工具链和本仓库独立构建目录后，仅重试失败的构建。重试退出码 0，镜像为 `build-s3-app/s3_car_app.bin`，大小 `0x263d70`，应用分区容量 `0x680000`，余量 `0x41c290`；日志为 `artifacts/car-only-2026-11-05/firmware-build-retry.log`。配置阶段有不阻断的 `ESP_ROM_ELF_DIR` 与两个旧 Xiaozhi Kconfig 提示。

2026-11-05 已识别 COM16、MAC `44:bd:8d:78:af:78`、16 MiB Flash；整片备份的本地和设备 MD5 均为 `51cf74a88efd646eb5c87d9e52893353`，记录见 `backups/s3-v2-2026-11-05-44bd8d78af78-verified/manifest.json`。实测 factory 为 `0x200000`、8 MiB。仅写入应用分区，写入校验通过且厂家存储及保留区域摘要未变，记录见 `artifacts/car-flash-2026-11-05/app-write/flash.json`。

15 秒启动日志 `artifacts/car-flash-2026-11-05/startup.log` 显示 Car Display 自动启动、SD 挂载并加载 720 帧 QOI；本次未写 SD，尚未确认卡上素材与指定素材包相同。实物画面和触控尚待验收。

2026-11-05 电池图标与 PWR 功能适配后重新构建并烧录 COM16 / 44:bd:8d:78:af:78。镜像 SHA256 2268f3566818c74e8f09423afa26bf306bfe7ad09ef0ca2c9b13bad6f213f343，应用写入校验及保留区摘要通过；启动日志报告短按关机、128ms 硬件开机和素材就绪。日志位于 artifacts/power-battery-2026-11-05。电池图标显示及实际 PWR 开关机尚待实物验收。
