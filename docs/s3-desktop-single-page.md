# S3 三个 App 单页桌面

日期：2026-10-12。用户要求删去两个空白页和底部三个分页标志，三个 App 更居中，底部减少留白。

厂家 AppLauncher 默认 `table.default_num=3`，即使只注册三个 App，仍会创建三页。入口样式改为一页，保留 Car Display / Clock / Settings 的安装顺序、140×140 图标容器和 98×98 图片；仍为两列两行，上排两个，下排单个居中。保留已确认的状态栏高度 44、两侧留白 32 和桌面起点 y=76。图标区高度从 284 改为 344，距屏幕底部 28 像素；行间距随容器高度计算为 21 像素。

`tools/patch_s3_desktop.py` 为被 Git 忽略的厂家 AppLauncher 提供可重复补丁，并接入构建脚本。一页配置使用居中 flex 排列，禁用页容器滚动；实际仅一页时隐藏分页标志及禁用主容器滚动。既有桌面左右手势因没有前后页而不会切换。没有用透明标志掩盖空白页。

ESP-IDF 5.5.5 构建通过，补丁重复执行源码 SHA256 不变。固件目录 `artifacts/s3-desktop-single-page-2026-10-12`，镜像 3,179,408 字节，SHA256 `0cc43054a634e4408425ba45c6d977fdf94b133b9f6a782269e26c537b2d7843`。

首次烧录调用误用 IDF 5.5 Python 环境，其 esptool 缺少 `attach_flash` API，失败发生在写入前；日志保存在 `flash-environment-attempt.log`。后改用此前成功的 Python v6.0.2 环境及 esptool 5.3.1，通过 COM4 只写 `0x200000` 应用分区，写入摘要校验通过。厂家 SPIFFS MD5 `abf3fc52ab8e8d557148cc656d014b26`，应用槽外两区域摘要前后一致，见 `flash.log` / `flash.json`。

15 秒 `startup.log` 确认单页配置、桌面 y=76 / height=372、table=368×344、两行两列 140×140 容器；启动自动进入 Car Display、SD 720 帧读取正常、双 DMA active=1。未出现 panic、看门狗或内存不足；仍有既有电量 label 日志，不称完全无错误。启动配置证据不能代替实际桌面滑动与点击的人工验收。

本轮保留开机自动进入汽车、720 帧 SD、惯性、Motion、亮度、PWR 与 WLAN 修复；不重测 FPS，不恢复其他暂停事项。实物图标间距、无空白分页和三个 App 的点击需本版人工确认。
