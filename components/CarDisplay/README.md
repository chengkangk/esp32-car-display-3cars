# 汽车展示 App 测试组件

2026-10-11 已注册到 `firmware/s3-car-app` 的厂家 Brookesia 主界面，并使用
ESP-IDF 5.5.5 构建通过；实际写入、启动及交互结果见 `docs/s3-car-app-test.md`。

最新版本使用 `Animations.rar` 的 720 帧 448×368 JPEG，完整素材独立安装在 SD 卡
`/cars/frames.carpack`；不再读取 Flash 中的 90 帧临时素材。新版本安装和验证见
`docs/s3-sd-720.md`，此前临时测试记录仍保留。

使用 Brookesia App 生命周期，取消自动旋转；默认 Touch，平时隐藏设置面板，
点按画面打开全屏设置页，显示亮度滑块和 Motion / Touch / Home。选择 Motion 或 Touch
立即收起设置页，回到汽车画面并开始对应控制；右上角关闭按钮保留当前模式返回。Motion 沿用 Tilt，
当前模式高亮。设置页打开时暂停汽车读取和 IMU，调整控件不触发拖动。支持手动拖动与
Home 返回；通过厂家存储服务读取 SD CARPK01 素材包，保留租约直到退出。包头、表和
每帧 CRC 都校验；USB 安装工具负责完整文件和负载读回校验。厂商局域网导入流程尚未开发。

JPEG 解码器固定 1.0.2，与厂家视频应用一致。工作线程校验素材及解码，LVGL 线程
显示；关闭时停止线程、删除 UI 并清理图片缓存。原生横屏尝试出现条纹，现恢复厂家的
物理扫描方向和列偏移，由 LVGL 旋转刷新块，并使用 QSPI 传输完成回调管理缓冲区。
取消整张画布变换和双图透明混合；退出恢复厂家竖屏。QMI8658 独立采样线程只在 Tilt 时启用。

画面、触摸和反复进入退出需要本板实测；SD 缺卡、缺文件、拔卡等还未验证，不能
用本次独立 Flash 测试或已有 C5 结果代替 SD 方案验收。

设置面板、亮度范围与记忆行为见 `docs/s3-car-settings.md`。

2026-10-12 性能版增加 8 项 RGB565 LRU、方向预取和帧引用计数，触摸/GUI 只提交目标，
读卡与解码保持在 worker。当前 `tools/s3_performance_profile.json` 为 40 行、dual_dma，实际使用
双 PSRAM 绘制缓冲与两块内部 DMA 暂存，第二块在启动服务完成后按内存门槛申请，失败回退单暂存。
窗口命令与最终块等待完成，非最终块完整拷入暂存后可释放 LVGL 源缓冲，QSPI 保持 40 MHz。720 帧 SD 素材未改动。
完整性能、缓存命中口径、内存和本版待确认交互见 `docs/s3-performance.md`；缓存命中 FPS
不能当作全部 720 帧持续解码 FPS。

Touch 松手惯性保持 700 ms 线性减速，具体行为见 `docs/s3-touch-inertia.md`；最新桌面精简、DMA 流水、
完整结果及局部刷新评估见 `docs/s3-app-trim-dma.md`，本版视觉与惯性仍待人工确认。

Motion 当前为原速度曲线的2/3（720帧峰值80视角/秒、约9秒/圈），不再按解码预算限速。
换向从GUI展示帧重定位，回正拒绝迟到旧帧；Touch方向、速度和惯性保持，见 `docs/s3-motion-two-thirds.md`。

最新读卡流水、实际像素局部刷新和QOI伴随包见 `docs/s3-stream-pipeline.md`。
原 `/cars/frames.carpack` 保留，匹配身份的 `/cars/frames.qoipack` 优先播放，逐帧CRC与有界QOI解码失败退回JPEG。
局部刷新只在worker计算，GUI保留稳定图像描述符；缓存变化矩形按不可变视角和epoch记忆，不在触摸回调读卡或解码。

2026-10-13 Motion帧率版增加有效方向弧内的压缩预读复用，持续Motion不再做邻帧解码预取；Motion用批量行比较/最多8矩形刷新，QOI索引缓存RGB565。普通解码完成后让出1tick，保留IDLE1看门狗。逐像素融合比较仅用于只读诊断，不用于正常播放。USB BENCH8/9为正常定时节奏的固定40/80视角请求压力，QOICHECK只读校验720帧像素及变化覆盖；正常控制速度/滤波、Touch惯性和16/15ms周期保持。当前用户已准备拔USB睡觉，硬件工作暂停；记录见 `docs/s3-motion-fps.md`。
USB `CODEC` 独立比较四种输出、`QOIPREP` 逐帧转换/校验并在读回通过后改名提交伴随包；中断恢复有界，FAT不是事务系统。BENCH 6/7测QOI，2/3始终测原JPEG。
开机运行仍是Touch/Motion，无产品自动播放；诊断中的>60FPS平均数仅属于八视角温缓存，不保证全720持续60。
