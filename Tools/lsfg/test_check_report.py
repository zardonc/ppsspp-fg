# Copyright (c) 2012- PPSSPP Project.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 3.0 or later versions.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
"""Self-check the offline report verifier; this does not execute GPU shaders."""

import contextlib
import io

from check_report import check, compare


assert compare(bytes([32, 64, 159, 255]), bytes([29, 57, 142, 255])) == (17, 1, 1)
assert compare(bytes([32, 64, 159, 255]), bytes([32, 64, 151, 0])) == (8, 1, 0)
try:
	compare(b"", b"")
	raise AssertionError("Empty images accepted")
except ValueError:
	pass

source = bytes([32, 64, 159, 255]) * (512 * 256)
files = {"native-report.txt": b"generated outputs: 2\nCompute completed.\nPASS: image checks\n"}
for name in ("source-0", "source-1", "identity-0", "identity-1", "motion-0", "motion-1",
		"identity-source-0", "identity-source-1", "motion-source-0", "motion-source-1"):
	files[name + ".rgba"] = source
files["motion-1.rgba"] = bytes([33]) + source[1:]
with contextlib.redirect_stdout(io.StringIO()):
	assert check(files) == 0
	files["identity-0.rgba"] = bytes([29, 57, 142, 255]) + source[4:]
	assert check(files) == 0, "Generated image artifacts must not fail a completed invocation"
	files["identity-0.rgba"] = source
	files["identity-source-0.rgba"] = source[:3] + bytes([0]) + source[4:]
	assert check(files) == 1
	files["identity-source-0.rgba"] = source
	del files["identity-1.rgba"]
	assert check(files) == 1
	files["identity-1.rgba"] = source
	files["report.txt"] = b"Planned runs: 4\nReturned runs: 1\n"
	assert check(files) == 1
	files["report.txt"] = b"Planned runs: 4\nReturned runs: 4\n"
	assert check(files) == 1
	del files["report.txt"]
	files["native-report.txt"] = b"generated outputs: 2\nCompute completed.\nFAILED: image checks; all available outputs collected\n"
	files["identity-0.rgba"] = bytes([29, 57, 142, 222]) + source[4:]
	files["report.txt"] = files["native-report.txt"]
	assert check(files) == 0, "Legacy visual failure must be reclassified when call evidence is complete"
	del files["report.txt"]
	files["motion-1.rgba"] = files["motion-0.rgba"]
	assert check(files) == 0, "Repeated generated pixels are visual diagnostics, not an invocation error"
	files["identity-source-0.rgba"] = source[:3] + bytes([0]) + source[4:]
	assert check(files) == 1, "Legacy labels must not conceal corrupted uploads"
	files["identity-source-0.rgba"] = source
	files["native-report.txt"] += b"FAILED: Create device: VkResult -4\n"
	assert check(files) == 1, "Native errors must fail even with completed image files"
	files["native-report.txt"] = b"generated outputs: 2\nCompute completed.\n"
	files["report.txt"] = b"FAILED: collection: Unable to write PNG\n"
	assert check(files) == 1
	del files["report.txt"]
	files["native-report.txt"] = b"generated outputs: 20\nCompute completed.\n"
	assert check(files) == 1, "An unsupported count must not be truncated to two outputs"
	files["native-report.txt"] = b"generated outputs: 2\nReadback identity-0\n"
	assert check(files) == 1
print("Report verifier self-check passed: visual diagnostics, intact uploads, output counts, native errors, interrupted runs")
