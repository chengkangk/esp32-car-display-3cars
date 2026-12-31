# 多车型 Car Display

`assets/car-apps.json` 的 `materials` 按顺序配置 Home 入口和对应素材。每条素材生成一个入口，增减车型后重新构建固件。旧配置中的可选 `count` 仍可用于只选用清单开头的指定条数。`tools/build_s3_car_app.ps1` 会根据配置生成 `components/CarDisplay/CarAppsConfig.hpp`。

桌面按入口数和网格容量计算页数。当前每页可放四个入口，单页隐藏分页指示，多页时可左右滑动。下表是一次三车型部署的槽位示例。

| Home 入口 | `car-material/2026-11-8-3car/` 中的压缩包 | SD 目录 |
| --- | --- | --- |
| Benz V-Class | `奔驰vclass染.rar` | `/cars` |
| Benz C63 | `奔驰c63.rar` | `/cars/2` |
| Bentley | `宾利.rar` | `/cars/3` |

- 轻点车辆画面打开 Settings。点 **Home** 关闭当前 Car Display 并返回桌面。
- 首次启动进入清单中的第一辆。通过 Home 或 BOOT 打开车辆后，固件保存该槽位，下次启动直接打开。返回 Home 后仍记住最近打开的车辆。
- 短按 BOOT 按清单顺序循环切换。在 Home 上按 BOOT 时，从最近打开的槽位切到下一辆。

每个 SD 目录需要一个 JPEG 素材包 `frames.carpack`。打包时设置 `preserve_jpeg: true`，按文件名帧号正序封装原始 448×368 JPEG 编码数据。Touch 和 Auto 都读取这个包。解包和打包配置位于 `artifacts/three-car-2026-11-08`。准备本地 SD 目录的命令如下。

```powershell
python tools/configure_s3_car_apps.py --stage-sd artifacts/three-car-2026-11-08/sd-root
```

用 USB 安装素材时，为每套素材指定对应的 `--slot`（按清单从 1 编号）和 `--prepared`。安装工具先发 `CARUSB HOME`，等所有车辆应用关闭，再发 `CARUSB SELECT <槽位>`。固件按本次构建配置的入口数校验槽位，再将素材写到对应目录。

每槽 JPEG 安装并回读通过后即可播放。SD 准备和日常部署只需要 JPEG 包。卡上已有的 QOI 文件会在正常播放时被忽略。
