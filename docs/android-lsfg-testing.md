# ARMv8 Android LSFG 首轮测试

本轮交付是规划第 1 阶段的兼容性测试 APK。它包含 PPSSPP 和独立的
`PPSSPP Frame Gen Test` 入口，测试用户 DLL 的资源提取和同设备 Vulkan 计算。
当前使用 v4 调用验证包，详见 [调用验证与 NX 对照](android-lsfg-diagnostics.md)。
已有 v3 Adreno 750 报告通过调用验收；v4 输入顺序仍需设备复测。
游戏内插帧、实际呈现节奏和 Adaptive 尚未验收。

## 手动测试

1. 安装 `ppsspp-arm64-lsfg-call.apk`。包名为 `org.ppsspp.ppsspp.fgtest`，
   可与正式 PPSSPP 并存。需要 Android 11+、arm64-v8a；计算要求 Adreno 和 Vulkan 1.2。
2. 打开桌面上的 **PPSSPP Frame Gen Test**。
3. 用 **Select Lossless.dll** 选择自行取得的 DLL。首版仅接受规划中 3.2.2 样本的
   已验证 FP32 shader 指纹；相同 shader 集合可以出现在其他 DLL 构建中。
   不必把 DLL 放到特定目录；文档选择器会将文件复制到应用私有存储。
   大小上限为 32 MiB，校验失败保留此前有效文件。
4. 分别运行 **Run ×2 test** 和 **Run ×3 test**。每次运行先做同图像双帧检查，
   再计算横向移动方块的双帧。每个 context 先填充三帧历史，再读取目标双帧的结果。
   ×3 请求两个输出，不能把它当作游戏 90 FPS 验收。
5. 每次测试后立即 **Export report and images**，保存不同 ZIP，避免下一次运行覆盖结果。
   ZIP 包含设备、驱动、DLL SHA-256、计算结果和 PNG。请提供 ZIP，并说明是否闪退、
   卡住、旋转后异常或返回桌面后不能继续。

`source-0.png`、`source-1.png` 是输入；`identity-*.png` 应与第一张输入接近，
`motion-*.png` 用于检查运动插值。静态 RGB 和 Alpha 差异只作为视觉
诊断，8/255 用于统计，不影响调用判定。输入完整性、GPU 完成和输出数量才是调用条件；
视觉质量、分数相位和实际时序属于后续验收。

测试进程独立于模拟器进程。导出的 ZIP 不含 DLL 或提取后的商业着色器。
测试未安装 Vulkan validation layer，驱动故障可能导致测试进程退出或等待不结束。

## 重建

使用仓库声明的 JDK 21、SDK 37、NDK `29.0.14206865`，设置 `JAVA_HOME`、
`ANDROID_HOME`，并将 Python 3 放到 PATH。运行：

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgProbe `
  -PANDROID_VERSION_CODE=103 -PANDROID_VERSION_NAME=arm64-lsfg-call-4
```

输出：`android/build/outputs/apk/normal/optimized/android-normal-optimized.apk`。
`optimized` 使用仓库测试签名。`-PlsfgProbe` 限定 ABI 为 arm64-v8a，设置独立包名，
并启用 `PPSSPP_LSFG_PROBE`。常规构建默认不编译后端、不显示测试入口。

## 初版验证记录（版本 101）

- 基线为上游 `22ceb12c0afa96a801a48feb4f9f69bcbb986d19`，保留原规划提交。
- DLL 3.2.2 的 SHA-256 与规划一致，300 个资源可提取，FP32 registry 结构匹配。
  离线 SPIR-V 检查通过，不能替代 Adreno 执行结果。导入额外核对每个所需 shader
  的 SHA-256，阻止只有合法头部、缺失函数或接口变化的文件替换旧 DLL。
  已对照 registry 检查 45 个 shader 的描述符 binding 和 set，未发现布局不匹配。
- DLL 提取公开接口的自检覆盖单 RCDATA 合法 PE、越界资源、截断文件、无效偏移、
  缺少 shader 和零长度指令；先观察到原解析器失败，再完成修补。
- ARM64 APK 已编译；C++ 全套 114 项通过。
- `python test.py -g --graphics=software` 有一项 `gpu/textures/size` 超时，复跑也超时。
  Windows headless 没有编译 Android LSFG；该超时未在本轮修改渲染代码来规避。
- Android lint 的新页面 API 问题已修复。上游 `PpssppActivity.java` 的三处
  `GestureBackNavigation` 错误仍存在。
- 暂无设备，未做安装、GPU 运算、画面或生命周期真机测试。未运行 frametests；
  本轮没有改变模拟器渲染／呈现逻辑或序列化状态。

## 提交后审查

规范轴未发现硬性规范问题；额外发现三项运行／规划风险。规划轴发现四项风险。
重复项包括首次源图像布局、帧历史未初始化和导入校验不足；另有关闭／重开测试页
可能并发访问私有文件的问题。已补首次 `UNDEFINED → GENERAL`、三帧历史填充、
已验证 shader 指纹限制，以及进程级单一执行队列和状态。审查后的修补仍需真机验证。
