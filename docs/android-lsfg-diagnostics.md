# ARM64 LSFG 诊断 APK

本版用于补齐 2026-12-03 真机报告的缺失证据，不宣称修复 GPU 边缘偏差。
原报告来自 Xiaomi `24117RK2CC`、Android 15、Adreno 750；第一张静态输出
最大 RGB 误差为 17/255。离线逐像素重放确认 39 个像素不同，4 个超过 8/255，
均在底行左侧。此前测试在该失败处提前返回，未导出第二张静态输出及运动输出。

## 安装和回传

1. 安装 `ppsspp-arm64-lsfg-diagnostic.apk`。它使用原测试包的包名和签名，
   版本为 `arm64-lsfg-diag-3`、versionCode 102，可覆盖测试版 101。
   若用 adb，执行 `adb install -r -d ppsspp-arm64-lsfg-diagnostic.apk`，
   检查安装成功及设备包版本后再测试。
2. 打开 **PPSSPP Frame Gen Test**。已导入的有效 DLL 应保留；否则重新选择
   自行取得的 `Lossless.dll`。DLL 校验及 3.2.2 FP32 指纹限制保持原样。
3. 点 **Run diagnostics (×2 and ×3, twice each)**。程序按 ×2、×3、×2、×3
   顺序串行运行，每次创建新的 Vulkan device/context。保持应用在前台，暂不旋转。
4. 完成后点 **Export report and images**，保存并回传 `ppsspp-lsfg-diagnostic.zip`。
   若闪退，重新打开测试入口后直接导出，不要先重跑。若卡住，强制停止应用，
   再打开并导出。请说明闪退、卡住或旋转等额外情况。
5. 每次新测试会替换上一轮私有测试结果；先导出，再重跑。单独的 ×2／×3 按钮
   仍可用，但各只运行一次。

## ZIP 中的证据

- 根 `report.txt`：APK 版本、时间、设备与系统构建信息、DLL SHA-256、计划与返回次数。
- `x2-run1`、`x3-run1`、`x2-run2`、`x3-run2`：每次运行的独立结果。
- 每次的 `native-report.txt`：及时刷新到文件的 `[DEBUG-lsfg-diag]` 阶段记录，
  GPU、驱动、特性、队列、参数及检查结果。即使 native 调用没有返回，也能保留
  已落盘的阶段；它不是 Vulkan validation layer 日志。
- `source-*.rgba/png`：CPU 生成的原始输入。
- `identity-source-*.rgba/png`、`motion-source-*.rgba/png`：计算后从 GPU 回读的输入。
  输入回读须逐字节一致；源图像的 Alpha 差异也记录为失败。
- `identity-*.rgba/png`、`motion-*.rgba/png`：全部生成输出。×2 各一张，×3 各两张。
- 静态输出和输入回读的 `.csv`：所有不同像素的坐标、预期与实际 RGBA、RGB 最大误差。
  报告同时给出变化数量、超阈值数量、内部超阈值数量、最大误差坐标及 Alpha 差异。

静态输出仍采用 RGB 最大误差 8/255，不排除边缘、不放宽阈值。画面检查失败会
继续收集其余输出；Vulkan 异常或超时则停止该次及后续运行，保留已有文件。
回读使用 10 秒 fence 等待；若驱动挂死在 `vkDeviceWaitIdle`，仍可能需要强制停止。
原始 RGBA 始终保留，避免 PNG 转换改变 Alpha 或丢失崩溃前的结果。
ZIP 不包含 DLL、商业 shader、游戏内容或设备序列号。

## 离线重放

```powershell
python Tools/lsfg/check_report.py ppsspp-lsfg-diagnostic.zip
python Tools/lsfg/test_check_report.py
```

检查器独立重算原始 RGBA 的 RGB 误差，并检查源图像完整性、输出数量、×3 运动
输出是否不同，以及计划的运行是否都返回。失败或证据不完整时返回 1。它不执行
GPU shader，也不能用旧 PNG 报告证明新的 GPU 计算路径已复现或修复。

## 重建

设置 JDK 21、Android SDK 和 Python 后运行：

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgProbe `
  -PANDROID_VERSION_CODE=102 -PANDROID_VERSION_NAME=arm64-lsfg-diag-3 --max-workers=6
```

本轮只改变独立诊断入口和报告工具；模拟器的游戏呈现、shader、采样器、帧历史
算法及序列化状态不变。新增 GPU 回读和文件写入会影响耗时，因此本 APK 不用于
性能或呈现节奏验收。

按 `diagnosing-bugs`，当前仍在建立真实设备反馈闭环：本机 `adb devices` 无设备。
已验证附件误差的离线重放，尚未完成同设备重复复现、最小化、根因实验或修复验收。
诊断记录作为本版交付的一部分保留；根因确认后再清理或收敛。

## 本版构建验证

- Android ARM64 APK 编译成功；v2 签名通过，签名证书与旧测试 APK 相同。
  包名、版本码 102、最低 API 30 已核对；所有库为 AArch64，ELF LOAD 段对齐至少
  16 KiB；APK 不含 DLL 或 SPIR-V 资源。
- 离线检查器自检通过，包括阈值边界、源 Alpha 差异、缺失输出、缺失整次运行及
  中断报告。原附件转换为原始 RGBA 后重放仍返回失败：最大 17/255、变化 39、超阈值 4。
- Windows x64 单元测试全套 114 项通过；DLL 提取公开接口自检通过。
- `python test.py -g --graphics=software` 仍有 `gpu/textures/size` 一项失败，主套件
  509 通过、1 失败。两种 adhoc 模式分别 14/14 通过。该 Windows headless 构建
  不编译 Android 诊断入口，本轮没有修改模拟器源码来规避该既有失败。
- Android lint 仍有未修改的 `PpssppActivity.java` 三处 `GestureBackNavigation`
  错误；诊断页没有新增 lint 错误。
- 未连接设备；新 APK 的安装、GPU 回读、完整导出及闪退后的恢复须手动验收。
  未运行 frametests；GPU 根因尚未确认。
