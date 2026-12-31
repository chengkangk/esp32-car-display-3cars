---
name: 3material-flash
description: 为 E:/project/esp32-car-display-3cars 的 1.8 V2 Car Display 部署固件及原始 JPEG 汽车素材。输入一个共用素材目录，再提供一组或多组 App 名称与压缩包文件名，按实际组数配置和安装。
---

# 多车型素材和固件部署

仅用于 `E:/project/esp32-car-display-3cars`，中文沟通。读取本仓库当前 `AGENTS.md`、`git status --short --branch`、`product.json`、`docs/s3-multiple-car-apps.md`、`docs/car-display-1.8-v2.md` 和相关工具，保留已有改动。使用本仓库的源码、素材副本、构建产物和设备记录。

## 参数

第一个位置参数是共用素材目录，后面依次填写一组或多组「App 名称、压缩包文件名」。含空格的参数用引号括起来。素材组数 `N` 由完整参数对的数量决定。

```text
$3material-flash <素材目录> <App名称> <压缩包文件名> [<App名称> <压缩包文件名> ...]
$3material-flash "E:/project/esp32-car-display-3cars/car-material/2026-11-8-3car" "Benz V-Class" "奔驰vclass染.rar" "Benz C63" "奔驰c63.rar" "Bentley" "宾利.rar"
```

素材目录可用绝对路径或相对本仓库的路径。每组 App 名称去除首尾空白后须非空且互不重复，压缩包填写该目录中的含扩展名文件名。参数缺失、存在未配对项、路径不存在、归档损坏或归档内汽车序列无法确定时，请用户补充。示例只用于说明输入格式。

输入顺序对应槽位 `1..N`。第 1 槽目录是 `/sdcard/cars`，其余槽位是 `/sdcard/cars/<槽位号>`。只准备、研究或修改技能的请求不授权设备操作。明确调用本技能进行部署时，按用户授权的范围执行以下流程。

## 准备

1. 确认当前检出的源码在省略 `count` 时按整个 `materials` 清单生成车型配置，部署工具和固件支持本次全部槽位，桌面能按车型数分页。若所需支持只在其他分支，报告当前分支及缺少的支持，在修改配置或操作设备前停止。
2. 建立独立的 `artifacts/<日期>-multi-material-<尝试>/`，记录每组原始路径、归档摘要和对应槽位。检查归档内容与完整性，安全解压所需帧到本仓库独立目录，保留原始素材。对每组识别连续帧号、格式、尺寸和方向。使用 `tools/build_frame_pack.py --config <仓库内配置>` 为各槽生成 JPEG 包和清单，参照 `artifacts/three-car-2026-11-08/*-material.json` 和素材工具设置正则、尺寸、顺序及容量。使用 `preserve_jpeg: true` 保留原始 JPEG 编码数据。仅在来源与内容一致时复用旧包，校验 SHA-256、帧数、尺寸及包校验信息。
3. 按输入顺序将每组 `name`、`archive` 和本仓库内 `prepared` 路径写入 `assets/car-apps.json` 的 `materials`，省略 `count`，保留用户其他未提交工作。使用 `tools/build_s3_car_app.ps1` 构建，核对生成的 `components/CarDisplay/CarAppsConfig.hpp` 的车型数、名称和目录与输入一致。记录本仓库 `build-s3-app/s3_car_app.bin` 的大小和 SHA-256。仅在能证明镜像与当前源码、资源和全部车型配置一致时复用已有镜像。
4. 烧录或 SD 写入前，确认当前镜像的 Touch 和 Auto 直接打开各槽位的 JPEG 包，核对 `CARUSB SELECT` 的目标目录与各槽清单一致，并确认安装前会检查 SD 剩余空间。无法确认槽位映射时停止并报告。通过串口选槽即可。

## 设备部署

按当前仓库 `AGENTS.md` 把必要的构建、测试、验证命令及已授权的硬件操作委派给 `tester`（`gpt-6-luna`、`high`），给出仓库目录、允许命令、日志目录、通过标准和硬件边界。源码、测试和配置修改由主 agent 负责。同一串口、构建目录和 SD 由一位执行者独占。

每次会话枚举 COM，实测 ESP32-S3 芯片、MAC 和 Flash 容量。多个候选且无法定位时询问用户。写前报告设备身份、镜像摘要、拟写范围和全部槽位的素材摘要。使用本仓库 `tools/flash_s3_car_app.py --sd-app-only --port <COM> --expected-mac <实测MAC> --output-dir <独立目录>`。烧录器核对实测分区表，确认写入及擦除完全位于 factory 分区。核对 `flash.json` 的写入校验和擦除范围外保留区摘要。只有用户明确要求备份才整片读取。失败、身份或保护区异常时停止并保留日志。

首次启动检查应用、SD 挂载和安装服务。依输入顺序对槽位 `1..N` 分别运行 `tools/install_s3_sd_material.py --port <COM> --slot <槽位号> --prepared <该槽位目录> --output <独立日志目录>` 安装 JPEG，核对每份 `install.json` 的目标路径、大小、帧数、SHA-256、回读及载荷校验。每槽保存独立证据并保留 SD 上的其他文件。日常部署只安装原始 JPEG 包。

最后采集启动日志，核对 SD 挂载、车型入口数、桌面页数、实际打开的槽位和 JPEG 素材路径、帧数及尺寸。报告全部槽位映射、逐槽 JPEG 安装回读、设备身份、实测分区与保护区、镜像摘要及启动结果。画面、触控、滑动翻页或手动切换若未实测，按实况注明。用户指定仅更新应用或不写 SD 时，按指定范围执行，并报告实际完成的步骤。
