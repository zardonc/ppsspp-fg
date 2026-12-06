# Android LSFG 固定 ×2 帧生成

当前分支是支持帧生成的 PPSSPP 安卓 fork。修改由本 fork 独立维护，与
Henrik Rydgård 和上游 PPSSPP 作者无关，不代表上游支持或认可。

参考 PPSSPP-NX `36d14931f058dc0f194447a9f92d4f09ad12f2e9` 的
Vulkan LSFG 集成：借用游戏 Vulkan device，FP32、flow scale 0.5、
performance=true，每对源帧生成一张中间帧。游戏路径使用固定 ×2。

## 使用

需要 Android 11+、ARM64、Adreno、Vulkan 1.2、SDR 单屏，以及系统允许的
60 或 120 Hz 显示模式。只接受此前验证的 Lossless Scaling 3.2.2 FP32
shader 集合；APK 不包含 DLL 或提取的商用 shader。

1. 在 **Settings → Graphics** 选择 **Vulkan**。
2. 点击 **Select Lossless.dll...**，通过系统文件选择器导入自己的 DLL。
   导入在后台执行，限制 32 MiB，验证成功后原子替换；失败保留旧 DLL。
3. 校验通过后菜单项显示 **Selected**。未选择、正在校验或校验失败时，
   **Enable LSFG** 与 **LSFG 120 Hz** 置灰，游戏插帧和高刷请求也被阻止。
   失败保留旧 DLL，但必须重新选择有效 DLL 才能恢复启用；错误显示在状态中，
   不增加提示弹窗。返回 PPSSPP 后可开启 **Enable LSFG**。
4. 稳定 60 FPS 游戏开启 **LSFG 120 Hz (60 FPS games)**，目标为 120 Hz；
   30 FPS 游戏关闭该选项，目标为 60 Hz。关闭跳帧和重复帧。
5. 系统允许应用高刷，并关闭会限制刷新率的省电设置。

120 Hz 模式要求连续单 vblank 间隔；30 FPS 源不满足此条件，会回退原始帧，
不会自动变成 120 FPS。60 Hz 模式要求连续双 vblank 间隔。
暂停、快进、读档、跳帧、源帧中断和显示变化会清空插帧历史并回退原始帧。

LSFG 开启时通过 Window 显示模式和 Surface.setFrameRate 请求匹配刷新率。
系统仍可能拒绝请求；实际报告偏离目标超过 1 Hz 时回退原始帧。
仅提供 144 Hz 而没有 120 Hz 模式的设备尚未验收。

## 界面与验证限制

游戏版移除 LSFG 状态计数、逐帧调试日志及独立诊断启动入口；保留文件导入
状态和必要错误提示。旧版 Frame Gen Test 的游戏日志导出步骤不再适用。
独立计算诊断仍可通过开发构建选项 `-PlsfgProbe` 使用。

此前版本码 108 的真机报告记录了 Adreno 750、Android 14、120 Hz 下
4200 个源帧和 4196 个生成帧，生成与呈现调用返回成功。该报告属于菜单调整
之前的构建，不能代替当前版本的真机验证，也不能证明物理屏幕呈现间隔。
输入延迟、热降频、导入后的恢复和驱动生命周期仍需真机验证。
计算最长边保留 960 像素上限，原始帧为完整分辨率；插帧可能产生视觉伪影。
本次菜单与调试信息调整不改变 PSP 时钟、音频、序列化状态或 shader cache key。

## 构建

设置 JDK 21、Android SDK 37、NDK `29.0.14206865` 与 Python 后：

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgGame -PANDROID_VERSION_CODE=110 -PANDROID_VERSION_NAME=arm64-lsfg-selected-1
```

输出 `android/build/outputs/apk/normal/optimized/android-normal-optimized.apk`。
默认构建没有游戏 LSFG 功能。安装时使用 `adb install -r -d`，检查安装输出
及设备上的 versionName，避免把旧 APK 当作新版本验证。
