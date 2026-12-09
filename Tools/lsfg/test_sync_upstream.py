# Copyright (c) 2012- PPSSPP Project.
# SPDX-License-Identifier: GPL-3.0-or-later
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 3.0 or later.
# This program is distributed without any warranty; see the GNU General
# Public License for details. See ext/lsfg-vk/LICENSE.md.
"""Check sync failure handling without fetching or modifying this repository."""

import contextlib
import io
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import sync_upstream as sync


class SyncTest(unittest.TestCase):
	def setUp(self):
		self.output = contextlib.redirect_stdout(io.StringIO())
		self.output.__enter__()
		self.addCleanup(self.output.__exit__, None, None, None)

	def fake_git(self, *args):
		if args[:1] == ("rev-list",):
			return "1"
		return ""

	def test_guards_detect_removed_hook_and_file(self):
		with tempfile.TemporaryDirectory() as folder:
			root = Path(folder)
			for name, tokens in sync.HOOKS.items():
				path = root / name
				path.parent.mkdir(parents=True, exist_ok=True)
				path.write_text("\n".join(tokens), encoding="utf-8")
			sync.check_hooks(root)
			path = root / "UI/NativeApp.cpp"
			text = path.read_text(encoding="utf-8")
			path.write_text(text.replace("AndroidLSFG_SetFrame(", ""), encoding="utf-8")
			with self.assertRaisesRegex(RuntimeError, "AndroidLSFG_SetFrame"):
				sync.check_hooks(root)
			path.write_text(text, encoding="utf-8")
			path.unlink()
			with self.assertRaisesRegex(RuntimeError, "UI/NativeApp.cpp"):
				sync.check_hooks(root)

	@patch.object(sync, "git", return_value=" M Core/Config.cpp")
	def test_dirty_tree_stops_before_fetch(self, git):
		with self.assertRaisesRegex(RuntimeError, "working changes"):
			sync.sync("v2.0", True)
		self.assertEqual(git.call_count, 1)

	@patch.object(sync, "git")
	def test_invalid_tag_stops_before_git(self, git):
		for tag in ("master", "--all", "v2.0:master", "v2.0/other"):
			with self.assertRaises(ValueError):
				sync.sync(tag, True)
		git.assert_not_called()

	@patch.object(sync, "check_hooks")
	def test_preview_never_merges(self, check):
		with patch.object(sync, "git", side_effect=self.fake_git) as git:
			sync.sync("v2.0")
			calls = [call.args for call in git.call_args_list]
			self.assertFalse(any(call[0] in ("switch", "merge", "commit", "push") for call in calls))
			self.assertIn(("fetch", "--no-tags", "--no-recurse-submodules", sync.UPSTREAM,
				"refs/tags/v2.0:refs/tags/v2.0"), calls)

	@patch.object(sync, "check_hooks")
	def test_success_creates_branch_and_checks_after_merge(self, check):
		with patch.object(sync, "git", side_effect=self.fake_git) as git:
			sync.sync("v2.0", True)
			calls = [call.args for call in git.call_args_list]
			self.assertIn(("switch", "-c", "sync/upstream-v2.0"), calls)
			self.assertIn(("merge", "--no-commit", "--no-ff", "v2.0"), calls)
			self.assertEqual(calls[-1], ("submodule", "update", "--init", "--recursive"))
			self.assertFalse(any(call[0] in ("commit", "push") for call in calls))
			self.assertEqual(check.call_count, 2)

	@patch.object(sync, "check_hooks")
	def test_conflict_keeps_merge_for_resolution(self, check):
		def conflict(*args):
			if args[0] == "merge":
				raise subprocess.CalledProcessError(1, ["git", *args])
			return self.fake_git(*args)
		with patch.object(sync, "git", side_effect=conflict) as git:
			with self.assertRaises(subprocess.CalledProcessError):
				sync.sync("v2.0", True)
			self.assertEqual(git.call_args.args, ("merge", "--no-commit", "--no-ff", "v2.0"))
			self.assertEqual(check.call_count, 1)

	@patch.object(sync, "check_hooks")
	def test_already_merged_release_does_not_create_branch(self, check):
		with patch.object(sync, "git", return_value="") as git:
			git.side_effect = lambda *args: "0" if args[0] == "rev-list" else ""
			sync.sync("v2.0", True)
			self.assertFalse(any(call.args[0] == "switch" for call in git.call_args_list))

	@patch.object(sync, "check_hooks")
	def test_real_merge_preserves_fork_file_and_upstream_history(self, check):
		with tempfile.TemporaryDirectory() as folder:
			upstream = Path(folder) / "upstream"
			fork = Path(folder) / "fork"
			def run(root, *args):
				return subprocess.check_output(["git", *args], cwd=root, text=True).strip()
			upstream.mkdir()
			run(upstream, "init", "-b", "master")
			run(upstream, "config", "user.name", "Sync test")
			run(upstream, "config", "user.email", "sync@example.invalid")
			(upstream / "core.txt").write_text("base\n")
			run(upstream, "add", ".")
			run(upstream, "commit", "-m", "Base")
			run(upstream, "clone", str(upstream), str(fork))
			run(fork, "config", "user.name", "Sync test")
			run(fork, "config", "user.email", "sync@example.invalid")
			(fork / "frame-generation.txt").write_text("fork feature\n")
			run(fork, "add", ".")
			run(fork, "commit", "-m", "Frame generation")
			fork_head = run(fork, "rev-parse", "HEAD")
			(upstream / "core.txt").write_text("upstream 2.0\n")
			run(upstream, "commit", "-am", "Upstream release")
			run(upstream, "tag", "v2.0")
			with patch.object(sync, "ROOT", fork), patch.object(sync, "UPSTREAM", str(upstream)):
				sync.sync("v2.0", True)
			self.assertEqual(run(fork, "branch", "--show-current"), "sync/upstream-v2.0")
			self.assertEqual(run(fork, "rev-parse", "HEAD"), fork_head)
			self.assertEqual(run(fork, "rev-parse", "MERGE_HEAD"), run(upstream, "rev-parse", "v2.0"))
			self.assertEqual((fork / "frame-generation.txt").read_text(), "fork feature\n")
			self.assertEqual((fork / "core.txt").read_text(), "upstream 2.0\n")


if __name__ == "__main__":
	unittest.main()
