# Auto 复用 Touch 公共供帧路径（2026-10-28）

后续针对用户反馈的流畅度退步，已在当前公共路径上[单独恢复 Auto 去重](s3-auto-touch-dedup-2026-10-28.md)。下文描述首次共用路径版本。

本轮用户授权按照只读方案改代码，仅进行本地实现、构建和回归；未授权或执行串口、烧录、SD 写入、实机性能测试。

## 实现

- Auto 仅作为 GUI 线程中的恒速输入源：`CarAutoControl` 根据实际经过的毫秒数与素材帧数计算有符号步长，整数余数累计不足一个视角的部分。目标转速保持 13.5 秒一圈；正向与 Touch 正向位移一致，递减素材索引。
- Auto 和 Touch 正常模式均通过 `car_frame_step` / `requestFrame` 提交最新目标，使用 `takeTouch` 的有效读取结果复用、同一套解码前后检查、8 帧 LRU、邻帧预取、公共 pending 发布和 GUI 有效性判断。
- 撤掉 Auto 独立时间轴截止时间、三帧待播放队列、精确未来索引读取、自适应呈现周期与独立发布去重分支。显示按公共流程消费准备好的画面，不额外等待 Auto 截止时间。
- 暂停/恢复、滑动换向、页面遮挡和重新显示时，清除 Auto 时间余数；需要重启 Auto 时从当前已显示视角开始，并通过 epoch 使旧方向任务失效。遮挡和暂停时间不会计入下一次旋转步长。
- Touch 2 像素/帧、惯性参数、手势判定及正常 16 ms GUI / 15 ms 刷新周期保持。JPEG/QOI 素材、读卡/解码底层和局部刷新算法未改。
- BENCH8/9 保留固定速率 Motion 诊断路径；诊断结束重置 Auto 输入时钟并请求原保存视角。诊断数据不代替正常 Auto 的实机结论。

## 诊断口径

正常 Auto 的 TARGET detail 现在与 Touch 一样表示有符号方向（+1/-1），不再是毫视角/秒速率；速度应根据时间戳和循环索引变化计算。本版不再产生 AUTO_PLAN 截止时间事件，保留枚举以兼容历史记录。Auto 使用公共 Touch 读取统计。

13.5 秒一圈表示目标角速度，并不保证所有素材视角都能显示。实际供帧不足时仍会跳过部分素材视角；本轮实现尚不能证明面板长间隔减少或视觉流畅度改善。

## 验证

本地测试和构建由专用 tester（gpt-6-luna/high）执行，证据目录为 `artifacts/s3-auto-touch-shared-2026-10-28/local-01/`。结果如下：

- `git diff --check` 退出码 0。
- 7 项 host 编译通过：Auto schedule、Auto pipeline、Touch pipeline、Touch read、Touch inertia、dirty plan、perf algorithms；其中 Auto/Touch 两项实际流水线运行用例均退出码 0。
- 完整 `tools/build_s3_car_app.ps1` 构建退出码 0；保留 ESP-IDF 子模块版本、Kconfig、M_PI 重定义等警告。
- 镜像副本 `local-01/s3_car_app.bin` 为 3,890,320 字节，SHA256 `2918f3a174b05c83dba64de1d2423294d1de2269ea1a86ac6bb98cffc7eda94c`。基线 HEAD `f17557b13eaffc85b1c7ef41d11e70838288edd2`，构建包含本轮未提交改动。
- 证据：`host-validation.log`、`build.log`、`build-artifact.txt`、`source-review.txt`。tester 首次误用 zig run 启动已生成 exe 的命令退出 1；随后直接运行 exe 通过，命令误用保留在日志中。
- 尚未烧录、测量正常 Auto 面板完成间隔或进行实物交互验收；不将构建通过表述为流畅度提升。

工作区原有测试修改与 Motion 测试删除保留；其中 Auto 流水线测试按新方案调整为生产 Touch 读取路径回归，不再断言已撤掉的 deadline 行为。
