# Android LSFG backend

Imported unchanged from `NaGaa95/ppsspp-nx`, commit
`36d14931f058dc0f194447a9f92d4f09ad12f2e9`, `ext/lsfg-vk`.
See `LICENSE.md` (GPL-3.0-or-later). Local changes are separate commits.

Only the Android ARM64 compatibility probe uses this backend. It borrows a
device owned by the probe; it does not modify PPSSPP's rendering or PSP timing.
The NVK replacement shaders remain experimental on Adreno until device tests.
Commercial DLLs and extracted commercial shaders are never bundled.
