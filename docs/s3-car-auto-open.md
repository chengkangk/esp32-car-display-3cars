# S3 开机自动进入汽车展示

日期：2026-10-12。用户要求开机自动打开汽车展示 App。

在现有 `firmware/s3-car-app/main/main.cpp` 启动尾部增加一次 Car Display START 事件：先完成厂家主界面与三个 App 注册、状态/电源服务、USB 安装入口和 DMA 流水启用，再在显示锁内通过 Brookesia `sendAppEvent()` 打开已注册的 Car Display。使用真实注册 ID，不硬编码，也不直接调用 App::run 绕过管理器。

默认仍为 Touch，保留 720 帧 SD 素材、惯性、Motion、亮度、Home/PWR、40 行双 DMA 及 QSPI 40 MHz。只在每次主程序启动时执行一次；Home 返回桌面后不会再次自动拉回汽车，Clock 与 Settings 仍可从桌面进入。正常 App 暂停/关闭和竖屏恢复继续由既有生命周期处理。缺卡/坏素材沿用汽车 App 错误页，不新增自动重试循环。

当前镜像：`artifacts/s3-car-auto-open-2026-10-12/s3_car_app.bin`，SHA256 `3340e74c14d9391d5b66b207db5ce2158b51eb33e53ef6de4433f7fc616b4172`。ESP-IDF 5.5.5 构建通过；本目录保留构建日志、主入口源码与显示配置快照。

镜像大小 3,177,904 字节。COM4 仅写 `0x200000` 应用分区，设备与厂家备份校验通过，写入摘要通过；厂家 SPIFFS MD5 `abf3fc52ab8e8d557148cc656d014b26` 及应用槽外全部区域摘要保持一致。SD 素材未重传，证据见 `flash.log` / `flash.json`。

通过工具复位后采集 15 秒 `startup.log`：约 2.39 秒进入 Car Display，2.40 秒记录 `Boot auto-open: Car Display started (id: 3)`，2.46 秒读取到 `/sdcard/cars/frames.carpack` 的 720 帧 448×368 素材；显示统计确认已提交帧 0，读取/解码 errors=0，DMA 流水仍 active=1。未记录 panic、看门狗或内存不足，仍有既有 `hideBatteryPercent: No battery label`，不称日志完全无错误。闲置时后续完成帧为 0 是没有视角变化，不是新的 FPS 测试。

已确认自动进入的程序路径、素材读取和首帧提交；开机实物画面、Home 返回桌面以及 Clock/Settings 进入仍待用户观察。不沿用旧版人工验收或性能结果作为本版新的测量。本次未修改显示/解码算法，也不重测 FPS。
