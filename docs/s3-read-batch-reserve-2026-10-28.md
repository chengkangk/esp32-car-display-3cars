# 16KiB读取准入与实际启用（2026-10-28）

上版实机Reader均staging=8192，未启用16KiB。用户要求继续优化。本轮保留16KiB分块，仅修正准入并增加决策日志。

屏幕DMA scratch 29440字节在pack打开前已分配，旧启动最大DMA块53248，原65536门槛拦截候选。新逻辑分配前要求largest>=16384+32768+64；分配后再实测largest>=32768，不满足则释放16KiB并回退8KiB。对齐、CRC、直接读取回退保持。32KiB是本轮实验保留量，不是整个系统任意场景内存充分的保证。

新增Read batch日志包含status、dma_before、dma_after、reserve，可分辨门槛不足、分配失败和分配后余量不足。成功必须以status=enabled、Reader staging=16384为准。

验证/部署证据 artifacts/s3-read-batch-reserve-2026-10-28/。收益尚待正常播放对照，不能将启用大缓冲等同于流畅度提升。

## 本轮实测

本地回归/读计划矩阵/完整构建通过，镜像3890928字节 SHA256 c0878ae66b38aca61097d82231a05ae06645e0fcb787f96d5ed2fd7c4fe40b12。COM9目标MAC核对后应用区保护写入及启动通过，保留区检查通过，串口已释放。

两次开包实际status=reserve_limit，dma_before=38912、dma_after=38912，低于准入49216；staging=8192，16KiB未尝试分配。因此无有效的大分块性能对照，不应声称改善。启动早期largest_dma=53248不能用于开包时容量预算。本轮未继续降低reserve，未运行TRACE或BENCH，未切换Auto；JPEG/QOI素材正常。
