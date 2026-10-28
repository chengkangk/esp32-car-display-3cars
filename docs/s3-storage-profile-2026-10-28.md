# 正常播放读取分段统计（2026-10-28）

用户要求继续优化。本轮先拆分已观察到21～56ms的读取时间，避免继续盲调缓冲。CarPack readFrame重置单帧计时，read中累计实际lseek、VFS read、memcpy的墙钟时间，readFrame另计CRC。正常CRC/边界/定位/回退语义保持。墙钟时间包含调用内任务被抢占的时间，io_us不能单独代表卡内部耗时。

CarPerf保存累计帧调用数、VFS调用数、成功载荷字节、seek/io/copy/crc累计us、错误数，以及单帧分段总和的历史最大值。TRACE在既有MTRACE END之后附加STORAGE lifetime与WORK lifetime，不往环形trace逐帧追加事件，不在GUI/ISR打印。两个相同模式播放前后快照差值用于完整时段统计；max_sum_us为历史最大值，不能相减成窗口最大值/P95。计时本身有开销，需要保留与无计时固件的差别。

WORK累计计数覆盖当前明确分支的read/decode过时淘汰、重复帧、pending替换、GUI有效性淘汰；不是全部取消原因，也不代表这些工作都可以避免。读取统计包含本进程其它CarPack读取；采集期间不得做安装、QOI验证或benchmark。模式切换和开包会影响计数，应在模式稳定且素材就绪后取起始快照。

证据目录 artifacts/s3-storage-profile-2026-10-28/。本轮为定位瓶颈，尚不构成已确认的流畅度优化。
