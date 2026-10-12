# 横屏汽车视角原型

设备状态更新：2026-10-10 已按用户要求恢复完整出厂备份，厂家主界面经用户确认。本文的汽车固件和素材保留本地，当前未运行在设备上。

2026-10-09 用户明确要求横屏展示、左右拖动、首尾循环，并参考本地视频要求左右倾斜控制。2026-10-10 用户进一步要求开机自动旋转当前车型。当前提供 Auto、Touch、Tilt 三种控制模式，上电默认 Auto；周期按用户最新要求设为约 15 秒一圈。菜单点击问题仍未解决，用户要求优先处理自动旋转。

2026-10-10 当前选中素材已改为 `2.rar`，配置位于 `assets/active-material.json`，包位于 `assets/prepared/material-2-sequence/frames.carpack`。原 Supra 数据保留；下面旧容量数值属于原 Supra 测量，当前包为 4,895,264 字节，详见 [新素材记录](material-2-assets.md)。

## 设备操作

1. 横放开发板，画面应为 280×240，车身和倒影完整显示。烧录校验成功后如黑屏，只按一下 RST，不按 BOOT。
2. 上电自动循环旋转当前车型，约 15 秒一圈；按住屏幕时暂停，松开继续。打开菜单时暂停，关闭后从当前视角继续，不补播暂停期间的动作。
3. 在同一位置按住约 1 秒，打开模式设置。左上 `Auto` 为自动播放，右上 `Touch` 为触摸，左下 `Tilt` 为倾斜，右下 `Close` 为关闭设置。标题显示当前模式。选择 Touch 后左右拖动改变视角，一屏宽度累计约转一整圈，正反方向均处理首尾循环。重启重新选中 Auto。
4. 选择 `Tilt` 后，保持设备在舒适的横屏姿态静止约 2 秒。提示消失后再左右倾斜。移动会重新等待连续静止校准；可平放桌面校准。
5. 在 Tilt 模式也能长按打开设置，再选择 Touch。切回 Tilt 会重新校准，并以当前汽车视角作为中立位置。

当前灵敏度为物理倾斜 1° 对应视角约 6°，属于可调整原型参数。需要真机核对左右倾斜对应的传感器轴、正反方向、静止抖动和校准效果。未校准不会驱动车辆旋转。

## 自动播放与连续渲染（2026-10-10）

自动播放按实际经过时间推进视角，15 秒一圈，不按解码次数推进。显示任务以约 33.3 毫秒为目标周期；解码任务提前读取相邻视角，通过六个 PSRAM 帧槽缓存避免每次显示都等待 JPEG 解码。

当前 Auto 每隔两个源帧选取插值端点，并按实时视角计算 RGB565 混合权重。360 帧原素材保留，Touch/Tilt 仍请求对应源帧；Auto 使用其中 180 个视角作为端点，插入均匀的混合画面。这是图片淡化过渡，不是生成真实三维中间视角，重影程度仍须用户观察。

普通汽车画面直接发送到已配置横屏的 ST7789，使用内部 DMA 条带（48 行），逐条等待 SPI 完成才复用。GUI 和直接绘制共用 BSP 显示锁；解码通过单槽最新请求预取，不等待该显示锁。缓存元数据另用互斥锁，正在传输及菜单引用的帧不能被解码覆盖。菜单使用 LVGL 的 40 行分块缓冲。每个任务周期阻塞让出处理器，像素导出诊断关闭（`CAR_FRAME_DIAGNOSTICS=0`）。

本地固件与记录：`artifacts/autoplay-paced-15s-2026-10-10/`，当前写入日志 `flash-prefetch.log`，运行日志 `runtime-prefetch.log`。该日志约 45 秒窗口内记录约 26.0～28.7 次/秒刷新，缓存未命中计数为 0，仍有约 54～67 毫秒的较长刷新间隔；未发现该窗口中的解码错误、显示错误或看门狗报错。15 秒周期按时间推进，缓存及刷新数不决定一圈时长。软件自检覆盖首尾、空序列、非偶数帧数和 RGB565 通道混合；烧录写入校验通过。此版视觉顺滑程度尚未获得用户确认，不能写成稳定 30 FPS 或已经丝滑。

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
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32c5 --port COM3 --stub-version 1 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x2000 .\build\bootloader\bootloader.bin 0x8000 .\build\partition_table\partition-table.bin 0x10000 .\build\esp-idf.bin 0x200000 .\assets\prepared\material-2-sequence\frames.carpack
```

普通 `idf.py flash` 仅写入固件，不会安装素材包。已有相同分区表及素材时，后续改应用可只写入 0x10000 的应用文件。

## 验证边界

已通过素材生成与六组异常检查：完整序列、截断、头/索引/负载损坏、越界/重叠、声明容量超限、顺序错误。固件包含正反首尾索引及拖动换算启动自检。设备实际观察及日志结果记录在 `bring-up.md`。

还需观察：横屏方向、完整车身/倒影和颜色；连续双向拖动首尾是否自然衔接；快速拖动松手后是否立即停在最新视角；模式按钮能否点中；Tilt 静止校准、左右倾斜、回中与静止抖动。未完成长期稳定性验收、所有帧逐帧人工检查、素材导入和电池测试。
