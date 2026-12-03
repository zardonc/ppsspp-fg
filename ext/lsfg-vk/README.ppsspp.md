# Android LSFG backend

Imported unchanged from `NaGaa95/ppsspp-nx`, commit
`36d14931f058dc0f194447a9f92d4f09ad12f2e9`, `ext/lsfg-vk`.
See `LICENSE.md` (GPL-3.0-or-later). Local changes are separate commits.

Only the Android ARM64 compatibility probe uses this backend. It borrows a
device owned by the probe; it does not modify PPSSPP's rendering or PSP timing.
The NVK replacement shaders remain experimental on Adreno until device tests.
Commercial DLLs and extracted commercial shaders are never bundled.

The first probe accepts only the offline-validated 3.2.2 FP32 shader bytes.
`verified_shaders.hpp` contains SHA-256 fingerprints, not commercial shader
code. Expand compatibility after adding runtime SPIR-V validation/interface
reflection and verifying the new shader set. FP16 is not accepted yet.
