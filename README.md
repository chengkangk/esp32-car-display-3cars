# ESP32 Car Display

本仓库当前目标是 **ESP32-S3-Touch-AMOLED-1.8 V2**，只启用 Car Display。固件入口为 `firmware/s3-car-app`。开机直接进入汽车展示，使用本仓库现有的 Touch 惯性、手势控制 Auto、后台素材读取和缓存实现。

素材来自 `E:/project/esp32-car-display/car-material/2026-11-2/mr2.rar`。本仓库在 `car-material/2026-11-2/mr2.rar` 保存独立本地副本，在 `assets/source/mr2-2026-11-02/car` 保存解出的 720 张 JPEG；`assets/active-material.json` 定义顺序与 448×368 尺寸。生成的 `assets/prepared/mr2-720-2026-11-02/frames.carpack` 供 `/sdcard/cars/frames.carpack` 使用。

代码、素材准备与部署状态见 [开发记录](docs/car-display-1.8-v2.md) 和 [产品配置](product.json)。VS Code 可通过 `esp32-car-display-new.code-workspace` 打开本仓库。

## 本地开发

1. 运行 `python tools/build_frame_pack.py` 生成本仓库的汽车素材包。
2. 运行 `tools/build_s3_car_app.ps1` 构建 `firmware/s3-car-app`。构建缓存保存在本仓库 `build-s3-app`。
3. 常规应用烧录使用 `product.json` 登记的商家基准清单。烧录器核对实时 MAC、分区表与厂家资源摘要，仅写应用区。SD 素材使用已核对的包并验证设备回读。

此仓库与 `E:/project/esp32-car-display` 独立维护，不从对方构建目录取镜像，也不复制对方源码。本仓库的厂家组件、生成资源、构建目录和设备记录分别保存。
