# Toyota Supra 素材检查与单张显示

检查日期：2026-10-09。用户将素材包改名为 `Toyota-supra.rar`，保留原压缩包与解压后的原图，未覆盖原始图片。

本页保留原 Supra 的历史测试记录。2026-10-10 当前素材已切换为 `2.rar`，见 [当前素材说明](material-2-assets.md)。下方检查及序列打包工具现在默认读取 `assets/active-material.json`；历史单张图片工具仍用于 Supra 诊断。

## 实测素材

| 项目 | 实测结果 |
| --- | --- |
| 压缩包大小 | 9,132,259 字节 |
| 压缩包 SHA256 | c3acffa7aabb39cb7f4b6bdb7c4226a0621005901b80dac7dd734152c4c81751 |
| 图片数量 | 360 张 |
| 格式与颜色 | 全部 JPEG、RGB |
| 尺寸 | 全部 280×240 |
| 编号 | `start.bip.2.1.jpg` 至 `start.bip.2.360.jpg`，无缺号或重复编号 |
| 原图总大小 | 9,150,509 字节（约 8.73 MiB） |
| 其他文件 | `start.bip.2.mp4`，不计入图片总大小，不纳入设备当前测试 |

使用 Windows tar 列出并核对压缩包路径和条目类型后，解压至 `assets/source/toyota-supra/`。使用 Pillow 12.3.0 检查全部 JPEG 的结构、尺寸与编号，结果记录于 `inspection.json`。按数字编号排序；字符串排序会把第 10 帧排在第 2 帧之前。

这次检查确认文件结构可读，尚未验证所有帧的视角连续性、正反方向、首尾接缝或设备端 JPEG 解码性能。

## 单张真机测试

取第 1 张原图，等比例缩小为 240×206，在 240×280 屏幕上居中显示，保留整个画面，黑色留边。转换为 RGB565 小端原始像素，仅此一张嵌入诊断固件，大小 98,880 字节。屏幕上方显示 `TOYOTA SUPRA`，下方显示 `FRAME 1 / 360`。

源图 SHA256：`e4e1426ef2c4bce05352601baeb5935deb0cead019fa1059abd4308c0179ad1e`。

转换文件 SHA256：`c764d98428af81774e62690d631c6683b88958a1c401047bdf8b1442f74fc83c`。

生成脚本为 `tools/prepare_single_frame.py`，运行环境为本机 Codex bundled Python 和 Pillow 12.3.0。预览与转换记录位于 `assets/prepared/toyota-supra-single/`；工程中的数据和尺寸头文件位于 `main/examples/09_Car_Image/assets/`。

```powershell
& 'C:\Users\ck\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe' .\tools\inspect_frames.py
& 'C:\Users\ck\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe' .\tools\prepare_single_frame.py
```

观察项：车身应为红色，方向与原图一致，整辆车和倒影可见，没有明显拉伸、裁切、颜色颠倒或花屏。这是静态画面测试，拖动不会切换视角。

实际构建、烧录及真机观察结果记录在 `docs/bring-up.md`。

## 容量边界

360 张原始 JPEG 合计 9,150,509 字节；全部转换为当前尺寸的 RGB565 会需要 35,596,800 字节，超过 16 MB Flash，不能把此测试方案直接扩展为全套原始像素素材。

设备实测 16 MB Flash。此前单张测试采用官方单应用分区；横屏原型改用两个各 7 MiB 的素材分区。原始 JPEG 总计 9,150,509 字节，超过单个分区，需要转换。PSRAM 不能作为断电保留素材的存储。

## 横屏序列包（2026-10-09）

依据用户明确要求，保持原图 280×240 横屏，不再缩成竖屏内的 240×206。360 张图按数字编号重新编码为 baseline JPEG（质量 92、4:2:0）；这会重新压缩图片，原始 JPEG 和 RAR 均保留。

- 文件：`assets/prepared/toyota-supra-sequence/frames.carpack`。
- 大小：4,115,998 字节；单帧 8,148～13,031 字节，能放入 7,340,032 字节素材分区。
- SHA256：`5bfcf76ac247e211a536cd3bb3b0cb8aa4d58df656f790bc8b5e7099e4537274`。
- 清单：同目录 `manifest.json`；生成及校验脚本 `tools/build_frame_pack.py`，异常检查 `tools/test_frame_pack.py`。
- 已写入设备 A 分区地址 0x200000，esptool 写入摘要校验通过。是否正常读取、解码及交互以真机记录为准。

原型格式独立于固件，当前由本机脚本生成及烧录。厂商无需修改源码的浏览器导入流程尚未实现；B 分区仅预留容量。操作及完整烧录命令见 `docs/car-rotation.md`。
