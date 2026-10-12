# S3 V2 厂家固件备份

日期：2026-10-11。

## 用户范围

用户明确选择汽车素材放 SD 卡，但卡尚未到货；当前先备份新板厂家原固件，SD 卡方案开发待后续恢复。本次不安装汽车固件或素材。

## 设备确认

| 项目 | 当前依据 |
| --- | --- |
| 板卡 | 背面照片标注 ESP32-S3-Touch-AMOLED-1.8 V2 |
| 显示 / 触摸 | 标签标注 CO5300 / CST820 |
| 出厂启动 | 正面照片显示 Calculator、DrawPanel、Gravitysphere、Clock 主界面 |
| 串口 | COM4，设备枚举与下载协议连接均通过 |
| 主控 | esptool 实测 ESP32-S3 (QFN56)，revision v0.2 |
| Flash | esptool 实测 16 MB，manufacturer 20，device 4018 |
| PSRAM | 芯片信息报告 Embedded PSRAM 8 MB (AP_3v3)；未做分配和读写测试 |
| USB | USB-Serial/JTAG |
| 晶振 | 40 MHz |
| MAC | `44:bd:8d:78:c1:44` |

## 读取与完整性

工具为本机 Python 环境中的 esptool 5.3.1。首次尝试以 460800 baud 连续读取完整 16 MB 时发生 `Packet content transfer stopped`，未生成有效备份；失败日志保留在 `backups/s3-v2-2026-10-11/read-flash.log`。

随后采用小块读取：默认 stub 在 `0x390000` 再次连续中断，已校验的部分文件保留；切换 legacy stub 后可继续读过该地址，但默认速度较慢。用户提醒查阅上次解决记录，重新核对 `docs/bring-up.md` 和 README，确认旧 C5 的最终成功方法是 **esptool 5.3.1 的 legacy stub + 官方 CLI 连续读取整片**，分块脚本仅用于早期排查。独立记忆目录为空，实际依据为仓库里的成功记录。

停止本次创建的分块读取进程，保留已校验的 10,944,512 字节部分文件；随后对新 S3 使用下方命令重新读取完整 Flash。工具退出码 0，读取耗时 284.4 秒。esptool 对完整传输与设备返回的 MD5 摘要比较通过；核对文件大小、部分文件前缀、分区表及 SHA256 后，将临时文件改名为正式备份。

## 成功命令与结果

实际执行命令（输出临时文件核验通过后才改名）：

```powershell
& 'C:\Espressif\tools\python\v6.0.2\venv\Scripts\python.exe' -m esptool --chip esp32s3 --port COM4 --baud 921600 --stub-version 1 --before default-reset --after hard-reset read-flash --no-progress 0x0 0x1000000 .\backups\s3-v2-2026-10-11\factory-flash-16mb.continuous.partial.bin
```

再次备份时必须另选文件名，不覆盖已有备份；`tools/backup_s3_flash.py` 保留为分块诊断工具，本次正式备份优先采用上方已成功的官方 CLI。

| 项目 | 最终结果 |
| --- | --- |
| 正式文件 | `backups/s3-v2-2026-10-11/factory-flash-16mb.bin` |
| 地址范围 | `0x00000000` 至 `0x00ffffff` |
| 文件长度 | 16,777,216 字节（完整 16 MiB） |
| 完整传输 MD5 | esptool 自动校验通过；本地 MD5 为 `b88e632c05a45cf59c1e2f9c21050706` |
| SHA256 | `06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047` |
| 前缀一致性 | 与此前已校验的 10,944,512 字节部分数据完全一致 |
| 分区表 | ESP-IDF 解析、分区表 MD5、布局及 16 MiB 边界校验通过 |
| Flash 写入 / 擦除 | 未执行 |
| 复位 | 读取完成后 esptool 自动复位，未追加硬件功能测试 |

SHA256 另存于同目录 `factory-flash-16mb.sha256`；设备身份、工具版本和校验结果保存为 `manifest.json`。正式读取日志为 `read-flash-full-legacy.log`，失败与诊断日志及旧部分文件保留在同一目录，但部分文件不能代替正式备份。

## 实际分区表

从正式备份的 `0x8000` 位置解析得到，与官方完整固件布局一致；CSV 保存在备份目录的 `partition-table.csv`。

| 名称 | 偏移 | 大小 |
| --- | --- | --- |
| nvsfactory | `0x9000` | 200 KiB |
| nvs | `0x3b000` | 840 KiB |
| otadata | `0x10d000` | 8 KiB |
| phy_init | `0x10f000` | 4 KiB |
| model | `0x110000` | 960 KiB |
| factory | `0x200000` | 8 MiB |
| storage | `0xa00000` | 6 MiB |

## 恢复边界

此备份仅对应这台 S3 V2 的读取时状态，包括引导程序、分区、厂家应用及 Flash 内配置和资源；不包含 SD 卡内容、eFuse 或源码。它与原 C5 备份分开保留。

只有用户明确要求恢复时才执行写回。恢复前先核对设备身份、Flash 容量、完整文件长度和 SHA256，使用正式 `factory-flash-16mb.bin` 从 `0x0` 写回该 S3。不能使用旧 C5 的备份文件或恢复命令。读取备份本身不擦除或写入 Flash；esptool 的 stub 仅在 RAM 中临时运行，完成后复位启动原固件。

## 后续开发

等待用户恢复后，把汽车展示注册为厂家主界面里的 App；素材文件存放在 SD 卡，点击图标才进入展示，退出返回主界面。源码准备和未验收项见 `docs/s3-migration.md`。

同日用户在重新插拔 USB 解决黑屏后，明确恢复白色汽车 App 测试及烧录。测试版已
写入，使用 90 帧独立 Flash 测试包，显示与 Home 返回经用户确认。完整 SD 方案
仍等待后续；本文件记录的完整厂家备份保持不变，测试结果见 `docs/s3-car-app-test.md`。
