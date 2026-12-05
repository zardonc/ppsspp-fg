# Android LSFG ×2 游戏测试包

当前游戏包：`arm64-lsfg-game-2` / 105，包名 `org.ppsspp.ppsspp.fgtest`。
修复首版 Android 借用设备路径未加载交换链呈现函数的问题。
需要 Android 11+、ARM64、Adreno、Vulkan 1.2、SDR、内置单屏及实际 60 Hz 显示模式。
本包在游戏的最终合成画面上调用 LSFG。开关默认关闭。

## 安装和启用

1. 安装 `target/delivery/ppsspp-arm64-lsfg-game.apk`，可覆盖游戏版 104 或调用版 103，保留已导入的 DLL。
   不必卸载旧版。使用 adb 时运行 `adb install -r -d APK路径`，确认安装成功及版本 105。
2. 打开 **PPSSPP Frame Gen Test**。尚未导入时选择自己拥有的 Lossless Scaling 3.2.2
   `Lossless.dll`，校验成功后点击 **Open PPSSPP for game testing**。
3. 在系统设置中将屏幕设为 60 Hz。在 PPSSPP 的图形设置选择 Vulkan；关闭跳帧、
   自动跳帧、重复帧渲染，以及要求 60 FPS 重绘的后处理。使用单个内置显示屏。
4. 选择能稳定运行在原始 30 FPS 的游戏。先关闭 LSFG 玩一段，再启用图形设置中的
   **LSFG ×2 (30 FPS game test)**，重复同一场景。
5. 初次建立计算管线可能停顿数秒。PSP 的 FPS 计数仍显示原始游戏帧率，
   不能用它判断插帧是否执行。暂停后查看图形设置里的 **LSFG status**，
   `generated` 大于零说明至少一次生成/原始帧呈现调用已成功返回。
   仅停留在菜单时不会触发插帧；返回菜单查看的是本会话的累计计数。

DLL 和提取的商业着色器不包含在 APK 中。此包沿用原有 DLL 校验和导入路径。

## 回传证据

结束测试后打开 **PPSSPP Frame Gen Test**，点击 **Export game test log**，
回传 `ppsspp-lsfg-game.zip`，并注明游戏名称、测试场景、是否流畅、颜色/方向是否正常，
以及打开/关闭 LSFG 前后的感受。必要时附一小段录屏，但录屏的采样率未必能反映屏幕所有呈现。

建议各测试一次：正常游戏、暂停再继续、快进再恢复、保存/读取状态、切后台再返回、旋转屏幕。
发生崩溃后先从 Frame Gen Test 导出日志。日志追加记录 surface 会话，切后台和重建不会覆盖旧证据。
导出包含应用版本、Android/设备型号，以及游戏过程中已刷盘的 `lsfg-game.log`；不导出 DLL 或游戏文件。

日志含设备/交换链能力、初始化阶段、历史重置，以及间隔输出的 `sources`、`generated`、`originals`。
这些是成功返回的调用计数，不能证明每张图片都被屏幕显示；显示节奏由本轮真机手动测试验收。
日志时间为单调时钟，初始化耗时不等于单帧 GPU 插帧耗时。

首版报告已进入 `initializing`，但在 `swapchain entry points are unavailable` 处回退，
没有 `initialized` 或 `present`，因此确实未生成帧。新版复测同一稳定 30 FPS 场景时，
请确认导出信息中的应用版本为 105，最新会话日志出现 `initialized`，随后 `present` 中
`generated` 持续增加。只有 `initialized` 不能证明插帧调用已完成。
如仍为零或崩溃，导出新日志，并提供游戏名称及测试场景。

## 实现边界

- 复用 PPSSPP 的 `VulkanPresentation` 及正常交换链创建/恢复流程。
  呈现元数据在主线程合成结束后取得，通过 `BeginPresent` 按队列顺序快照。
- 用真实 `DisplayFireActualFlip` 序号和 PSP vblank 间隔识别原始帧；连续八个间隔均为
  两个 vblank 才进入 ×2。菜单、重复渲染、跳帧、快进、读档、刷新率变化均作废历史。
- 计算遵循 PPSSPP-NX `36d14931f058dc0f194447a9f92d4f09ad12f2e9` 的借用设备、本地 context、
  首帧 seed slot 1、不 dispatch，随后 current slot 0/1 交替、单输出，以及先生成帧再当前原始帧的顺序。
  FP32、flow scale 0.5、performance mode。重置后保留 NX 的两次计算预热。
- 本包将计算图最长边暂限为 960 像素，生成帧放大到交换链大小；当前原始帧单独保留完整分辨率。
  使用 Vulkan blit 处理 RGBA/BGRA 通道转换，呈现信号量按交换链图像管理，命令槽由 fence 保护。
- DLL 缺失、初始化/能力检查失败，以及尚未提交 GPU 工作的录制失败，回退原始帧。
  已提交后的 surface/设备错误交由 Vulkan 恢复流程处理，可能导致退出；不能重新消费已经使用过的信号量。
- 首版不包含 ×3、Adaptive、60→120、HDR、多显示屏或独立 UI 图层插帧。
  游戏 HUD、触控和文字属于合成输入，可能出现插帧伪影；“果冻感”不作为调用失败判据。

## 编译和验证

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgGame `
  -PANDROID_VERSION_CODE=105 -PANDROID_VERSION_NAME=arm64-lsfg-game-2
```

该选项同时启用既有计算测试和 DLL 导入入口，ABI 限定为 `arm64-v8a`。
标准构建默认不编译游戏 LSFG 路径。旧 NDK 构建没有新增此选项。

沿用用户确认的 DLL 校验/提取和设备计算测试边界；没有新增自动呈现测试。
现有设备报告验证了独立计算调用，不能代替本游戏包的呈现、性能和生命周期验收。
最终构建信息和本轮验证结果见交付目录的 `game-build-info.json`。

GPU/时序回归风险集中在图像布局、信号量复用、交换链恢复、额外 GPU 负载和输入显示延迟。
没有改变 PSP 时钟或存档序列化格式。暂无本地真机，不能宣称游戏插帧已在设备上通过。
