# ESP32 Car Display 1.8 V2

本仓库独立维护 **ESP32-S3-Touch-AMOLED-1.8 V2** 的 Car Display 固件。设备开机直接进入汽车展示，支持 Touch 和 Auto 两种模式。

- 固件工程位于 `firmware/s3-car-app`。常规烧录直接验证目标设备分区，只写应用区。
- [素材配置](assets/active-material.json)定义默认素材包的来源、帧序和尺寸。
- 素材安装、应用烧录和设备验证见[开发与部署记录](docs/car-display-1.8-v2.md)。

## 本地构建

在仓库根目录用 PowerShell 执行：

```powershell
.\tools\build_s3_car_app.ps1
```
