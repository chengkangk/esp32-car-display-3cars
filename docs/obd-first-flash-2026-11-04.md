# 1.75-B 首次试烧记录（2026-11-04）

用户授权首次烧录，并指定 `E:/project/esp32-car-display/car-material/2026-11-2` 作为素材来源；本次只验证屏幕、素材和触摸，不配置 Wi-Fi。素材来源仅被读取，独立副本、生成包、备份和构建均保存在本仓库。

## 本次改动

- `main.cpp` 使用 BSP 的 CO5300 硬件 90°旋转（MADCTL 0x60），adapter rotation 保持 0；触控按驱动先镜像再交换坐标的顺序配置 `swap=1, mirror_x=0, mirror_y=1`，目标为充电口朝下时 UI 正向。实际方向/触摸命中仍需实物确认。
- `prepare_obd_material.py` 生成新板专用、内嵌于应用的 JPEG 包；保留全部 720 个汽车视角，顺序为 `1,720,719,...,2`，以及编号 2～9 的 8 张仪表中央动画。
- 汽车按比例放入 360×250 黑色画布，中央动画放入 248×112 画布，不拉伸。原始汽车 448×368，中央动画 312×139/140；本次是圆屏试烧布局，后续仍可调整。
- `material.cpp` 在启动时校验包头、索引、尺寸和数据边界，建立只读图像描述。LVGL TJPGD 从内存映射数据解码，不读写 SD；有素材时替换原几何占位，无素材构建保留占位路径。
- `partitions.csv` 按本板实测原布局配置，应用上限为 8MiB。烧录流程只写实测 factory 应用区，保留原 bootloader、分区表、NVS、model 和 storage。
- 新建本板专用备份、受保护应用烧录和启动采集工具；继承的 1.8 V2 入口继续禁用。

## 实时设备识别

| 项目 | 结果 |
| --- | --- |
| 当前串口 | COM15；实时枚举为唯一 ESP USB 候选，VID:PID 303A:1001 |
| 型号 | 用户提供实物为 ESP32-S3-Touch-AMOLED-1.75-B |
| 芯片 | ESP32-S3 QFN56 rev v0.2 |
| MAC | b8:1f:3f:d0:21:ec |
| Flash | 实测 16MiB；manufacturer 0x20，device 0x4018 |
| PSRAM | 芯片识别报告 8MiB，启动结果另记 |
| 安全状态 | Secure Boot / Flash Encryption 均关闭，crypt count 0 |

本板分区表位于 0x8000，已由 IDF 分区解析器校验：

| 分区 | 地址 | 长度 |
| --- | --- | --- |
| nvsfactory | 0x9000 | 0x32000 |
| nvs | 0x3b000 | 0xd2000 |
| otadata | 0x10d000 | 0x2000 |
| phy_init | 0x10f000 | 0x1000 |
| model | 0x110000 | 0xf0000 |
| factory | 0x200000 | 0x800000 |
| storage | 0xa00000 | 0x600000 |

这些地址来自本次设备读取，与旧板历史地址相同不作为本次判断依据。

## 备份与验证

证据目录：`artifacts/obd-flash-2026-11-04`。备份目录：`backups/obd-1.75b-2026-11-04-b81f3fd021ec`。

首次默认 stub 分块读取在 3MiB 后发生 `Packet content transfer stopped`；减小分块并验证前缀后在 3.75MiB 再次中断。查阅基础产品成功记录，显式 legacy stub1 可越过故障位置，但分块读取较慢。受控停止该进程后保留 7MiB 前缀，改用 esptool 5.3.1 官方 CLI、legacy stub1、921600 连续读取整片到独立临时文件。完成后由本板工具再核对 MAC、容量、安全状态、前缀和设备整片 MD5，才生成 verified manifest。

| 检查 | 当前结果 |
| --- | --- |
| 素材测试 | 通过，720+8 帧全部 JPEG 解码、SHA256 与索引边界校验 |
| 素材包 | 5,597,265 字节；SHA256 `ad968a174e1d1615fa62330b66e3784d1ab8f955f36e6ada1890651011c34f3b` |
| 素材/方向固件构建 | 通过；含后续显示修复的最终应用 6,434,480 字节（0x622eb0），8MiB 分区剩余 23%；USB-JTAG console 启用，汽车由后台 ESP_NEW_JPEG 解码为 RGB565 |
| 整片备份 | 通过；官方 CLI 读取 16,777,216 字节用时 288.5 秒；完整文件与 7MiB 前缀一致，设备/本地 MD5 均为 `f93baf99d5888dd7ba72c5972afcf823`；SHA256 `ed11e9e668ca0ab92c7aa6e1dab5dd913bae3387ee8f1aa0712c9a74ca2ec90f`；manifest 标记 whole_flash_verified |
| 应用写入 | 首烧及方向修正后的二次写入均成功；最终应用 MD5 与写入范围外（含当前 NVS）写前/写后 MD5 均匹配；只写实测 factory，未写 bootloader/分区表、未整片擦除 |
| 启动日志 | 最终通过：原 bootloader v5.5.4 从 factory 启动，8MiB PSRAM、CO5300、CST9217、720+8 素材、MADCTL 0x60 及 UI ready；adapter 不应用旋转警告已消失；25 秒窗口未见 panic/watchdog/重复重启/JPEG 解码错误 |
| 实物方向/显示/触摸 | 用户确认方向正确、基本点击正常；修复版确认白边消失、Auto 明显流畅 |

源码、构建、Flash 摘要、启动日志和实物结果分开记录。核心与网页逻辑未变，沿用上一轮已通过用例，不重复运行。

首次启动暴露的旋转问题需要增量编译和二次应用写入。首次已验证镜像独立保存在 `artifacts/obd-flash-2026-11-04/app-first-verified.bin`。后续写入使用原始整片备份及首烧记录重建期望 Flash；除应用运行会合法创建 namespace 的已测 `nvs` 分区外，设备所有字节必须与已知基线匹配。二次写入前获取包含当前 NVS 的全部保护区实时摘要，写后要求完全相等，保留当前设置。原始恢复备份不覆盖。

方向修复阶段的摘要为 `artifacts/obd-flash-2026-11-04/flash-orientation.json`，构建为 `orientation-panel-build.log`，启动证据为 `startup-final.log`；后续白边/解码修复版见下一节。所有执行由指定 Luna high tester 完成，串口已释放。仍保留 LVGL 单点触控提示，本次页面只需要单指操作；不以触控注册替代实际点击/滑动验收。按用户选择未配置 Wi-Fi，因此真实 OBD 未接入时仪表显示 `--`，不能在本次通过手机触发模拟数据。

## 首次实物反馈后的显示修复

用户提供照片并确认安装方向、基本点击正常，同时报告左侧/底部有白边、Auto 很卡。当前修复：

- 使用 adapter 官方 custom_draw_bitmap 回调，将旋转后的屏幕 gap 由原生 `(6,0)` 调整为 `(0,6)`，仍通过原 panel draw/ISR 完成刷新；背景显式不透明并做一次完整重绘。白边是否消失须以实物反馈确认。
- 从 GUI 内的 TJPGD 流式 JPEG 绘制改为独立任务使用 ESP_NEW_JPEG 解码 RGB565，再由 GUI 发布完成帧；四个有界 PSRAM 槽，两个图像对象持有的缓冲绝不交给解码任务写入，过期 Ready 可以回收，优先展示最新完成帧。
- `FrameSlots.hpp` 的所有权/最新帧/跨页面用例通过；业务/网页/素材未改，未重复测试。
- 针对已报告的 Auto 卡顿，仅在本次 25 秒启动窗口记录后台解码耗时和 UI 发布数，后者不等于实屏 FPS，不做额外压力或性能基准。
- 方向版成功镜像保留为 `app-orientation-verified.bin`，以该版烧录记录为链式基线继续保护应用之外所有当前内容。

显示修复结果：

- `frame-slots-test.log`：所有权、最新帧与跨页面用例退出 0。首次 host 编译参数拆分后通过；构建缺少 LVGL 缓存专用头文件的问题修正后，仅重跑失败的增量构建。
- `render-fix-build-fixed.log`：增量构建退出 0，应用 6,434,480 字节，8MiB 分区剩余 1,954,128 字节（23%）。
- `flash-render.json` / `flash-render.log`：仅写实测 factory，previous baseline 与应用 MD5、全部写范围之外摘要均验证通过；当前应用 SHA256 `b6e0f97f76a12695d13ae9f613b4d89ce824cca290491ff2688b03d090d707ab`。
- `startup-render.log`：一次 25 秒采集退出 0；720+8 帧、4 个 16 字节对齐 PSRAM 缓冲、硬件 MADCTL 0x60、flush gap(0,6)、UI ready。未见 panic/watchdog/重启/解码失败。
- 四个 5 秒统计窗口：平均解码约 21.0～21.6ms，每窗口约 131～136 次解码与 130～136 次 UI 发布，失败 0。这是软件诊断，不是实屏 FPS，也不代替用户对 Auto 观感的确认。
- 原方向版图像已独立保留；原始整片恢复备份未覆盖；没有写 SD、bootloader 或分区表。

用户随后确认：**白边消失，Auto 明显流畅**。这是该设备当前版本的实物观感反馈，不代表已完成 FPS 测量、长时间运行或其他页面的完整交互验收。
