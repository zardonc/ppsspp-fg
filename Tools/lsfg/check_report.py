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
"""Recheck diagnostic RGBA exports without running or distributing LSFG shaders."""

import argparse
from pathlib import Path
import re
import zipfile


def compare(reference, output):
	if len(reference) != len(output) or not reference or len(reference) % 4:
		raise ValueError("Invalid RGBA image sizes")
	maximum = changed = over = 0
	for i in range(0, len(reference), 4):
		error = max(abs(reference[i + c] - output[i + c]) for c in range(3))
		maximum = max(maximum, error)
		changed += error != 0
		over += error > 8
	return maximum, changed, over


def has_failure(report):
	# Version 3 used image quality as a call gate; recompute source integrity below.
	legacy = "FAILED: image checks; all available outputs collected"
	return any(("FAILED:" in line or "INCOMPLETE:" in line) and line != legacy
		for line in report.splitlines())


def check(files):
	failed = False
	root = files.get("report.txt", b"").decode("utf-8")
	planned = re.search(r"Planned runs: (\d+)", root)
	returned = re.search(r"Returned runs: (\d+)", root)
	if planned and (not returned or planned[1] != returned[1]):
		print("INCOMPLETE: diagnostic suite did not return all planned runs")
		failed = True
	if has_failure(root):
		failed = True
	reports = sorted(name for name in files if name.endswith("native-report.txt"))
	if planned and len(reports) != int(planned[1]):
		print("INCOMPLETE: missing native run reports")
		failed = True
	if not reports:
		print("INCOMPLETE: no native-report.txt; this checker requires the diagnostic APK's raw exports")
		return 1
	for name in reports:
		prefix = name[:-len("native-report.txt")]
		report = files[name].decode("utf-8")
		match = re.search(r"generated outputs: ([12])\b", report)
		if not match or "Compute completed." not in report:
			print(f"INCOMPLETE: {name}")
			failed = True
		if not match:
			continue
		count = int(match[1])
		required = ["source-0", "source-1"]
		required += [f"{pair}-{i}" for pair in ("identity", "motion") for i in range(count)]
		required += [f"{pair}-source-{i}" for pair in ("identity", "motion") for i in range(2)]
		for image in required:
			key = prefix + image + ".rgba"
			if key not in files or len(files[key]) != 512 * 256 * 4:
				print(f"INCOMPLETE: {key}")
				failed = True
		reference = files.get(prefix + "source-0.rgba", b"")
		for image in required[2:]:
			key = prefix + image + ".rgba"
			if image.startswith("motion-") and not image.startswith("motion-source-"):
				continue
			expected = files.get(prefix + "source-1.rgba", b"") if image == "motion-source-1" else reference
			if len(expected) != 512 * 256 * 4 or len(files.get(key, b"")) != len(expected):
				continue
			maximum, changed, over = compare(expected, files[key])
			is_source = "-source-" in image
			bad = is_source and expected != files[key]
			failed |= bad
			status = ('FAIL' if bad else 'PASS') if is_source else 'INFO'
			print(f"{status} {key}: max RGB error {maximum}/255, changed pixels {changed}, over 8: {over}")
		if count == 2:
			a = files.get(prefix + "motion-0.rgba", b"")
			b = files.get(prefix + "motion-1.rgba", b"")
			if a and len(a) == len(b):
				_, changed, _ = compare(a, b)
				print(f"INFO {prefix}motion output distinction: {changed} pixels")
		if has_failure(report):
			failed = True
	return int(failed)


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument("report", type=Path, help="Diagnostic ZIP or extracted directory")
	args = parser.parse_args()
	if args.report.is_dir():
		files = {p.relative_to(args.report).as_posix(): p.read_bytes() for p in args.report.rglob("*")
			if p.is_file() and (p.name.endswith("report.txt") or p.suffix == ".rgba")}
	else:
		with zipfile.ZipFile(args.report) as archive:
			entries = [entry for entry in archive.infolist()
				if entry.filename.endswith(("report.txt", ".rgba")) and not entry.is_dir()]
			if sum(entry.file_size for entry in entries) > 64 * 1024 * 1024:
				raise ValueError("Raw images and reports exceed 64 MiB")
			files = {entry.filename: archive.read(entry) for entry in entries}
	return check(files)


if __name__ == "__main__":
	raise SystemExit(main())
