# 新 S3 V2 与 car-3 素材（2026-10-14）

用户要求更换 `car-3.rar` 并烧录，随后确认 COM5 是另一块同型号 ESP32-S3-Touch-AMOLED-1.8 V2，且已插 SD 卡。本次范围为新板备份、现有汽车固件移植、素材安装和必要完整性验证，不继续性能优化或 FPS 基准。

## 新设备与恢复文件

- 新板 MAC：`44:bd:8d:78:21:64`，COM5；实测 ESP32-S3 revision v0.2、16 MB Flash、内置 8 MB PSRAM。
- 独立出厂备份：`backups/s3-v2-2026-10-14-44bd8d782164/factory-flash-16mb.bin`，16,777,216 字节。
- esptool 5.3.1、legacy stub 1、921600 baud 官方整片读取，用时 286.0 秒，工具完整传输摘要及本地长度校验通过。
- SHA256：`06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047`。本次新板读回内容恰与旧板原出厂备份相同，但设备身份和备份目录独立记录，未套用旧板 MAC。
- 原分区表经 ESP-IDF 工具解析和校验：factory 应用从 `0x200000` 开始，占 8 MiB；厂家 storage 位于 `0xa00000`，6 MiB。当前汽车应用不依赖旧测试的 car_frames 分区，可保留新板原分区表，仅更新应用。

## 素材处理与兼容改动

`car-3.rar` 为 RAR5，43,395,752 字节，SHA256 `9a29332f46498c57a4c4601ea4d6b1839ac179f166f6eeee1c38ca3ad7f1c950`。系统 tar 在第 375 张报解压错误，7-Zip 19 完整测试和重新解压通过，确认是解压工具兼容问题，未将部分解压结果用于打包。

720 张原始 JPEG，全部 448×368、RGB、基线 JPEG、4:2:0，编号 1–720 连续。另有一个 MP4，未作为播放素材安装。图片为灰银色 MPV 与地面倒影；保留原始像素尺寸和每张 JPEG 字节，不重编码。帧序沿用 `reverse_keep_first`：1、720、719……2，维持原控制方向约定，实际方向仍须新素材实物观察。

252 张 JPEG 超过旧 64 KiB 限制，最大 72,534 字节。正常播放与 QOI 准备/验证原已使用 128 KiB 有界输入槽，因此只将 CarPack 与电脑包校验的 JPEG 上限同步为 128 KiB，CODEC 诊断输入同步扩大。正常两槽、缓存、Motion 2/3 速度与控制规则、Touch 惯性、刷新周期及 DMA 路径保持。

选中素材配置：`assets/active-material.json`；源图在 `assets/source/car-3/frames`，准备包在 `assets/prepared/car-3-720/frames.carpack`。JPEG 包 43,054,416 字节，SHA256 `d3ae34f2e9f8f798019918b8e54e449cecbfee9cf56fc5442680a81e8745f719`。720/720 本地全帧解码、头/表/负载/单帧 CRC、原文件逐字节一致性通过；既有截断、损坏、越界、重叠及帧序检查六项通过。

## 固件与工具

ESP-IDF 5.5.5 构建通过，应用 3,211,536 字节，SHA256 `7fb5f1334a045f71a161068da832b89a7431103688377be0b95d528ebc47014a`，归档目录 `artifacts/s3-car-3-2026-10-14`。构建中的 ESP_ROM_ELF_DIR 调试符号警告不阻止固件生成。

烧录、QOI 准备、QOI 只读验证及启动采集脚本新增 `--port`，默认仍 COM4，本次明确传 COM5。烧录脚本的 `--backup-manifest` 验证新设备完整备份、SHA256、芯片/MAC/容量、兼容分区和厂家资源，限制为应用槽写入，并比较写入前后的所有槽外区域摘要。引导程序、分区、NVS、模型和厂家 SPIFFS 不写入。

## 安装及验收

COM5 仅写入 `0x200000` 应用，写入摘要通过；厂家资源 MD5 保持 `abf3fc52ab8e8d557148cc656d014b26`，应用槽外两区摘要保持 `9fa2aa6d6d7538be3f631a2e780e0ffe` / `be83ca6ffeba875ba0e448c00dcf93a8`。未写引导程序、分区、NVS、模型和厂家 SPIFFS。

SD JPEG 安装耗时 184.91 秒，整包 CRC32 `28273526`，开发板完整读回 CRC 与负载校验通过，最终固定路径 `/cars/frames.carpack`。首个 JPEG 启动日志确认新包、720 帧、448×368、SD 请求/协商/实际 40000 kHz、1 位、双 DMA active=1、异核两槽读取，以及自动进入汽车。

首次 QOI 准备在开始阶段即 `cancelled_or_error`，没有有效转换完成结果；用户随后报告曾触摸屏幕，而触摸/设置可取消诊断。复位后在无操作状态重新生成，使用独立 `qoi-prepare-02.log`；不将首次退出当作素材损坏或有效验证结果。

QOI 准备在第二次完整通过，`/cars/frames.qoipack` 为 60,615,814 字节，负载 CRC32 `d9af2346`；720/720 板端 RGB565 像素比较一致，整包读回校验通过，原 JPEG 保留。QOI 的 origin CRC 与新 JPEG 包头 CRC `3a0c0952` 绑定，旧素材的 QOI 不会混用。

`qoi-check.log/json` 只读逐帧检查完整通过 720/720，`equal_rgb565=1 dirty_coverage=1 readonly=1`，覆盖正常与诊断 QOI 解码、变化区域边界及变化像素的矩形覆盖。无像素不一致、越界或覆盖错误；检查中未见 panic、看门狗或栈溢出。

结束确认 `CARUSB OK BENCH 0`，最终复位启动 `startup-final.log` 显示自动进入汽车、新 JPEG 与 QOI 配对加载、`Using RGB565-preserving QOI companion`、720×448×368、SD40MHz/1位、双DMA active=1、两槽读取启用，首帧提交统计 errors=0、decoder=QOI565。启动采集结束后释放 COM5，没有后台任务或 FPS 基准继续运行。

本素材的 FPS 未测量；此前 Animations 素材的性能数字不适用于 car-3。实物画面、拖动方向、Motion/Touch 手感以及 Home/PWR 仍须本版人工反馈。保留此前优化实现不代表新板及新素材已有同等性能或人工验收。

## 同日追加：桌面图标随素材更新

用户要求软件图标改成素材里的车。新增 `tools/prepare_s3_icon.py`，从当前选中素材第一帧 `start.bip.16.1.jpg` 生成 `components/CarDisplay/CarIcon.cpp`：灰银色 MPV 前侧视角，按比例缩放并保留车身与倒影。沿用 96×96 RGB565、18,432 字节的嵌入图标格式；桌面仍显示110×110，原24像素圆角裁切、位置、名称和其他App布局保持。

图标预览及来源记录在 `assets/prepared/car-3-720/launcher-icon.png/json`，像素SHA256 `971186cc771f086c9ba9caba8f36b660bb3217c3699ba804d9d129c91a04bc9e`。生成脚本独立于历史90帧Flash测试包工具，更新图标不会重写素材包或生成旧测试分区数据。

本次固件 `artifacts/s3-car-3-icon-2026-10-14/s3_car_app.bin`，3,211,536字节，SHA256 `9b969cbf996d9f123a21a410ffdd2d10b0275e8ee0d53930dff188b2442e9701`；IDF5.5.5构建通过，编译后固件中已核对包含完整新图标像素数据。与上一素材版源码快照比较，播放/控制代码一致，仅图标资源和记录变化。

COM5新板仅写应用，写入摘要、厂家SPIFFS及应用槽外摘要校验通过。SD JPEG/QOI不写入，不重测FPS或重复720帧诊断。最终启动记录在同目录 `startup.log`，确认原桌面布局、自动进入汽车、720帧新JPEG/QOI配对、SD40MHz/1位、双DMA及首帧errors0；COM5已释放。实物桌面图标与圆角外观仍须本版用户观察。
