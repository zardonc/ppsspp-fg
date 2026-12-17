# Updating this Android LSFG fork

The current baseline is the official `hrydgard/ppsspp` tag `v2.0.1`, commit
`267700baf996270cbc17dc8df31d6f817f6a25b2`. The fork's delivery branch is
`main`. Keep upstream history by merging
release tags; do not replace the fork's tree with an upstream archive.

## Prepare an update

Python 3 and Git are required. Start from a clean checkout of the current fork.

```powershell
python Tools/lsfg/sync_upstream.py v2.0.1
python Tools/lsfg/sync_upstream.py v2.0.1 --merge
```

Replace `v2.0.1` with the released upstream tag you want. The first command
fetches only that official tag and shows the change size. It updates submodules,
but does not merge or switch branches. The second creates `sync/upstream-v2.0.1`,
updates submodules, and prepares an uncommitted merge. Existing tags are never
force-replaced. Conflicts and failed checks return a nonzero exit code and leave
the branch and merge available for inspection. Resolve conflicts, then run
`git submodule update --init --recursive` again.

Neither command commits, pushes, creates a PR, nor publishes a Release. After
validation, commit the merge and any adaptations on the sync branch. Publishing
requires explicit push approval under this repository's agent instructions.

## Check the LSFG integration

```powershell
python Tools/lsfg/sync_upstream.py --check
python Tools/lsfg/test_sync_upstream.py
python Tools/lsfg/test_check_report.py
python Tools/lsfg/test_menu_state.py --java-home "C:/path/to/jdk-21"
```

The source guards check the presenter installation, frame metadata and
acquire/present calls, timeline semaphores and swapchain usage, menu/DLL
validation, JNI/display-rate commands, and Android build wiring. Removed or
renamed hooks stop the update for review. Legitimate upstream refactors may
require adapting both the integration and its guards. The tests cover dirty
trees, invalid tags, previews, branch creation, already merged tags and conflicts.

These checks detect missing source integration; they do not prove Vulkan
synchronization, interpolation quality or physical display timing.

The `Android LSFG compatibility` GitHub Actions workflow runs these checks and
builds default, game and probe APKs for relevant pushes to `main`, `master` or
`sync/**`, fork release tags (`v*.*-lsfg`), and pull requests to `main` or
`master`. It can also be run manually. Its artifacts use the development
signing key; publication still uses the existing release key.

## Fork CI and publication scope

The shared build and AppImage workflows also run on `main`. Compile, test and
artifact upload steps remain enabled. Inherited Release upload steps in
`build.yml`, `appimage.yml` and `tarball.yml` run only in `hrydgard/ppsspp`;
they cannot add unrelated desktop assets or overwrite this fork's release notes.
Source tarballs remain available as Actions artifacts. All workflows use
`contents: read` by default.

The Docker registry publishing job is also restricted to `hrydgard/ppsspp`.
Its `packages: write` permission is limited to that job, which is skipped in
this fork. The manual Android workflow uses JDK 21 and the repository's Gradle
wrapper, without the removed `androidGitVersion` plugin task.

Apple builds use the standard `macos-26-intel` runner. The `macos-latest`
ARM64 pool cancelled jobs before checkout after repeated capacity failures.
The Intel host still cross-compiles the iOS and tvOS ARM64 targets; Android
and Linux ARM64 build and test coverage remains enabled. Apple jobs skip
ccache installation, and iOS installs only the packaging tools it uses
(`ldid` and `dpkg`), with dependency installation limited to 45 minutes.
The required packaging dependencies also compile from source on Intel macOS;
the former 20-minute limit interrupted their installation before iOS compilation.
Homebrew no longer supplies new Intel bottles, so installing unused Pillow
would build its large dependency tree from source.

To validate a published source tag with the current CI configuration, run
`gh workflow run build.yml --ref main -f sourceRef=v2.0.1-lsfg`.
Every build and test job checks out that source reference. With no input,
the workflow checks out the triggering commit as usual.

Publish this fork's signed Android APK, checksum and build metadata separately
after validation, using an LSFG tag on `main` and the existing external signing
key. Push and Release publication need the user's authorization. These jobs
never push code or publish assets to the upstream repository.

## Build and accept the update

Use JDK 21, SDK 37 and the NDK version declared in `android/build.gradle.kts`.
Build both configurations, then the diagnostic configuration if needed:

```powershell
./gradlew.bat :android:assembleNormalOptimized -PlsfgGame
./gradlew.bat :android:assembleNormalOptimized
./gradlew.bat :android:assembleNormalOptimized -PlsfgProbe
```

LSFG is opt-in and ARM64-only. A default build must keep the importer and
diagnostic launcher disabled. A game build enables the importer, disables the
diagnostic launcher, and compiles `liblsfg_probe.so` for DLL validation.
Do not distribute the optimized development APK as a signed Release.

For publication, build `:android:assembleNormalRelease -PlsfgGame`, supply the
existing external `RELEASE_STORE_*` and `RELEASE_KEY_*` Gradle properties, and set
`ANDROID_VERSION_NAME` and an increasing `ANDROID_VERSION_CODE`. Passwords can
be supplied with `ORG_GRADLE_PROJECT_RELEASE_STORE_PASSWORD` and
`ORG_GRADLE_PROJECT_RELEASE_KEY_PASSWORD` environment variables. Keep the
package `org.ppsspp.ppsspp.fgtest` and existing release certificate so users can
upgrade in place. Verify signature, non-debuggable manifest, ARM64 ABI, 16 KiB
alignment, importer/launcher state, and absence of commercial DLL/shader assets.

Build and run the native C++ tests and `python test.py -g --graphics=software`
as described in [building](building.md). For rendering changes, also run
[frametests](frametest.md); document baseline failures instead of changing
expected results to hide them.

On an Adreno Android device, follow [fixed x2 acceptance](android-lsfg-120hz.md):
verify disabled mode; valid, missing and rejected DLLs; stable 30→60 and 60→120;
pause/resume, rotation, background recovery, display changes and savestate load.
Check actual refresh rate and generated images. Install with `adb install -r -d`
and confirm the installed version. A source guard or successful APK build does
not replace this device acceptance.
