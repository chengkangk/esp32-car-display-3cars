# 2.rar 素材替换

2026-10-10 用户要求将当前汽车素材替换为 `2.rar`，随后明确要求烧录。仅恢复这次素材安装和显示检查；此前白点问题和倾斜验收仍未完成。

## 原始素材

- 第一帧为黑底白色 MPV，带完整倒影；具体车型未确认。
- 压缩包大小：10,136,288 字节，SHA256：`7849cbbde9f43d1650c62066a1739dcff0dc9af55093f5ef5c5f61c81ccb20cb`。
- 图片：360 张 JPEG/RGB，全部 280×240，`start.bip.4.1.jpg` 至 `start.bip.4.360.jpg`，无缺号或重复编号。
- 原图合计：10,077,798 字节。已核对压缩包内路径及类型，只解压 JPEG 到 `assets/source/material-2/`；MP4 不用于设备展示。
- 全部图片通过 Pillow 结构检查；逐帧记录在同目录 `inspection.json`。原 Toyota Supra 图片和历史测试记录保留。

## 当前选中素材

`assets/active-material.json` 指向新素材。`tools/inspect_frames.py`、`tools/build_frame_pack.py` 和 `tools/test_frame_pack.py` 默认读取该配置。检查原图时按数字编号排序；打包时按配置中的 `frame_order` 调整顺序。

首次烧录后，用户确认白色 MPV 显示正常，但拖动方向相反。因此当前配置使用 `reverse_keep_first`：源图顺序为 `1, 360, 359, …, 2`，保持初始视角，反转环绕方向，最后再循环到第 1 帧。固件的屏幕和触摸坐标设置保持不变。

从项目根目录执行，使用已安装 `tools/requirements-assets.txt` 依赖的 Python：

```powershell
python tools/inspect_frames.py
python tools/build_frame_pack.py
python tools/test_frame_pack.py
```

生成文件：`assets/prepared/material-2-sequence/frames.carpack`，清单为同目录 `manifest.json`。

| 项目 | 实测结果 |
| --- | --- |
| 编码 | baseline JPEG，质量 92，4:2:0 |
| 帧数与尺寸 | 360 帧、280×240，保持原图尺寸 |
| 包大小 | 4,895,264 字节 |
| 最大/最小单帧 | 16,424 / 7,650 字节 |
| 素材分区容量 | 7,340,032 字节，剩余 2,444,768 字节 |
| 修正帧序后的包 SHA256 | `ad3afb1e51aa9733eec1990953619f840f596862abc8d8082f849bc9e732f60c` |

六组素材包检查通过：完整序列、截断、头/索引/负载损坏、越界/重叠、容量超限、顺序错误。未改变固件的触摸方向、屏幕方向和灵敏度。修正帧序后，用户已确认显示正常、拖动方向正确；未单独完成首尾接缝及全部视角逐帧验收。

## 本次烧录

烧录前从 COM3 的 ESP32-C5 rev 1.2 读取并解析实际分区表，确认 `frames_a` 为 `0x200000`、容量 `0x700000`。读取文件保存在本地 `backups/partition-table-before-material-2-2026-10-10.bin`。

只替换 `frames_a` 数据，保留应用、配置、B 分区和出厂 Flash 备份。无需重新编译固件。烧录命令：

```powershell
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32c5 --port COM3 --stub-version 1 --before default-reset --after hard-reset write-flash 0x200000 .\assets\prepared\material-2-sequence\frames.carpack
```

首次烧录日志：`artifacts/material-2-2026-10-10/flash.log`，4,895,264 字节写入完成，esptool 摘要校验通过。首包 SHA256 为 `3e3b0a37107321cc8186c3f91af6e6fdf5ff75babfe9b37e2274e05b744d1d30`。用户确认显示正常；串口记录多个视角的读取、解码和渲染成功，见 `startup.log`。

帧序修正版烧录日志：同目录 `flash-direction-fixed.log`。4,895,264 字节写入完成，耗时 47.3 秒，esptool 报告 `Hash of data verified`。用户复位后明确确认“方向正确，显示正常”。本次素材替换和烧录已完成。

历史单张图片示例 `09_Car_Image` 和 `tools/prepare_single_frame.py` 继续用于原 Supra 的诊断记录；当前上电启用的 `10_Car_Rotation` 从独立素材分区读取新素材。
