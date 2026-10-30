# 撤回本次Auto代码实验并减慢Clock（2026-10-29）

用户要求撤回本次会话全部代码修改，将Clock动画速度减慢一半并烧录。

实验备份保持在 `codex/auto-experiments-backup-2026-10-29`，提交 `e9e29a803a75897cabb29c2fed3a6eee24079ecd`，源码ZIP及文档/证据保留。本次工作分支 `codex/restore-auto-clock-slower-2026-10-29`。

CarDisplay/CarPack/CarPerf/CarReadPipeline/CarBenchmark、USB安装诊断命令及Auto流水线测试恢复会话前Git基线 `4d403567e38585960a367e8aadcfcc9ac239acb5`。移除本会话新增的Auto前方队列、30秒profile、输入复用实验、分块CRC和相关测试替身代码。原有Clock/素材/AGENTS/烧录工具等会话前修改保持，原始素材和SD不改；保留历史实验文档，不能把文档中的实验实现当作当前生产代码。

Clock模板 `tools/s3_clock/Clock.cpp` 的 `SLIDESHOW_PERIOD_MS` 从100改为200，每帧时长加倍、播放速度减半；时间更新仍1000ms，现有动画帧数与布局不变。构建补丁从该模板更新被忽略的厂家源码。

本次重新构建应用，包含原有当前Clock和素材配置，不直接烧录旧归档镜像。由专用Luna high tester验证恢复范围/时序/回归、完整构建并重新识别目标，匹配本板备份，仅写应用0x200000；结果及镜像身份存 `artifacts/s3-auto-restored-clock-slow-2026-10-29/`。本文件初始记录不代表构建、烧录或启动已经通过，完成后以该证据为准。

## 完成结果

tester确认指定10个恢复文件与4d40356一致，Auto/Touch流水线运行及六组编译期断言通过，完整ESP-IDF构建退出0。构建生成的厂家Clock源码为200ms，16帧RGB565资源完整，32个相关源码/模板/资产构建前后SHA一致。

最终镜像4,532,288字节（0x452840），SHA256 `1EB6738F2EB27F4C2A8A48130F5B308B4393E4CA987D1CD5CAA0A5851B7189AF`。此前进度消息4,530,240字节为十六进制换算笔误，以实际文件和摘要记录为准。

COM10重新实测ESP32-S3 rev0.2、MAC44:bd:8d:78:b8:5c、16MiB Flash/8MiB PSRAM，本板备份匹配并校验。flash-01仅写0x200000，退出0，write_md5_verified/manufacturer_storage_unchanged均true，两段应用外摘要保持。启动采集退出0，实际选中RGB565 QOI、720帧448×368素材ready，恢复constant-speed/shared Touch reader/cache/publication标记，无本轮forward-buffer/AUTORUN/Profile标记。未写SD，未做性能或人工交互验收；Clock速度依据模板、构建后源码与对应镜像确认，实物播放节奏待用户观察。
