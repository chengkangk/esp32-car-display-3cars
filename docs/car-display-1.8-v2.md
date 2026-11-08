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

2026-11-06 对 COM17 / 44:bd:8d:78:2a:e0 完成整片备份、本仓库应用烧录和 FD2 素材安装。备份设备与本地 MD5 均为 b88e632c05a45cf59c1e2f9c21050706；应用只写 0x200000，写入校验及保留区摘要通过。JPEG 包 SHA256 为 dead55fa5de6d92da58e7509b5db0e94378d86b00df51360fa9c7f77806590b8，设备回读通过。匹配 QOI 的 720 帧 RGB565 及 dirty coverage 只读校验通过，最终启动使用 QOI。证据位于 artifacts/fd2-deploy-20261106，实物画面和触控尚待验收。

2026-11-08 在 COM14 / `44:bd:8d:78:b2:a4` 安装 Lotus 素材 `lotus-720-2026-10-25`。JPEG 安装回读通过，QOI 全帧 RGB565 与脏区覆盖校验通过，最终启动日志显示加载了 720 帧、448×368 的 QOI。证据位于 `artifacts/2026-11-08-car-material-2026-10-25-attempt-1`。

2026-11-08 从商家新设备 COM18 / `44:bd:8d:78:b7:1c` 读取 16 MiB 整片镜像。设备与本地 MD5 均为 `b88e632c05a45cf59c1e2f9c21050706`，SHA-256 为 `06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047`。这两个摘要均与 COM17 的预烧录备份记录一致。恢复清单由 `product.json` 的 `supplier_backup` 引用。从已验证镜像导出的 `s3-supplier-flash-baseline.json` 用于常规烧录，通过 `supplier_flash_baseline` 定位。烧录时读取该清单，实时检查目标 MAC、实际分区表和厂家资源。此次设备操作只读备份。
