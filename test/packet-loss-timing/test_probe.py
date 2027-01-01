#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Compile and exercise the standalone opt-in timing probe."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parent


class ProbeTests(unittest.TestCase):
    """Exercise capture, overflow, concurrency and compile-out modes."""

    @classmethod
    def setUpClass(cls):
        cls.root = Path(tempfile.mkdtemp())
        cls.addClassCleanup(shutil.rmtree, cls.root)
        cls.compiler = shutil.which("c++")
        if not cls.compiler:
            raise RuntimeError("c++ not found")
        for mode in ("enabled", "disabled"):
            command = [cls.compiler, "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror",
                       "-pthread"]
            if mode == "enabled":
                command.append("-DPACKET_LOSS_TIMING")
            command.extend([str(HERE / "probe.cpp"), str(HERE / "probe_test.cpp"), "-o",
                            str(cls.root / mode)])
            result = subprocess.run(command, check=False, capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(result.stdout + result.stderr)

    def run_probe(self, mode, action, path=None, environment=None):
        """Run a compiled test with explicit runtime probe environment."""
        env = dict(os.environ)
        env.pop("JAMULUS_PACKET_LOSS_PROBE", None)
        env.pop("JAMULUS_PACKET_LOSS_PROBE_OUTPUT", None)
        if environment:
            env.update(environment)
        command = [str(self.root / mode), action]
        if path:
            command.append(str(path))
        return subprocess.run(command, env=env, check=True, capture_output=True, text=True)

    def test_api_overflow_concurrency_deadlines_and_output(self):
        path = self.root / "api.jsonl"
        self.run_probe("enabled", "api", path)
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        self.assertEqual(len(rows), 5)
        self.assertEqual(set(rows[0]), {"timestamp_ns", "endpoint", "probe", "duration_ns",
                                       "interval_ns", "deadline_ns", "overrun",
                                       "interval_overrun", "channel", "frame_samples",
                                       "thread_mode", "clients", "thread", "status", "codec"})
        self.assertEqual((rows[0]["endpoint"], rows[0]["probe"], rows[0]["codec"],
                          rows[0]["channel"], rows[0]["frame_samples"], rows[0]["status"]),
                         ("client", "callback", "raw", 7, 64, 0))
        self.assertTrue(rows[0]["timestamp_ns"] > 0)
        self.assertTrue(rows[1]["interval_ns"] > 0)
        self.assertTrue(rows[1]["interval_overrun"])
        self.assertEqual(rows[0]["interval_ns"], 0)
        self.assertEqual(rows[2]["interval_ns"], 0)
        self.assertEqual(rows[4]["probe"], "receive-raw")
        status = json.loads(path.with_suffix(".jsonl.status.json").read_text())
        self.assertFalse(status["complete"])
        self.assertEqual((status["dropped"], status["dropped_callbacks"]), (2, 1))
        self.assertEqual(status["driver_errors"], 1)
        self.assertEqual(status["seen"]["callback"], 3)
        self.assertEqual(status["retained"]["callback"], 3)
        concurrent = self.root / "api.jsonl-concurrent"
        self.assertEqual(len(concurrent.read_text().splitlines()), 4000)
        status = json.loads(Path(str(concurrent) + ".status.json").read_text())
        self.assertTrue(status["complete"])
        self.assertEqual(status["seen"]["get-data"], 4000)

    def test_runtime_modes_and_automatic_drain(self):
        output = self.root / "runtime.jsonl"
        self.run_probe("enabled", "environment", environment={
            "JAMULUS_PACKET_LOSS_PROBE": "record",
            "JAMULUS_PACKET_LOSS_PROBE_OUTPUT": str(output),
        })
        self.assertEqual(len(output.read_text().splitlines()), 20)
        status = json.loads(Path(str(output) + ".status.json").read_text())
        self.assertEqual((status["mode"], status["complete"], status["seen"]["callback"]),
                         ("record", True, 20))
        output = self.root / "probe-only.jsonl"
        self.run_probe("enabled", "environment", environment={
            "JAMULUS_PACKET_LOSS_PROBE": "probe-only",
            "JAMULUS_PACKET_LOSS_PROBE_OUTPUT": str(output),
        })
        self.assertFalse(output.exists())

    def test_compile_out_and_invalid_runtime_mode(self):
        output = self.root / "disabled.jsonl"
        self.run_probe("disabled", "disabled", environment={
            "JAMULUS_PACKET_LOSS_PROBE": "record",
            "JAMULUS_PACKET_LOSS_PROBE_OUTPUT": str(output),
        })
        self.assertFalse(output.exists())
        result = self.run_probe("enabled", "environment", environment={
            "JAMULUS_PACKET_LOSS_PROBE": "invalid",
        })
        self.assertIn("invalid JAMULUS_PACKET_LOSS_PROBE", result.stderr)
        output = self.root / "missing.jsonl"
        env = dict(os.environ, JAMULUS_PACKET_LOSS_PROBE="record")
        env.pop("JAMULUS_PACKET_LOSS_PROBE_OUTPUT", None)
        result = subprocess.run([str(self.root / "enabled"), "environment"], check=False,
                                capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0)
        self.assertIn("record mode requires", result.stderr)
        self.assertFalse(output.exists())
        output = self.root / "missing-directory" / "timing.jsonl"
        result = subprocess.run([str(self.root / "enabled"), "environment"], check=False,
                                capture_output=True, text=True,
                                env=dict(os.environ, JAMULUS_PACKET_LOSS_PROBE="record",
                                         JAMULUS_PACKET_LOSS_PROBE_OUTPUT=str(output)))
        self.assertIn("cannot open timing output", result.stderr)
        self.assertFalse(output.exists())

    def test_status_failure_cannot_leave_stale_success(self):
        output = self.root / "status-failure.jsonl"
        status = Path(str(output) + ".status.json")
        temporary = Path(str(status) + ".tmp")
        status.write_text('{"complete":true}\n')
        temporary.mkdir()
        result = self.run_probe("enabled", "status-failure", output)
        self.assertIn("cannot write timing status", result.stderr)
        self.assertFalse(status.exists())
        self.assertTrue(temporary.is_dir())
        self.assertEqual(len(output.read_text().splitlines()), 1)

    def test_benchmark_retains_disabled_probe_only_and_record_evidence(self):
        for mode in ("disabled", "probe-only", "record"):
            path = self.root / (mode + "-benchmark.json")
            command = [str(self.root / "enabled"), "benchmark", "256", mode, str(path)]
            subprocess.run(command, check=True, capture_output=True, text=True)
            data = json.loads(path.read_text())
            self.assertEqual(len(data["cycles"]), 256)
            self.assertEqual(len(data["drains"]), 1)
            self.assertTrue(data["finish_ns"] >= 0)
            if mode == "record":
                timing = Path(str(path) + ".timing.jsonl")
                self.assertEqual(len(timing.read_text().splitlines()), 1024)

        output = self.root / "status-publish-failure.jsonl"
        status = Path(str(output) + ".status.json")
        temporary = Path(str(status) + ".tmp")
        status.mkdir()
        result = self.run_probe("enabled", "status-failure", output)
        self.assertIn("cannot write timing status", result.stderr)
        self.assertTrue(status.is_dir())
        self.assertFalse(temporary.exists())
        self.assertEqual(len(output.read_text().splitlines()), 1)


if __name__ == "__main__":
    unittest.main()
