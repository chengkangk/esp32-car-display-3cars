# 横屏汽车视角原型

2026-10-09 用户明确要求横屏展示、左右拖动、首尾循环，并参考本地视频要求左右倾斜控制。当前首版实现两种独立控制模式；触摸为上电默认模式。

## 设备操作

1. 横放开发板，画面应为 280×240，车身和倒影完整显示。烧录校验成功后如黑屏，只按一下 RST，不按 BOOT。
2. 左右拖动改变视角；抬起手指后可以继续拖动。一屏宽度累计约转一整圈，正反方向均处理首尾循环。
3. 在同一位置按住约 1 秒，打开模式设置。`Touch` 为触摸，`Tilt` 为倾斜，`Close` 为关闭设置。
4. 选择 `Tilt` 后，保持设备在舒适的横屏姿态静止约 2 秒。提示消失后再左右倾斜。移动会重新等待连续静止校准；可平放桌面校准。
5. 在 Tilt 模式也能长按打开设置，再选择 Touch。切回 Tilt 会重新校准，并以当前汽车视角作为中立位置。

当前灵敏度为物理倾斜 1° 对应视角约 6°，属于可调整原型参数。需要真机核对左右倾斜对应的传感器轴、正反方向、静止抖动和校准效果。未校准不会驱动车辆旋转。

## 软件与存储

- 沿用官方 BSP，ESP-IDF 6.0.2、LVGL 9.2.2、esp_lvgl_adapter 0.7.2、esp_new_jpeg 1.0.2、waveshare/qmi8658 2.0.1。依赖由 `dependencies.lock` 固定。
- `examples/10_Car_Rotation/` 分离素材读取、视角换算和交互/渲染。JPEG 解码在独立任务运行，触摸回调只更新最新帧请求；快速操作可跳过过期请求。
- 原图全部为 280×240。原型素材重新编码为 baseline JPEG，质量 92、4:2:0，保持原尺寸；原文件保留。360 帧数据包 4,115,998 字节，最大单帧 13,031 字节。
- 图片包单独写入 Flash 数据分区，不把全部图片编译进应用。A、B 两个数据分区各 7 MiB；应用从 0x10000 开始、容量 0x1f0000。`partitions_car.csv` 和 `sdkconfig.defaults` 提供同一配置。
- 开机检查头、索引及完整负载 CRC；显示前再次核对单帧 CRC。丢失/损坏素材显示错误提示；帧读取或解码失败保留上一视角。
- 数据包版本为 1，64 字节头、每帧 16 字节索引，格式详见 `tools/build_frame_pack.py`。这是当前原型格式，尚未提供厂商浏览器导入功能。B 分区是容量预留，尚未实现上传、事务切换或断电恢复。

## 构建与烧录

从根目录运行素材生成与验证，使用带 Pillow 12.3.0 的本机 Python：

```powershell
& 'C:\Users\ck\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe' .\tools\build_frame_pack.py
& 'C:\Users\ck\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe' .\tools\test_frame_pack.py
```

应用构建命令见 README。在项目根目录烧录（包括独立素材包）：

```powershell
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32c5 --port COM3 --stub-version 1 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x2000 .\build\bootloader\bootloader.bin 0x8000 .\build\partition_table\partition-table.bin 0x10000 .\build\esp-idf.bin 0x200000 .\assets\prepared\toyota-supra-sequence\frames.carpack
```

普通 `idf.py flash` 仅写入固件，不会安装素材包。已有相同分区表及素材时，后续改应用可只写入 0x10000 的应用文件。

## 验证边界

已通过素材生成与六组异常检查：完整序列、截断、头/索引/负载损坏、越界/重叠、声明容量超限、顺序错误。固件包含正反首尾索引及拖动换算启动自检。设备实际观察及日志结果记录在 `bring-up.md`。

还需观察：横屏方向、完整车身/倒影和颜色；连续双向拖动首尾是否自然衔接；快速拖动松手后是否立即停在最新视角；模式按钮能否点中；Tilt 静止校准、左右倾斜、回中与静止抖动。未完成长期稳定性验收、所有帧逐帧人工检查、素材导入和电池测试。
