# Android LSFG 120 Hz 游戏测试

本版使用固定 ×2，先跳过游戏 ×3。参考 PPSSPP-NX
`36d14931f058dc0f194447a9f92d4f09ad12f2e9` 的
`Common/GPU/Vulkan/lsfg/lsfg_bridge.cpp`：借用 Vulkan device，FP32、
flow scale 0.5、performance=true，`openLocalContext` 请求一张生成帧。
保留首帧填充 slot 1、后续 slot 0/1 轮换、先中间帧再当前原始帧的顺序。

NX 的 `Common/GPU/Vulkan/SwitchLSFG.cpp` 中，
`SwitchLSFG_DoublesSourceRate` 将高帧率源与 120 Hz 显示能力关联。
Android 继续采用现有真实 flip 序号和 vblank 元数据，避免把菜单重绘当成游戏帧。
120 Hz 模式要求八个连续单 vblank 间隔；60 Hz 模式要求八个双 vblank 间隔。
暂停、快进、读档、跳帧、倍率目标或显示变化沿用历史清空和原始帧回退。

## 安装与测试

APK：`target/delivery/ppsspp-arm64-lsfg-game-120hz.apk`，版本码 108，
版本名 `arm64-lsfg-120hz-1`，包名 `org.ppsspp.ppsspp.fgtest`。
使用原测试签名，可覆盖旧测试包并保留私有 DLL。

需要 Android 11+、ARM64、Adreno、Vulkan 1.2、SDR 单屏，以及系统允许的
120 Hz 显示模式。仅接受此前验证的 3.2.2 FP32 shader 集合，APK 不含 DLL。

1. 安装新 APK；adb 使用 `adb install -r -d`，并核对安装输出和 versionName。
2. 系统允许该应用高刷，关闭会限制刷新率的省电设置。
3. 在 **Frame Gen Test** 导入 DLL，图形后端选择 **Vulkan**。
4. 开启 **Enable LSFG** 和 **LSFG 120 Hz (60 FPS games)**。
   修改开关通过现有 Android 命令队列更新显示请求，无需重启游戏。
5. 运行稳定 60 FPS 游戏至少 20 秒，确认 `generated` 持续增加。
6. 从 **Frame Gen Test → Export game test log** 导出 ZIP。
   同时说明游戏、系统刷新率设置、是否观察到卡顿或闪退。
7. 测试旋转、切后台恢复、暂停和读档；再关闭 120 Hz 选项测试已验证的
   30 FPS→60 Hz 路径。

无需再选择旧的 **Framerate mode = Default**。LSFG 开启时主动使用
Window 的同分辨率显示模式请求及 `Surface.setFrameRate`，请求 60 或 120 Hz。
Android 11 使用双参数接口，Android 12+ 使用 `CHANGE_FRAME_RATE_ALWAYS`。
这些都是系统请求；系统仍可能拒绝。实际报告偏离目标超过 1 Hz 时回退原始帧，
不通过重复图片冒充 120 Hz 帧生成。仅支持 144 Hz 而不提供 120 Hz 模式的设备
尚不在本版验收范围内。

旧 `AndroidFrameGenerationMultiplier` 不再参与游戏设置；新 120 Hz 选项默认开启。
30 FPS 游戏需手动关闭该选项。独立计算诊断保留 ×3，便于复用已有报告边界。

## 日志口径与限制

`mode` / `gate` 包含 `x2 target=120 refresh=120.0`，`gate` 还记录
真实帧序号、vblank 差、连续间隔数、初始化及 runtime 状态。
`initialized` 后 `present` 的 `sources`、`generated` 应随游戏运行增长。
`unsupported-refresh-rate` 表示实际刷新率未满足请求；
`source-not-stable-60fps` 表示源帧尚未形成连续 60 FPS 帧对。

计数证明生成及呈现调用返回成功，不能单独证明物理屏幕达到 120 次显示每秒。
实际呈现间隔、输入延迟、热降频及驱动生命周期需要真机验证。
继续保留最长边 960 像素的计算上限，原始帧为完整分辨率；插帧伪影作为视觉反馈。
本版不改 PSP 时钟、音频、序列化状态或 shader cache key。

## 构建

设置仓库已有 JDK 21、Android SDK 37、NDK `29.0.14206865` 与 Python 后：

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgGame `
  -PANDROID_VERSION_CODE=108 -PANDROID_VERSION_NAME=arm64-lsfg-120hz-1 --max-workers=6
```

输出 `android/build/outputs/apk/normal/optimized/android-normal-optimized.apk`。
默认构建没有游戏 LSFG 功能。验证结果及准确源码提交见交付目录的
`game-120hz-build-info.json`。
