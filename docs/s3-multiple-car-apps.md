# 多 Car Display 配置

`assets/car-apps.json` 是汽车入口配置。`count` 省略时默认 1，本次设为 3；支持 1～8，不能超过 `materials` 数量。改动后执行 `tools/build_s3_car_app.ps1`，构建脚本先生成 `components/CarDisplay/CarAppsConfig.hpp`，再编译。不要手工编辑生成头文件。

| 入口 | 原始素材 | 本地 prepared | SD 目录 |
| --- | --- | --- | --- |
| Car Display 1 | `car-material/2026-10-25/渲染(3).rar`，Lotus 51 | `assets/prepared/lotus-51-720-2026-10-25` | `/cars` |
| Car Display 2 | `car-material/2026-10-26/渲染(4).rar`，LC500 | `assets/prepared/lc500-720-2026-10-26` | `/cars/2` |
| Car Display 3 | `car-material/2026-10-28/本田.rar`，Honda | `assets/prepared/honda-720-2026-10-28` | `/cars/3` |

每个目录有自己的 `frames.carpack`，以及可选的配对 `frames.qoipack`。读取、QOI 来源 CRC 匹配、JPEG 回退、断电后的 previous 恢复均限制在当前入口目录内。三个入口复用汽车图标，通过编号区分，各自持有交互状态；启动仍打开第一个入口。现有 Auto/Touch 参数不变。桌面按每页四个图标计算页数，本次五个应用使用两页。

Clock 独立于汽车入口数量，使用 `car-material/2026-10-25/动画(4).rar` 的 8 帧，解压目录 `tools/s3_clock/imported/2026-10-25`，配置见 `tools/s3_clock/animation.json`。维持本轮开始时的 100 ms 周期。先解压该动画包，然后运行：

```powershell
python tools/generate_s3_clock_frames.py
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build_s3_car_app.ps1
```

准备本地 SD 复制目录（不会连接设备）：

```powershell
python tools/configure_s3_car_apps.py --stage-sd artifacts/s3-multi-car-2026-10-30/sd-root
```

此命令从已有 prepared 文件生成 `cars/` 目录树，并检查 JPEG 包与 manifest 的 SHA256 一致。构建固件不会自动安装 SD 素材。若只有原始 RAR，应先按各包的数字序号排序并采用 `reverse_keep_first` 顺序生成对应 prepared 包，不能按压缩包内部顺序导入。

USB 导入脚本增加 `--slot`（从 1 开始）和 `--prepared`，例如指定第二个槽位时使用 `--slot 2 --prepared assets/prepared/lc500-720-2026-10-26`。新固件通过 `CARUSB SELECT 2` 选择导入及诊断槽位；固件启动后默认槽位 1；SELECT 会保持到下次选择或重启。多入口导入请每次显式传入 --slot，原有客户端可在未切换槽位的固件上继续使用。上传中禁止切换槽位，任意汽车应用使用素材时拒绝开始上传。`QOIPREP`、`QOICHECK` 和 CODEC 也使用所选槽位，不会修改其他入口的 QOI 文件。

本轮仅修改代码、生成本地素材和验证构建。设备烧录、USB 导入、板上 QOI 生成与实际选用证据、桌面翻页及三个入口的屏幕交互需在后续获得硬件授权后进行。
