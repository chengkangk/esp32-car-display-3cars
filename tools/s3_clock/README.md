# Clock 动画配置

编辑本目录的 `animation.json`：

默认配置为 8 帧、每帧 100 ms，一轮目标时长 0.8 秒；默认素材目录为 `tools/s3_clock/imported/default8`。

- `source`：相对仓库根目录的 JPG 素材目录，递归读取，按文件名排序。建议用补零数字前缀明确播放顺序。
- `frame_count`：播放帧数，必须与目录中的 JPG 文件总数一致，例如 8、16 或 48。
- `period_ms`：每帧间隔，单位毫秒。例如 100 表示 48 帧一轮目标时长为 4.8 秒。

更新素材后，在仓库根目录先运行 `python tools/generate_s3_clock_frames.py`（Python 需安装 Pillow），再运行 `powershell -NoProfile -ExecutionPolicy Bypass -File tools/build_s3_car_app.ps1`。

转换器自动生成 C++ 配置、声明和播放序列，按 RGB565 内容去重嵌入图片，但保留所有播放位置及其顺序。不要手工编辑生成的 `ClockAnimationConfig.hpp`、`ClockFrameDeclarations.inc` 或 `ClockFrameSequence.inc`。

配置在构建时生效。资源仍嵌入应用固件，修改后需要重新构建和应用烧录；构建仍会检查应用分区容量。默认图像尺寸保持 312×128。
