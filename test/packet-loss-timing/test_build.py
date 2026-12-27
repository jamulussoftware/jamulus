#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Focused tests for the clean-build helper."""

import argparse
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import build


class BuildTests(unittest.TestCase):
    """Exercise revision selection and safe build identifiers."""

    @patch.object(build, "capture", return_value="main-id")
    @patch.object(build, "resolve", side_effect=["main-id", "branch-id"])
    def test_common_base_needs_no_extra_build(self, resolve, capture):
        self.assertEqual(build.select_revisions("main", "branch"),
                         ({"main": "main-id", "branch": "branch-id"}, "main-id"))
        self.assertEqual(resolve.call_args_list[0].args, ("main",))
        self.assertEqual(resolve.call_args_list[1].args, ("branch",))
        capture.assert_called_once_with(["git", "merge-base", "main-id", "branch-id"])

    @patch.object(build, "capture", return_value="base-id")
    @patch.object(build, "resolve", side_effect=["main-id", "branch-id"])
    def test_divergence_adds_base_control(self, _resolve, _capture):
        self.assertEqual(build.select_revisions("main", "branch"),
                         ({"main": "main-id", "branch": "branch-id", "base": "base-id"},
                          "base-id"))

    def test_build_id_is_safe(self):
        self.assertEqual(build.build_id("step1-20261221"), "step1-20261221")
        for invalid in ("", "..", "foo/bar", "foo bar"):
            with self.subTest(invalid=invalid), self.assertRaises(argparse.ArgumentTypeError):
                build.build_id(invalid)

    def test_instrumented_names_are_explicit(self):
        self.assertEqual(build.binary_name("main"), "main")
        self.assertEqual(build.binary_name("branch"), "branch")
        self.assertEqual(build.binary_name("main", True), "main-instrumented")
        self.assertEqual(build.binary_path("id", "branch", True).name, "branch-instrumented")
        self.assertEqual(build.binary_path("id", "branch").name, "branch")

    def test_overlay_hashes_and_checkout_guard(self):
        hashes = build.overlay_hashes()
        self.assertEqual(set(hashes), {"packet-loss-timing.pro",
                                       "test/packet-loss-timing/probe.pri",
                                       "test/packet-loss-timing/probe.h",
                                       "test/packet-loss-timing/probe.cpp",
                                       "test/packet-loss-timing/production.py"})
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory)
            subprocess = build.subprocess
            subprocess.run(["git", "init", "-q", str(source)], check=True)
            (source / "Jamulus.pro").write_text("original\n")
            subprocess.run(["git", "-C", str(source), "add", "Jamulus.pro"], check=True)
            subprocess.run(["git", "-C", str(source), "-c", "user.name=Test",
                            "-c", "user.email=test@example.invalid", "commit", "-qm", "initial"],
                           check=True)
            self.assertEqual(build.validate_overlay(source, hashes, install=True), sorted(hashes))
            self.assertEqual(build.validate_overlay(source, hashes), sorted(hashes))
            (source / "unrelated").write_text("change")
            with self.assertRaisesRegex(ValueError, "unexpected changes"):
                build.validate_overlay(source, hashes)
            (source / "unrelated").unlink()
            (source / "Jamulus.pro").write_text("tracked change\n")
            with self.assertRaisesRegex(ValueError, "unexpected changes"):
                build.validate_overlay(source, hashes)
            (source / "Jamulus.pro").write_text("original\n")
            (source / "test/packet-loss-timing/probe.h").write_text("wrong\n")
            with self.assertRaisesRegex(ValueError, "hash mismatch"):
                build.validate_overlay(source, hashes)

    @patch.object(build, "capture", return_value="*** Jamulus, Version 3.12.6\n*** details")
    def test_version_retains_the_application_line(self, _capture):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "build.log"
            self.assertEqual(build.application_version("Jamulus", log),
                             "*** Jamulus, Version 3.12.6")
            self.assertIn("Jamulus, Version 3.12.6", log.read_text())

    def test_startup_waits_for_all_markers(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "startup.log"

            def start(_command, **_kwargs):
                log.write_text("Jamulus, Version\nConnecting to JACK\n")
                return process_context

            with patch.object(build.subprocess, "Popen", side_effect=start) as popen:
                process_context = popen.return_value
                process = process_context.__enter__.return_value
                process.poll.return_value = None
                build.check_process(["test"], log, ["Connecting to JACK", "Jamulus, Version"], 1)
            process.terminate.assert_called_once_with()
            process.wait.assert_called_once_with(timeout=5)


if __name__ == "__main__":
    unittest.main()
