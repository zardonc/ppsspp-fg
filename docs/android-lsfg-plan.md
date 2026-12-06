# PPSSPP Android LSFG 帧生成实施规划

2026-12-05 当前游戏实现调整：先跳过 ×3 和 Adaptive，复用 NX 固定 ×2，
增加主动显示模式请求及稳定 60 FPS→120 Hz 路径，保留 30 FPS→60 Hz。
当前范围和手动验收见 [120 Hz 游戏测试](android-lsfg-120hz.md)。
下文 ×3 / Adaptive 为后续规划，不代表本版游戏支持。

2026-12-03 确认方案。本次 LSFG 开发与真机验收仅覆盖使用 Adreno GPU 的 Android Vulkan 设备，包含关闭、固定 ×2、固定 ×3 和 Adaptive。首轮验证建议使用 Android 11+、arm64-v8a、SDR、内置单屏和 FIFO 呈现。对外列出的支持范围以实测通过的 Adreno 型号、驱动版本和显示模式为准。

## 源码基线

- 本地 fork 检出 `a21c3f379f22b94b5e6e5d500607fdc05635604f`，日期为 2026-12-02。2026-12-03 查询原版 `master` 为 `22ceb12c0afa96a801a48feb4f9f69bcbb986d19`，并在该提交复核了呈现接口和 Android 刷新率入口。实施前从届时确认的上游提交建立功能分支并更新子模块。[原版提交][upstream]、[呈现接口][presentation]、[Android Activity][activity]
- PPSSPP-NX 的 `master` 为 `36d14931f058dc0f194447a9f92d4f09ad12f2e9`。Vulkan 桥借用应用已有的 Vulkan device，从用户 DLL 的 PE 资源中提取 SPIR-V，在本地 context 中运行。桥接固定请求一个生成帧。内嵌后端的 `openLocalContext` 接受生成帧数量，为 ×3 提供复用入口，Android 的实际输出仍需验证。[NX Vulkan 桥][nx-bridge]、[本地 context][nx-context]、[DLL 解析][nx-dll]
- 以下文件范围以本地源码为依据，实施时按新基线重查调用点。[背景调研](../../allnotes/Projects/PPSSPP-NX帧生成与Android移植可行性调研-2026-12-02.md)

## 实现思路与改动边界

游戏输出携带原始帧序号和时间戳，经 Vulkan 渲染进入有界历史缓冲。LSFG 使用前后两张原始帧生成对应时间位置上的图像。呈现器把原始帧和生成帧按时间顺序交给 Android swapchain。PSP 时钟、输入采样、音频和游戏 FPS 继续走原有路径。UI 重绘、重复提交和无效帧对沿用普通呈现策略，不能靠 `EndFrame()` 调用次数推算原始帧率。

| 范围 | 建议改动与复用 |
| --- | --- |
| Android 入口和生命周期 | `android/jni/app-android.cpp` 已创建 `VulkanGraphicsContext` 并调用 `InitSurface(WINDOWSYSTEM_ANDROID, ...)`。在此接入 Android 专属工厂。用 `Common/GPU/Vulkan/VulkanGraphicsContext.cpp` 的 surface 初始化、缩放和释放边界安装及清理 presenter，优先通过既有 `SetPresentation()` 接入。参考 `libretro/LibretroVulkanContext.cpp` 的安装顺序。仅在实际选用 Adreno 且通过 Vulkan 能力检查时允许安装 LSFG presenter。其他 GPU 继续使用原有呈现路径。 |
| Vulkan 呈现 | 复用 `VulkanPresentation`、`VulkanFrameData.cpp` 的 acquire/present 分派和 `VulkanRenderManager.cpp` 的后缓冲重建。新增 presenter 管理虚拟渲染图像和 Android 真实 swapchain 的衔接，并明确谁拥有图像、队列及同步对象。优先保留上游 WSI 创建与恢复逻辑。若实验证实接口缺少每帧元数据或资源重建信号，只添加有默认行为的窄扩展。 |
| LSFG 计算 | 选择性移植 NX 的本地 context、PE reader、shader registry、compute graph 和所需 Vulkan 公共代码，保留来源和许可证。用 PPSSPP 已有 device/queue，审核 NX 的 loader、Switch 路径、NVK 专用 shader 和同步假设。将移植代码单独放置，通过 CMake 的 Android/Vulkan 条件接线。`android/jni/Android.mk` 仅在计划支持同一功能的旧 NDK 构建时增加对应接线，并验证默认旧构建。 |
| 原始帧识别 | 从 `Core/HLE/sceDisplay.cpp` 的展示/flip 语义和 `UI/NativeApp.cpp` 的最终合成边界追踪元数据。先用帧序号与追踪数据验证信号和实际游戏图像的对应关系，覆盖 30 FPS 游戏在 60 Hz PSP 显示节奏下的重复帧，以及跳帧、暂停、快进和读档。首轮建议使用游戏中的最终合成图像，记录叠加层伪影，出现不可接受的 UI 伪影再评估游戏图像与应用叠加层分离。 |
| 呈现节奏 | 复用 `PpssppActivity.java` 的 `applyFrameRate()`，给 Android 增加最小目标刷新率传递。目前 Vulkan render loop 启动请求 60 Hz。`Surface.setFrameRate()` 是提示，调度必须跟随实际显示模式。用显示时基与可用的 Vulkan 呈现时间机制验证真实输出，扩展不可用时评估 Choreographer 或 Android Frame Pacing。所有提交与 present 复用现有队列所有权与串行化，避免在原始帧路径无界等待。 [Android 刷新率说明][android-rate]、[Android Frame Pacing][android-pacing] |
| 设置和文件导入 | 在 Android Vulkan 图形设置提供关闭、×2、×3、Adaptive、目标 FPS 和 DLL 状态。复用现有 `ACTION_OPEN_DOCUMENT` 文档选择管线，将有大小上限的 DLL 复制到应用私有路径并原子替换。文件校验失败保留上次有效版本，缺失或不兼容时给出原因并使用普通 Vulkan。先实现全局设置和英文文案。 |

同一 surface 生命周期内，初始化失败、模式变化、暂停、切后台、旋转、swapchain 重建和设备丢失都要明确停产、退出队列、作废帧历史与重建资源的顺序。必须遵守图像布局、queue-family ownership、fence/semaphore 复用规则，并核实实际 swapchain 格式和 `TRANSFER_DST` 用法。FG 专属初始化失败回退至普通 Vulkan。设备或 surface 丢失交由上游的恢复路径处理。验证同步、回退和释放后再增加额外生成帧槽位。

## 三种模式与验收口径

| 模式 | 计算与呈现 | 首个验收场景 |
| --- | --- | --- |
| 固定 ×2 | 每对相邻有效原始帧生成一张中间帧。验证 NX 的单输出计算及正确的图像时间顺序。 | 稳定 30→60，再在实测可用的 120 Hz 模式验证 60→120。 |
| 固定 ×3 | 每对生成两张，对应区间约 1/3、2/3。先验证后端时间参数、两张不同输出及资源同步，再依次调度。 | 30→90，使用实际运行在 90 Hz 的设备。设备和 GPU 预算通过后再宣称支持其他输入与刷新率组合。 |
| Adaptive | 按目标输出时钟选择采样时刻，根据实际原始帧间隔动态生成分数倍率所需的帧。可能跳过部分原始帧的直接呈现。需要验证选定 DLL 的着色器参数能覆盖任意所需的插值相位，并定义历史、缓冲延迟、截止时间与掉帧策略。 | 以 60→144 作为分数倍率场景，再回放带原始帧率波动的序列。若只能做整数倍率切换、重复帧或刷新率切换，则 Adaptive 验收仍未完成。 [Lossless Scaling 官方 AFG 定义][adaptive] |

固定模式按能力诚实降级。30 FPS ×3 请求 90 FPS，而设备实际锁定 60 Hz 时，首版建议提示目标不可用并回到普通 Vulkan，由用户决定是否改选 ×2。对模式切换、停顿、非连续帧、快进、加载和不稳定帧率设置历史清空或暂时旁路。GPU 来不及完成时优先维持游戏运行，丢弃过期生成帧，避免追赶产生连串延迟帧。

## DLL 和设备前提

- 用户自行提供合法取得且与固定 registry 匹配的 `Lossless.dll`。Android 路径将其作为 PE 数据读取并提取 GPU 模块，全程无需执行 Windows PE 或调用 Windows 导出，PE 的 CPU 架构不直接决定着色器能否使用。兼容性取决于 DLL 构建与资源布局、着色器模块、描述符及常量接口、精度变体和目标 GPU。NX registry 使用固定资源编号和偏移。其他应用未在界面标注版本限制，无法据此确认其接受哪些 DLL 构建。不同构建若保留所需资源和着色器接口，可以复用同一适配代码。建议按所需 PE 资源、SPIR-V 接口和所选模式的运行结果判定兼容性，用版本和哈希追踪已验证样本。遇到资源或接口不匹配时说明原因并回退至普通 Vulkan。[NX registry][nx-registry]
- 导入前检查文件大小、PE 范围与偏移、资源编号、SPIR-V 结构和预期接口。验证模块要求的 Vulkan feature 实际在 device 创建时启用，包括所选变体的 FP16、storage image 格式及读写能力、timeline semaphore 等。另查 WSI、图像格式、队列和同步能力。在手头的 Adreno 真机上用 Vulkan validation 和基准图像做验证，记录 GPU 型号和驱动版本。若存在 FP32 变体，单独检验其手机性能预算。
- 源码许可证、依赖来源和用户 DLL/提取 shader 的使用与分发权限分别核对。建议交付包只含项目代码及合规的后端代码，DLL 与提取的商业模块停留在用户本地。发布前确认适用条款。已验证兼容的 DLL 构建、任何替换 shader 的来源及许可、Adaptive 所需时间控制的可用性均待确认。[NX 后端许可][nx-license]

- 桌面 lsfg-vk 重写版使用 Steam 专用分支和 `lsfg-vk.dll`，其源码许可也与 NX 内嵌版不同。实施以固定的 NX 内嵌版本为复用对象。[桌面安装文档][desktop-install]、[桌面版许可证][desktop-license]

### 首轮测试样本

- 本机 Steam 安装路径为 `D:\Program Files (x86)\Steam\steamapps\common\Lossless Scaling\Lossless.dll`。
- 文件版本和产品版本均为 `3.2.2.0`（应用版本 3.2.2）。文件大小为 7,521,280 字节，SHA-256 为 `626B196D799606CD4250B7B29E04228692AB70CF56A5D1BBB56D748C8219F0EB`。
- 已读取文件元数据并计算哈希。NX 资源映射、Adreno 上的计算结果，以及 ×2、×3 和 Adaptive 的兼容性均待验证。

## 实施顺序

1. **拆除最大不确定性。** 在 Adreno 真机上用上述 3.2.2 样本和 arm64 Android 小型 Vulkan 验证程序，仅复用资源解析和同 device 计算，确认一组双帧能产生正确图像。一起验证 1、2 个输出及若干分数相位，记录 DLL 版本/哈希、GPU/驱动、实际启用的 feature 和失败条件。任意相位暂不可证实时，×2 和具备证据的 ×3 可独立推进，Adaptive 保持实验状态。
2. **接入普通呈现和恢复。** 先经 presenter 原样显示单帧，验证有界缓冲、旋转、切后台、变更显示模式、swapchain 重建和安全回退，保留关闭功能时的普通 presenter 行为。加入可回放的帧序列与恢复测试。
3. **接入 ×2 和设置。** 先实现 30→60，再验证 60→120。用纹理/测试场景标记真实帧及生成帧，验证呈现顺序及故障后切回普通路径，然后接入 DLL 导入和配置。真实帧间隔异常时清历史，直至收集到新的一对有效帧。
4. **加入 ×3。** 同一适配层扩为两张输出，对 30→90 比较 OFF、×2、×3 的设备 GPU 开销、呈现间隔和队列深度。测试缺少 90 Hz 与省电模式压制高刷的情况。
5. **加入 Adaptive。** 通过合成时间序列单测分数相位、限队列、抖动、欠载、过期与重置。在真机对照 SurfaceFlinger/Perfetto 呈现时间、应用原始/生成/丢弃帧统计和画面质量。明确可接受的延迟、抖动和热稳态指标后才标记通过。
6. **集成验证与上游同步演练。** 使用 Adreno 真机覆盖 60/90/120/144 Hz 中实际可用的组合、低刷限速、初始化失败、坏 DLL、重复导入、读档、暂停、叠加 UI、旋转及重启。记录 p95/p99 呈现间隔、源帧率、额外输入延迟、GPU 时间及持续运行后的功耗及热降频现象。按仓库文档运行 C++ 单测与 `python test.py -g --graphics=software`，有渲染相关改动时补 frametests，并做非 Android 构建烟测。功能提交按导入、计算、呈现、设置和模式拆分，将借入代码和本地修补分开，演练一次从原版 `master` 更新后重放与回归。

## 已确认的设计决策

- 采用 NX 的 DLL 接入方式。用户提供 `Lossless.dll`，Android 将其作为 PE 资源文件读取，提取 SPIR-V 并在 PPSSPP 的 Vulkan device 上运行。
- Adaptive 以官方 AFG 的目标输出帧率和动态分数倍率为验收口径，由 Android 适配层负责实际呈现节奏。×2、×3 与 Adaptive 分别进行真机验收。分数时间位置通过验证前，Adaptive 保持实验状态，固定倍率可独立推进。
## 待验证事项

3.2.2 样本的资源兼容性、着色器分数时间控制、Adreno 的驱动表现，以及实际呈现间隔与延迟待真机验证。根据前两阶段的数据确定公开支持的 Adreno 型号、驱动版本与 ABI、目标 FPS 的选择方式、是否分离 HUD，以及发布阈值。

[upstream]: https://github.com/hrydgard/ppsspp/commit/22ceb12c0afa96a801a48feb4f9f69bcbb986d19
[presentation]: https://github.com/hrydgard/ppsspp/blob/22ceb12c0afa96a801a48feb4f9f69bcbb986d19/Common/GPU/Vulkan/VulkanPresentation.h
[activity]: https://github.com/hrydgard/ppsspp/blob/22ceb12c0afa96a801a48feb4f9f69bcbb986d19/android/src/org/ppsspp/ppsspp/PpssppActivity.java
[nx-bridge]: https://github.com/NaGaa95/ppsspp-nx/blob/36d14931f058dc0f194447a9f92d4f09ad12f2e9/Common/GPU/Vulkan/lsfg/lsfg_bridge.cpp
[nx-context]: https://github.com/NaGaa95/ppsspp-nx/blob/36d14931f058dc0f194447a9f92d4f09ad12f2e9/ext/lsfg-vk/lsfg-vk-backend/src/lsfgvk.cpp#L408
[nx-dll]: https://github.com/NaGaa95/ppsspp-nx/blob/36d14931f058dc0f194447a9f92d4f09ad12f2e9/ext/lsfg-vk/lsfg-vk-backend/src/extraction/dll_reader.cpp
[nx-registry]: https://github.com/NaGaa95/ppsspp-nx/blob/36d14931f058dc0f194447a9f92d4f09ad12f2e9/ext/lsfg-vk/lsfg-vk-backend/src/extraction/shader_registry.cpp
[nx-license]: https://github.com/NaGaa95/ppsspp-nx/blob/36d14931f058dc0f194447a9f92d4f09ad12f2e9/ext/lsfg-vk/LICENSE.md
[adaptive]: https://losslessscaling.com/adaptive-frame-generation/
[android-rate]: https://developer.android.com/media/optimize/performance/frame-rate
[android-pacing]: https://developer.android.com/games/sdk/frame-pacing
[desktop-install]: https://lsfg-vk.dev/docs/installation/
[desktop-license]: https://git.lsfg-vk.dev/lsfg-vk/plain/LICENSE.txt

## 2026-12-04 调用验收调整

先按 PPSSPP-NX 核对 DLL 引用、FP32 backend、参数和输入帧轮换。
调用验收覆盖资源校验、输入完整性、GPU 计算完成、生成输出数量及记录完整性。
静态偏差、变形和“果冻”感只记录为视觉诊断，不作为调用失败条件。
已有 v3 Adreno 750 报告满足调用标准；v4 按 NX 输入顺序调整，需设备复测。
游戏呈现与时序仍在后续阶段。详见 [调用验证记录](android-lsfg-diagnostics.md)。
