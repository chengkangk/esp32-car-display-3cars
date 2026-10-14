# S3 V2 汽车 App 测试工程

此工程继承微雪 Brookesia 厂家主界面，当前首页仅注册 `Car Display`、`Clock`、`Settings`。
开机完成服务初始化后自动打开 Car Display；Home 返回桌面后可进入 Clock / Settings，不会被自动重新打开汽车。
实现和本版验证记录见 `docs/s3-car-auto-open.md`。
点击后进入横屏汽车展示，默认 Touch；点按打开深色全屏设置页，提供亮度滑块和 Motion / Touch / Home。
选择 Motion 或 Touch 立即返回汽车画面并启用对应控制，Motion 沿用 Tilt，Home 返回主界面。
右上角关闭按钮保留当前模式返回汽车画面。用户已明确取消自动旋转。原生横屏尝试出现条纹，现恢复厂家物理扫描，
使用 LVGL 刷新块旋转及 QSPI 传输完成回调，不再做整张画布变换或透明混合。

当前性能版保留 720 帧素材，增加有界 RGB565 视角缓存与方向预取。实际刷新块高由
`tools/s3_performance_profile.json` 的 40 行与 dual_dma 配置及可重复 BSP/port 补丁指定，Kconfig 中的
30 行为后备；QSPI 保持 40 MHz。精简了开机闲置音频/聊天任务与 Settings 聊天记录选项，
SDMMC 当前请求 40 MHz、1 位，挂载日志核对实际协商频率，配置与结果见 `docs/s3-sd-40mhz.md`。
保留最新触摸惯性。性能结果、内存、完成同步与交互验收状态见 `docs/s3-app-trim-dma.md`。

新增 PWR 短按切换息屏/亮屏，保持当前 App 和非零亮度；息屏期间禁用触摸、
暂停汽车读取与 IMU。不设置闲置自动息屏。具体构建、烧录和按键验证状态见 `docs/s3-display-power.md`。
PWR 按住约 3 秒弹出电源选择框，选择 Restart 重启、Power off 关机、Cancel 返回。
真正关机后的硬件开机阈值设为芯片支持的最大 2 秒，按住 3 秒也会开机，可能提前启动。
按键读取与屏幕切换使用独立任务；屏幕或主控无响应时，持续按住 16 秒由 PMIC 紧急关机。
正常长按不会自动重启或在 6 秒关机；实机菜单、重启及开关机验收状态见上述记录。
亮度在当前运行期间保持，重启仍以 70% 启动；面板实现及本版验证见 `docs/s3-car-settings.md`。

上游源码：`waveshareteam/ESP32-S3-Touch-AMOLED-1.8`，提交
`78e13f852929c2ab4f9d5e0ad1c50ea378dbf2b4`，本地路径
`vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia`。
当前 `main.cpp` 从该提交复制并添加汽车 App 注册；保留上游许可证头。
仅适用于 V2（CO5300 / CST820），BSP 固定 2.0.3。

使用 ESP-IDF 5.5.5、Xtensa GCC `esp-14.2.0_20260121`，依赖锁文件位于本工程目录。
本机构建入口：

```powershell
.\tools\build_s3_car_app.ps1
```

当前素材为 `Animations.rar` 的 720 帧 448×368 JPEG，独立存于 SD `/cars/frames.carpack`。
生成素材包后，通过本地 USB 安装，见 `docs/s3-sd-720.md`。早期 SD 卡未到时的 90 帧
Flash 测试包仍保留，但当前 App 不读取该分区。素材生成：

```powershell
python .\tools\inspect_frames.py
python .\tools\build_frame_pack.py
```

该脚本依赖 `tools/requirements-assets.txt` 中的 Pillow；本机也可使用 Codex
bundled Python。原 360 帧素材保留，不与新 720 帧混用。

测试布局将 `factory` 应用槽从 8 MiB 调整为 6.5 MiB，腾出 1.5 MiB 测试素材槽；
厂家其他数据分区不移动。烧录入口 `tools/flash_s3_car_app.py` 先校验本机完整厂家
备份和目标 S3 的 MAC、Flash 容量，写入引导程序、分区表、匹配本次语音库的模型、汽车应用系统及测试包，
通过设备 MD5 核对原 6 MiB SPIFFS 资源分区写入前后保持一致。

此后应用更新使用 `tools/flash_s3_car_app.py --sd-app-only`，仅写应用镜像并核对应用槽外
所有 Flash 区域前后摘要一致；素材使用 `tools/install_s3_sd_material.py --output 新日志目录`
独立安装在 SD 卡，不重新写入分区表、NVS、语音模型或旧 Flash 测试素材。

请勿用默认 `idf.py flash` 代替经过范围核对的入口；该入口仅用于这台已备份设备，
不是通用厂商安装工具。新测试布局的恢复使用完整 S3 V2 备份，见
`docs/s3-factory-backup.md`。

实际构建、写入、启动和交互验证状态见 `docs/s3-car-app-test.md`。编译或写入成功
不能代替视觉、触摸及进入退出验收。

2026-10-12 性能诊断及暂停续接见 `docs/s3-performance.md`。小智 App 已从注册和主组件依赖移除。
构建脚本顺序执行 `tools/patch_s3_bsp.py`、`tools/patch_s3_performance.py`，重现驱动及性能补丁。
USB `CARUSB BENCH 1` 测纯内存 RGB565 双图，`2` 测 SD JPEG，`0` 停止；每项 17 秒，
触摸/PWR 可取消，结束恢复交互，不新增产品自动旋转。入口 `tools/benchmark_s3_car.py` 当前
区分提前取消与完整结束，检查时长、模式、错误、P95 样本与缓存命中；`3` 为反向冷 JPEG，
`4` 为预热八视角缓存往返。当前阶段已由用户恢复，其他历史暂停事项不自动恢复。
