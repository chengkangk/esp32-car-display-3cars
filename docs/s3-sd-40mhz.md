# S3 SDMMC 40 MHz、1 位配置与验证

日期：2026-10-12。用户要求按 40 MHz、1 位修改。基于当前最新 Motion 换向响应/时间设置等源码继续，保留自动进入汽车、720 帧 SD、Touch 惯性、Motion 持续旋转、设置/Home/PWR、40 行双 DMA、厂家扫描与 QSPI 40 MHz。

## 修改范围

`tools/s3_performance_profile.json` 新增 `sd_clock_mhz: 40`。`tools/patch_s3_performance.py` 在 BSP 的 `SDMMC_HOST_DEFAULT()` 后设置 `host.max_freq_khz = SDMMC_FREQ_HIGHSPEED`，保留 slot.width=1、D0 引脚和 8 KiB 对齐读取。仅调整 SD 时钟，不把 SD 40 MHz 与屏幕 QSPI 40 MHz 混为同一总线。

补丁支持 20/40 配置，缺省为旧 20；挂载由 IDF 协商卡片能力，增加请求/协商/实际频率与总线宽度日志，不能仅凭配置值声明运行于 40 MHz。首次重复补丁检查发现报告标记判断与实际带说明的标记不一致，已修正；最终重复执行 BSP SHA256 一致，早期失败日志保存为 `patch-repeat-attempt-01.log`。该修正只影响补丁重复执行，实际固件 C 内容保持不变。

本板厂家公开原理图 D1/D2 未接、D3 接 EXIO7，当前 BSP 只配置 CLK=GPIO2、CMD=GPIO1、D0=GPIO3；不能仅改 width=4 启用四位传输。参考厂家原理图：https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.8/ESP32-S3-Touch-AMOLED-1.8.pdf 。公开文档与只读截图片段保存在 `artifacts/s3-sd-interface-research-2026-10-12`。

## 镜像、写入与启动

当前镜像 `artifacts/s3-sd-40mhz-2026-10-12/s3_car_app.bin`，3,187,024 字节，SHA256 `dc7e029b393cce6ba99db0a593f5b5591d34341b5520c5bb14ccd79fa5ae3a4d`。ESP-IDF 5.5.5 构建通过，COM4 仅写 0x200000 应用并通过摘要校验；厂家 SPIFFS MD5 `abf3fc52ab8e8d557148cc656d014b26` 和应用槽外两区域摘要保持，未重传 SD、修改分区表/NVS/模型。最新原 20 MHz Motion 响应镜像 `artifacts/s3-motion-responsive-2026-10-12` 保留。

15 秒复位启动记录 `startup.log` 明确显示 `requested=40000 kHz negotiated=40000 kHz actual=40000 kHz width=1 bit`，双 DMA active=1，自动进入汽车，素材为 720 帧 448×368，首帧提交。未记录 panic、看门狗或内存不足；仍有既有 `No battery label`，不称日志完全无错误。

## 完整性能与读取校验

`benchmark.log` / `.json` 与 `verified-report.json` 为有效完整记录，各模式约 16 秒测量，结束确认 `CARUSB OK BENCH 0` 并恢复正常控制。每次读帧仍调用原素材逐帧 CRC 校验，没有为提速关闭校验；本次不是完整 720 帧包的全负载重验，也不是长时间稳定性测试。

| 模式 | 本次完成帧 / 测量时间 | 本次 FPS | 完成间隔 P95 | 刷新批次 P95 | 历史 20 MHz 双 DMA FPS |
| --- | --- | ---: | ---: | ---: | ---: |
| RAM RGB565 | 573 / 16.015 s | 35.779 | ≤30 ms | ≤27 ms | 35.835 |
| 未缓存 JPEG 正向 | 249 / 16.010 s | 15.553 | ≤71 ms | ≤35 ms | 13.487 |
| 未缓存 JPEG 反向 | 262 / 15.985 s | 16.390 | ≤71 ms | ≤36 ms | 14.732 |
| 温缓存八视角往返 | 566 / 15.990 s | 35.397 | ≤30 ms | ≤27 ms | 35.489 |

四项 errors=0、histogram overflow=0，间隔样本为帧数减一。缓存项 566 命中、0 未命中、测量期间读卡/解码为 0，不代表全 720 帧新视角速度。结束 internal_free 为 50,763 / 50,763 / 50,763 / 50,727 字节，largest_dma 均 34,816；PSRAM 空闲约 6,132,140 / 6,131,916 / 6,131,916 / 4,812,748 字节，属于时间点快照。开机已自动进入并预取，RAM 模式的 PSRAM 快照可能含预取/复用帧，不直接沿用以前从桌面启动测试时的内存归因。

按完成帧加权的窗口读取阶段（包含 seek、对齐读取、复制与 CRC）：正向约 20.256 ms、反向约 18.977 ms；JPEG 阶段约 40.605 / 38.976 ms。历史 20 MHz 流水记录相应读卡约 32.402 / 28.892 ms，JPEG 约 38.601 / 36.023 ms。历史固件还没有全部后续 Motion/时间设置改动，不是同源码仅切换时钟的严格 A/B，不能把所有差异归因于 SD 时钟。冷 JPEG 的历史完成间隔 P95 均 81 ms，本次 71 ms；但刷新批次 P95 从历史 31/34 ms 到本次 35/36 ms，并非所有指标都改善。

目前保留已实测正常协商的 40 MHz。60 FPS 未达到；提高 SD 时钟不直接加速 CPU JPEG 解码或缓存命中后的显示。长期读卡稳定性、真机拖动/惯性/Motion/Home/PWR 回归仍待本版观察，不沿用历史人工确认或宣称黑屏根因已解决。
