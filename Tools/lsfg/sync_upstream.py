# Copyright (c) 2012- PPSSPP Project.
# SPDX-License-Identifier: GPL-3.0-or-later
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 3.0 or later.
# This program is distributed without any warranty; see the GNU General
# Public License for details. See ext/lsfg-vk/LICENSE.md.
"""Preview or merge an official release on a new branch, preserving LSFG hooks."""

import argparse
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = "https://github.com/hrydgard/ppsspp.git"
# These detect missing integration, not GPU correctness; keep device acceptance separate.
HOOKS = {
	"CMakeLists.txt": ('option(PPSSPP_LSFG_GAME', 'add_subdirectory(ext/lsfg-vk)'),
	"ext/lsfg-vk/CMakeLists.txt": ('target_link_libraries(Common lsfg_backend)', 'lsfg_game_bridge.cpp'),
	"Common/GPU/Vulkan/VulkanGraphicsContext.cpp": ('SetPresentation(AndroidLSFG_CreatePresentation(',),
	"Common/GPU/Vulkan/VulkanContext.cpp": ('VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES', 'lsfgSwapchainCompatible_'),
	"Common/GPU/Vulkan/VulkanPresentation.h": ('BeginPresent()', 'EndPresent()', 'QueuePresent('),
	"Common/GPU/Vulkan/VulkanRenderManager.cpp": ('BeginPresent()', 'EndPresent()'),
	"Common/GPU/Vulkan/VulkanFrameData.cpp": ('presentation->AcquireNextImage(', 'presentation->QueuePresent('),
	"Core/HW/Display.cpp": ('DisplayGetActualFlipSequence()', 'lsfgFlipSequence'),
	"Core/Config.cpp": ('AndroidFrameGeneration', 'AndroidFrameGeneration120Hz'),
	"UI/NativeApp.cpp": ('AndroidLSFG_SetFrame(', 'DisplayGetActualFlipSequence()', 'AndroidLSFG_IsDLLValid()'),
	"UI/Settings/GraphicsPage.cpp": ('AndroidLSFG_SelectDLL()', 'AndroidLSFG_IsDLLValid()', 'bAndroidFrameGeneration120Hz'),
	"android/jni/app-android.cpp": ('lsfg_dll_status', 'getLSFGDisplayRate', 'AndroidLSFG_IsDLLValid()'),
	"android/src/org/ppsspp/ppsspp/PpssppActivity.java": ('lsfg_select_dll', 'lsfg_display_rate', 'getLSFGDisplayRate()', 'lsfgDLLModel.checkDLL()'),
	"android/src/org/ppsspp/ppsspp/LsfgTestActivity.java": ('Lossless.pending', 'validateDLL(', 'importError()'),
	"android/build.gradle.kts": ('project.hasProperty("lsfgGame")', '"-DPPSSPP_LSFG_GAME=$lsfgGame"', '"arm64-v8a"'),
	"android/AndroidManifest.xml": ('${lsfgEnabled}', '${lsfgProbeEnabled}'),
	"android/jni/lsfg_game.cpp": ('generated_frame_count = 1', 'AndroidLSFG_IsDLLValid()', 'return original(queue, present)', 'frame.targetRate == 60 || frame.targetRate == 120'),
	"android/jni/lsfg_game_bridge.cpp": ('lsfg_nx_present(', 'lsfg_nx_reset_history('),
	"ext/lsfg-vk/lsfg-vk-backend/src/extraction/dll_reader.cpp": ('validateShaderResources(', 'verified_shaders'),
}


def check_hooks(root=ROOT):
	missing = []
	for name, tokens in HOOKS.items():
		path = root / name
		text = path.read_text(encoding="utf-8") if path.is_file() else ""
		missing.extend(f"{name}: {token}" for token in tokens if token not in text)
	if missing:
		raise RuntimeError("LSFG integration check failed:\n" + "\n".join(missing))
	print(f"LSFG integration: {len(HOOKS)} files checked (source guards only).")


def git(*args):
	return subprocess.run(["git", *args], cwd=ROOT, check=True,
		stdout=subprocess.PIPE, text=True, encoding="utf-8").stdout.strip()


def sync(tag, merge=False):
	if not re.fullmatch(r"v[0-9]+(?:\.[0-9]+){1,2}", tag):
		raise ValueError("Use an official release tag such as v2.0 or v2.0.1")
	if git("status", "--porcelain"):
		raise RuntimeError("Commit or set aside working changes before syncing.")
	git("submodule", "update", "--init", "--recursive")
	check_hooks()
	# Avoid fetching submodule commits from unrelated historical tags.
	git("fetch", "--no-tags", "--no-recurse-submodules", UPSTREAM,
		f"refs/tags/{tag}:refs/tags/{tag}")
	print(f"Upstream {tag}: {git('rev-parse', tag + '^{}')}")
	if git("rev-list", f"HEAD..{tag}", "--count") == "0":
		print("This upstream release is already included.")
		return
	print(git("diff", "--stat", f"HEAD...{tag}"))
	if not merge:
		print("Preview only. Re-run with --merge to create a sync branch.")
		return
	git("switch", "-c", f"sync/upstream-{tag}")
	git("submodule", "update", "--init", "--recursive")
	# A conflict leaves the new branch and merge intact for manual resolution.
	git("merge", "--no-commit", "--no-ff", tag)
	git("submodule", "update", "--init", "--recursive")
	check_hooks()
	print("Merge prepared, not committed. Build, run LSFG tests and device acceptance, then commit.")


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument("tag", nargs="?")
	mode = parser.add_mutually_exclusive_group()
	mode.add_argument("--merge", action="store_true", help="Prepare the merge on a new branch")
	mode.add_argument("--check", action="store_true", help="Check current LSFG integration without Git changes")
	args = parser.parse_args()
	if not args.check and not args.tag:
		parser.error("Provide a release tag or --check")
	try:
		if args.check:
			check_hooks()
		else:
			sync(args.tag, args.merge)
	except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
		if isinstance(error, subprocess.CalledProcessError) and error.stdout:
			print(error.stdout, file=sys.stderr)
		print(error, file=sys.stderr)
		return 1
	return 0


if __name__ == "__main__":
	sys.exit(main())
