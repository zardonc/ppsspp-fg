# ARM64 LSFG 调用验证 APK

本版按 PPSSPP-NX 的调用方式验证 DLL 引用、后端初始化、双帧输入和生成输出。
生成画面的边缘偏差、变形和“果冻”感作为视觉诊断保存，不再作为调用失败条件。
调用通过要求资源有效、输入完整、GPU 计算完成、请求的输出可回读，且运行记录完整。

## 对照 PPSSPP-NX

对照源码固定为 `NaGaa95/ppsspp-nx` 的
`36d14931f058dc0f194447a9f92d4f09ad12f2e9`，避免混用不同版本：

- `Common/GPU/Vulkan/SwitchLSFG.cpp` 将 DLL 路径、flow scale 和 performance 参数交给 bridge。
- `Common/GPU/Vulkan/lsfg/lsfg_bridge.cpp` 借用 Vulkan device，创建 FP32 `Instance`，
  调用 `openLocalContext(width, height, false, 1 / flowScale, performance, 1)`。
- `Core/Config.h`、`Core/Config.cpp`：Switch 2 默认 flow scale 0.5，Switch 默认 0.25，
  performance 默认 true。探针沿用 0.5 / inverse 2 / performance true / FP32。
  v3 日志将 inverse 2 标为 flow scale，v4 已纠正这个名称。
- bridge 首帧只填充 slot 1，不调用 `recordFrame`；后续当前帧交替填充 slot 0、1。
  v4 按此顺序上传，保留三次历史计算后再读取目标帧对。
  v3 每次重写两个输入，但最终帧对与 backend 奇偶相位一致，未证实存在错帧。
- `ext/lsfg-vk` 的资源 ID、描述符、计算 pass 和常量保持该固定版本的实现。
  本地已有差异为 DLL/SPIR-V 校验、32 位对齐复制和 Android 外部句柄接口适配。
  本版没有修改这些 backend 文件。NVK 的 mipmap / Beta1 替代 shader 也沿用 NX。
- NX bridge 请求一张生成帧（×2）；探针的 ×3 通过相同 backend 的 output count 请求两张。
  常量时间为 `(outputIndex + 1) / (outputCount + 1)`。×3 是探针扩展。

## 安装和回传

1. 安装 `ppsspp-arm64-lsfg-call.apk`。包名 `org.ppsspp.ppsspp.fgtest`，
   版本 `arm64-lsfg-call-4`、versionCode 103，使用相同测试签名，可覆盖 v3 / 102。
   需要 Android 11+、arm64-v8a、Adreno、Vulkan 1.2。
   adb 安装使用 `adb install -r -d ppsspp-arm64-lsfg-call.apk`，检查安装及包版本。
2. 打开 **PPSSPP Frame Gen Test**。已导入的有效 DLL 应保留；否则选择自行取得的
   `Lossless.dll`。首轮接受已验证的 3.2.2 FP32 shader 集合。
3. 点 **Run diagnostics (×2 and ×3, twice each)**，按 ×2、×3、×2、×3 串行运行。
   每次创建新的 device/context。保持前台，暂不旋转。
4. 每次应显示 `PASS: LSFG invocation`，静态像素和运动输出差异标记为 `INFO`。
   通过后点 **Export report and images**，回传 ZIP。
   若闪退或卡住，重新打开后先导出已有记录，再重跑；请说明发生的情况。
5. 新测试会替换上一轮私有结果，先导出再重跑。单独 ×2／×3 按钮各运行一次。

## ZIP 与验收

- 根 `report.txt`：版本、设备、驱动、DLL SHA-256、计划与返回次数。
- 每次的 `native-report.txt`：落盘的 `[LSFG-call]` 阶段、输入 slot、参数、计算和回读状态。
- `source-*.rgba/png`：CPU 输入；`identity-source-*`、`motion-source-*`：GPU 输入回读。
  输入必须逐字节一致，包含 Alpha。
- `identity-*.rgba/png`、`motion-*.rgba/png`：全部生成输出，×2 各一张、×3 各两张。
- `.csv`：静态输出和输入回读的像素差异。8/255 仅作为描述性统计分界，不是通过阈值。
  两张运动输出是否不同也只作诊断，不能证明视觉质量或精确呈现相位。

Vulkan 错误、超时、损坏的输入及缺失输出仍失败。原始 RGBA 保留，PNG 用于查看。
每次 fence 等待上限 10 秒；驱动挂死在 `vkDeviceWaitIdle` 时可能需要强制停止。
ZIP 不含 DLL 或提取的商业 shader。阶段记录不等于 Vulkan validation layer 日志。

```powershell
python Tools/lsfg/check_report.py ppsspp-lsfg-diagnostic.zip
python Tools/lsfg/test_check_report.py
```

离线工具检查完整性并重算原始像素，失败返回 1，通过返回 0。
仅对 v3 已知的整行 `FAILED: image checks; all available outputs collected` 重新分类；
仍会独立检查输入和输出，并保留其他错误。它不执行 GPU shader。

## 已有设备证据

2026-12-04 回传的 v3 / 102 报告来自 Xiaomi 24117RK2CC、Android 15、Adreno 750。
四次计划运行均返回并完成计算，输出齐全，16 张 GPU 输入回读逐字节一致。
同倍率重复运行的原始结果一致。按调用标准重放返回 0；边缘偏差保留为诊断证据。
这证明 v3 的资源加载和设备计算路径执行成功，不证明 v4 的新输入顺序已在设备验证。

## 重建与风险

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgProbe `
  -PANDROID_VERSION_CODE=103 -PANDROID_VERSION_NAME=arm64-lsfg-call-4 --max-workers=6
```

设置 JDK 21、Android SDK 和 Python。输出仍为
`android/build/outputs/apk/normal/optimized/android-normal-optimized.apk`。
独立测试入口使用同步计算和 GPU 回读；其耗时不能代表游戏插帧性能。
本版更改测试输入上传的 slot 顺序，需手动确认 GPU 同步及上下文重建没有回归。
游戏内帧生成、呈现节奏、Adaptive 和 FP16 尚未实现或验收。

## 本版验证记录

- v4 ARM64 APK 编译成功；版本 103 / arm64-lsfg-call-4、最低 API 30、独立包名已核对。
  包内包含更新后的 native 调用标记；v2 签名与 v3 相同，所有 ELF LOAD 段至少 16 KiB 对齐。
  ZIP CRC、zipalign 和 ABI 检查通过，未包含 DLL 或商业 SPIR-V 文件。
- 已按 TDD 观察到静态伪影、旧视觉失败标签和重复输出像素被误判为调用失败，再完成调整。
  自检同时保留输入 Alpha 损坏、缺失输出、错误输出数量、native 异常和运行中断的失败检查。
- 原 v3 ZIP 直接重放退出码为 0；45 个商业 shader 描述符布局检查没有不匹配。
- Windows x64 UnitTest all：114 项通过；DLL 提取公开接口自检通过。
- pspautotests 按 `python test.py -g --graphics=software` 运行，主套件 509 通过、1 失败，
  失败仍为此前的 `gpu/textures/size`。本版未改变 Windows 模拟器渲染实现。
- 无本地 adb 设备，v4 安装与 GPU 执行需要手动复测；未运行 frametests 或画质对照实验。
