# S3 Settings WLAN 一直转圈修复

日期：2026-10-12。用户报告 Settings → Wi-Fi 打不开，进一步确认实际表现为进入 Wi-Fi 页后一直转圈。本轮只修复 WLAN 页面，保留开机自动进入汽车、720 帧 SD、Touch 惯性、Motion、Home/PWR、亮度及 40 行双 DMA。

## 复现和原因

`artifacts/s3-wifi-page-fix-2026-10-12/reproduce.log` 确认点击 WLAN 后进入 `WlanPage::run()`，成功扫描 13 个 AP，取前 5 个。页面进入时把自身状态设成 WIFIOPEN，扫描又改成 WIFISCAN；后台服务在页面打开前已经连网时，不会重发 GOT_IP。扫描回调仅依据页面状态判断连接，误判未连接，隐藏列表、禁用开关并向常驻服务发送 RECONNECT。驱动随后提示 `sta is connected, disconnect before connecting to new ap`，页面却没有新的完成事件恢复列表。

## 修改

`tools/patch_s3_wifi_page.py` 在 Wi-Fi worker 中调用 `esp_wifi_sta_get_ap_info()`，把实际连接状态与 STA 配置通过已有临界区及页面 generation 一起发布。GUI 扫描回调读取该快照，已连接时显示当前网络。已保存但尚未连接的网络继续交给常驻服务自动重连，扫描回调不重复发送 RECONNECT，也不隐藏已扫描的列表或禁用开关。Wi-Fi 驱动调用不进入 LVGL 回调。

厂家 Settings 源码目录被 Git 忽略，因此构建脚本加入可重复执行的补丁；归档包含修改后的 WlanPage.cpp/.hpp。补丁重复执行前后两个源文件 SHA256 一致。

首版烧录后用户确认第一次打开正常，但关闭再打开 Wi-Fi 后无法滚动，并补充可能是关闭时隐藏的条目未恢复。代码检查发现扫描条件依赖 `Wifi_state == WIFIOPEN`，开启后 GOT_IP 可将状态先改为 CONNECTED，跳过扫描；旧条目仍为隐藏状态。这是源码中的可能时序，第二次被动采集窗口没有捕获用户操作，不冒充该窗口已复现。

第二版将扫描请求独立为 `scan_requested`：进入页和成功开启/忘记网络后置位，worker 消费，连接事件不清除；开关切换递增页面 generation，旧扫描/异步回调不更新新一轮界面。扫描完成仍重建网络条目，并更新布局、恢复竖向滚动、回到顶部。增加列表高度、剩余滚动范围及滚动开始日志，方便核对条目恢复。首次镜像和对应构建/烧录/启动日志保存在 `attempt-01/`，第二版为 `attempt-02/`，不把早期版人工反馈当作最终版验收。

用户随后确认 Available WLAN 没有数据。`attempt-02/verify-final.log` 捕获关闭/开启，重新开启后约 200 ms 返回 0 AP，列表 height=344 / bottom=-164，随后自动连接成功并收到 GOT_IP。说明空列表确实没有可滚动内容，扫描与后台自动连接并发仍有问题。

最终版新增常驻服务 `scan_wifi_networks()`，在已有 `_wifi_mutex` 内完成阻塞扫描和获取 AP，与 start/stop/reconnect 串行。只由 Wi-Fi worker 调用，GUI 不持有此锁或等待扫描。若连接已经在进行导致扫描失败/返回空记录，间隔 1 秒、最多重试 3 次；用 generation 阻止旧会话更新新页面。保留上述独立扫描标记与滚动恢复。补丁重复执行前后 WLAN 和 system_status 四个源文件 SHA256 一致。

## 验证与当前状态

ESP-IDF 5.5.5 最终构建通过（build-serialized-scan.log）；最终镜像为 `artifacts/s3-wifi-page-fix-2026-10-12/s3_car_app.bin`，3,179,120 字节，SHA256 `3123f47b820ce620fb2f4ed05a88fd3eed4021ffc33592ca91a59ec60da0094c`。首版为 3,178,176 字节、`d13f4e21…`；第二版为 3,178,704 字节、`43addf63…`，独立归档。

COM4 同设备仅写应用 `0x200000`。最终版写入摘要校验通过，厂家 SPIFFS MD5 `abf3fc52ab8e8d557148cc656d014b26`，应用槽外两区域摘要前后一致；SD 素材未重传，分区表及其他 Flash 数据保留。最终证据使用根目录 flash.log、flash.json。

最终版 15 秒 startup.log 确认主程序启动、40 行双 DMA active=1、自动进入 Car Display、读取 SD 720 帧；无 panic、看门狗或内存不足记录。既有状态栏电量 label 日志仍存在，不推定与 WLAN 卡住同因。

用户对最终版的“关闭再打开 Wi-Fi、等待扫描、Available WLAN 出现条目、上下滑动及返回”回复“网络条目和滑动、返回都正常”，确认所请求的本版 WLAN 实机回归通过。保留当前固件；不扩大为所有路由器/长期网络稳定性验收。未重测 FPS，不恢复偶发黑屏等其他暂停事项。
