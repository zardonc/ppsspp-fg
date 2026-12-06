> 历史文档：以下步骤仅适用于版本 107。当前分支使用固定 ×2，DLL 从图形设置菜单导入，已移除游戏调试日志；请参阅 [当前使用说明](android-lsfg-120hz.md)。

# Android LSFG ×2 / ×3 游戏测试包

当前游戏包：`arm64-lsfg-game-4` / 107，包名 `org.ppsspp.ppsspp.fgtest`。
新增 ×3：每对相邻原始帧生成两张中间帧；保留 ×2。
需要 Android 11+、ARM64、Adreno、Vulkan 1.2、SDR及内置单屏。
固定以稳定 30 FPS 游戏为输入。×2 要求实际 60 Hz；×3 要求实际至少 90 Hz（含 120 / 144 Hz），
60 Hz 下选择 ×3 会回退原始帧。本包在游戏最终合成画面上调用 LSFG。
开关默认关闭，倍率默认 ×2，覆盖安装后需手动选择 ×3。

## 安装和启用

1. 安装 `target/delivery/ppsspp-arm64-lsfg-game-x3-diagnostic.apk`，可覆盖游戏版 105 / 106，保留已导入的 DLL。
   不必卸载旧版。使用 adb 时运行 `adb install -r -d APK路径`，确认安装成功及版本 107。
2. 打开 **PPSSPP Frame Gen Test**。尚未导入时选择自己拥有的 Lossless Scaling 3.2.2
   `Lossless.dll`，校验成功后点击 **Open PPSSPP for game testing**。
3. 测试 ×3 时在系统设置将屏幕设为 90、120 或 144 Hz；×2 设为 60 Hz。
   将 LSFG 设置组里的 **Framerate mode** 选为 **Default（默认）**。
   原有 Request 60 Hz / Force 60Hz 会申请 60 Hz，不适用于 ×3。该选项沿用原有
   Activity 重建操作；必要时完全退出 PPSSPP 后重新打开，清除旧 Surface 的 60 Hz 请求。
   日志 `mode` 记录实际刷新率，系统设置的标称值不代替日志确认。
   在 PPSSPP 的图形设置选择 Vulkan；关闭跳帧、
   自动跳帧、重复帧渲染，以及要求 60 FPS 重绘的后处理。使用单个内置显示屏。
4. 选择能稳定运行在原始 30 FPS 的游戏。先关闭 LSFG 玩一段，
   先启用图形设置的 **Enable LSFG**，再将 **LSFG multiplier** 选为 **×3**，
   重复同一场景。Enable LSFG 是总开关，并非额外的计算测试开关。切换倍率或刷新率会清空历史及计数。
5. 初次建立计算管线可能停顿数秒。PSP 的 FPS 计数仍显示原始游戏帧率，
   不能用它判断插帧是否执行。暂停后查看图形设置里的 **LSFG status**，
   `generated` 大于零说明至少一次生成/原始帧呈现调用已成功返回。
   仅停留在菜单时不会触发插帧；返回菜单查看本显示模式下的累计计数。
   ×3 初始化日志应显示 `outputs=2`，呈现日志应显示 `multiplier=3`；
   预热后同一模式的两个连续统计点，`generated` 增量应为 `sources` 增量的两倍。
   不要用初次预热或历史重置前后的累计比值判断倍率。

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
×3 在 90 Hz 时目标输出为每秒 90 张图像。在 120 / 144 Hz 上仍提交同样的三帧序列，
不增加到屏幕的刷新次数，FIFO 下显示间隔可能不均匀，不能仅凭计数宣称呈现节奏通过。
如果系统自动降到 60 Hz，日志会记录显示模式回退；先确认实际刷新率再判断调用失败。

首版报告已进入 `initializing`，但在 `swapchain entry points are unavailable` 处回退，
没有 `initialized` 或 `present`，因此确实未生成帧。
版本 105 / 106 的用户回传已验证 Adreno 750 上的 ×2 调用和正常画面。新包复测时，
请确认导出信息中的应用版本为 107，最新会话日志出现 `initialized`，随后 `present` 中
`generated` 持续增加。只有 `initialized` 不能证明插帧调用已完成。
如仍为零或崩溃，导出新日志，并提供游戏名称及测试场景。

## 实现边界

- 复用 PPSSPP 的 `VulkanPresentation` 及正常交换链创建/恢复流程。
  呈现元数据在主线程合成结束后取得，通过 `BeginPresent` 按队列顺序快照。
- 用真实 `DisplayFireActualFlip` 序号和 PSP vblank 间隔识别原始帧；连续八个间隔均为
  两个 vblank 才进入 ×2 或 ×3。菜单、重复渲染、跳帧、快进、读档、刷新率变化均作废历史。
- 计算遵循 PPSSPP-NX `36d14931f058dc0f194447a9f92d4f09ad12f2e9` 的借用设备、本地 context、
  首帧 seed slot 1、不 dispatch，随后 current slot 0/1 交替。×2 单输出；×3 双输出，
  复用后端的 1/3、2/3 时间位置，按第一生成帧、第二生成帧、当前原始帧的顺序呈现。
  FP32、flow scale 0.5、performance mode。重置后保留 NX 的两次计算预热。
- 本包将计算图最长边暂限为 960 像素，生成帧放大到交换链大小；当前原始帧单独保留完整分辨率。
  使用 Vulkan blit 处理 RGBA/BGRA 通道转换，呈现信号量按交换链图像管理，命令槽由 fence 保护。
  第二生成帧使用独立获取信号量和命令缓冲；当前原始帧恢复提交的 fence 保护整组 GPU 命令。
- DLL 缺失、初始化/能力检查失败，以及尚未提交 GPU 工作的录制失败，回退原始帧。
  已提交后的 surface/设备错误交由 Vulkan 恢复流程处理，可能导致退出；不能重新消费已经使用过的信号量。
- 不包含 Adaptive、60 FPS 游戏插帧、HDR、多显示屏或独立 UI 图层插帧。
  游戏 HUD、触控和文字属于合成输入，可能出现插帧伪影；“果冻感”不作为调用失败判据。

## 编译和验证

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgGame `
  -PANDROID_VERSION_CODE=107 -PANDROID_VERSION_NAME=arm64-lsfg-game-4
```

该选项同时启用既有计算测试和 DLL 导入入口，ABI 限定为 `arm64-v8a`。
标准构建默认不编译游戏 LSFG 路径。旧 NDK 构建没有新增此选项。

沿用用户确认的 DLL 校验/提取和设备计算测试边界；没有新增自动呈现测试。
现有设备报告验证了独立计算双输出及版本 105 / 106 的 ×2 游戏调用；不能代替版本 107
的 ×3 呈现、性能和生命周期验收。输出数量进行运行时校验，调试构建断言生成计数上界。
最终构建信息和本轮验证结果见交付目录的 `game-x3-diagnostic-build-info.json`。

GPU/时序回归风险集中在图像布局、信号量复用、交换链恢复、额外 GPU 负载和输入显示延迟。
没有改变 PSP 时钟或存档序列化格式。暂无本地真机，新包 ×3 尚待用户设备复测。

## 版本 106 的 Lenovo 回传与版本 107 诊断

回传设备为 LENOVO TB321FU，Android 14 / API 34，Adreno 750；版本 106，源码 1141d80d6b。
三个 ×2 会话均完成初始化和呈现。日志没有任何 `outputs=2` 初始化或 `present: multiplier=3`。
×3 / 60 Hz 两次被刷新率限制拦住；×3 / 120 Hz 会话仅有模式日志，没有入口阻塞条件，
不足以判断是总开关、游戏条件还是连续原始帧检查。不能据此归因于着色器或双输出计算。

版本 107 同步内屏刷新率变化，解除 ×3 的 121 Hz 上限，明确 Enable LSFG 总开关。
保留原有 30 FPS、DLL、计算和呈现流程，新增测试包的 `gate` 诊断记录。
记录在状态变化时最多每秒一条，状态不变时每五秒一条，不逐帧刷盘。
它记录 `enabled`、`eligible`、`eligibility`、实际 `refresh`、`display-request`、
原始帧 `sequence` / `previous`、PSP vblank `delta`、`stable`、`attempted` 和 `runtime`。
display-request 沿用既有 AndroidFramerateMode：0 Default，1 Request 60 Hz，2 Force 60Hz。
`reason=ready` 仅表示通过前置检查；计算和呈现成功仍以 `initialized` 与 `present` 为证据。
这些诊断保留在 LSFG 游戏测试构建，不纳入标准构建。

真机反馈循环：用同一 30 FPS 游戏场景分别测试 ×2 / 60 Hz 与 ×3 / 90、120 或 144 Hz，
每组至少正常游玩 20 秒后导出日志。×3 应出现 `outputs=2` 与 `present: multiplier=3`，
预热后的统计增量应满足 generated = 2 × sources。若未触发，回传包含 `gate` 的完整 ZIP，
注明 Enable LSFG、Framerate mode、系统刷新率和游戏名称；不要仅截取菜单状态。
无本地设备且用户已选择手动呈现验收，因此不新增呈现单测或浅层模拟测试；
现有回传只是失败证据，不能以离线日志解析或编译通过宣称 ×3 已修复。
