#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Unit tests for calibration summaries and whole-callback completeness."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import calibration


class CalibrationTests(unittest.TestCase):
    """Exercise evidence validation without running JACK."""

    def test_nearest_rank_and_empty_samples(self):
        self.assertEqual(calibration.summary([5, 1, 4, 2, 3]),
                         {"count": 5, "p99": 5, "p999": 5, "max": 5})
        self.assertEqual(calibration.summary([]),
                         {"count": 0, "p99": None, "p999": None, "max": None})

    def test_mismatched_raw_and_server_cadence(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            rows = []
            for index in range(40):
                rows.append({"probe": "callback", "clients": 1, "timestamp_ns": index * 2666666,
                             "deadline_ns": 2666666})
                for offset in (0, 500):
                    rows.append({"probe": "get-data", "codec": "raw",
                                 "timestamp_ns": index * 2666666 + offset,
                                 "deadline_ns": 1333333})
            (path / "server-timing.jsonl").write_text("".join(json.dumps(row) + "\n"
                                                              for row in rows))
            result = calibration.endpoint_cadence(path, 64, 128)
            self.assertEqual((result["raw_receives"], result["short_intervals"],
                              result["long_intervals"]), (80, 40, 39))
            rows = [row for row in rows if row["probe"] == "callback" or
                    row["timestamp_ns"] % 2666666 == 0]
            (path / "server-timing.jsonl").write_text("".join(json.dumps(row) + "\n"
                                                              for row in rows))
            with self.assertRaisesRegex(ValueError, "cadence mismatch"):
                calibration.endpoint_cadence(path, 64, 128)

    def test_second_block_recovery_is_selected_by_receive_order(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            events = [{"direction": "client_to_server", "sequence": 43,
                       "action": "forwarded-delayed", "timestamp_ns": 100}]
            rows = [{"probe": "callback", "timestamp_ns": 90, "duration_ns": 900,
                     "deadline_ns": 2666666},
                    {"probe": "get-data", "codec": "raw", "timestamp_ns": 110,
                     "status": 1, "deadline_ns": 1333333},
                    {"probe": "get-data", "codec": "raw", "timestamp_ns": 120,
                     "status": 0, "deadline_ns": 1333333}]
            checks = {"client_to_server/0": {"sequence": 42, "matched": "interpolation_zero",
                                             "recovery": {"matched": "fade",
                                                          "expected_for_revision": True}}}
            (path / "loss.jsonl").write_text("".join(json.dumps(row) + "\n" for row in events))
            (path / "server-timing.jsonl").write_text("".join(json.dumps(row) + "\n"
                                                              for row in rows))
            (path / "status.json").write_text(json.dumps({"verification":
                                                           {"receiver_checks": checks}}))
            result = calibration.second_block(path)["42"]
            self.assertEqual((result["block"], result["receives"], result["receiver_match"]),
                             (2, 2, "fade"))

    def test_whole_callback_counts_and_endpoint_separation(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "client-timing.jsonl"
            rows = []
            for name in ("callback", "jack-callback", "get-data", "receive-raw"):
                for index in range(3):
                    rows.append({"endpoint": "client", "probe": name, "duration_ns": 100,
                                 "timestamp_ns": 1000000 + index * 1333333,
                                 "interval_ns": index * 1333333 if name in
                                 ("callback", "jack-callback") else 0,
                                 "deadline_ns": 1333333, "overrun": False,
                                 "interval_overrun": False, "status": 0, "codec": "raw",
                                 "channel": -1, "thread": 0})
            path.write_text("".join(json.dumps(row) + "\n" for row in rows))
            status = {"complete": True, "dropped_callbacks": 0, "seen": {}, "retained": {}}
            for name in calibration.PROBES:
                status["seen"][name] = 3 if name in ("callback", "jack-callback",
                                                      "get-data", "receive-raw") else 0
                status["retained"][name] = status["seen"][name]
            status_path = Path(str(path) + ".status.json")
            status_path.write_text(json.dumps(status))
            observer = {"timestamps": [1000000 + index * 1333333 for index in range(3)]}
            result = calibration.timing(Path(directory), "client", observer)
            self.assertEqual(result["expected"], {"callback": 3, "jack-callback": 3})
            self.assertEqual(result["observed"], result["expected"])
            self.assertEqual(result["external_alignment_difference"],
                             {"callback": 0, "jack-callback": 0})
            observer["timestamps"].extend([1000000 + 666666, 1000000 + 1999999])
            with self.assertRaisesRegex(calibration.CadenceMismatch, "external JACK"):
                calibration.timing(Path(directory), "client", observer)
            rows = [row for row in rows if row["probe"] not in ("callback", "jack-callback")
                    or row["timestamp_ns"] != 1000000 + 1333333]
            path.write_text("".join(json.dumps(row) + "\n" for row in rows))
            for name in ("callback", "jack-callback"):
                status["seen"][name] = status["retained"][name] = 2
            status_path.write_text(json.dumps(status))
            observer["timestamps"] = [1000000, 1000000 + 2 * 1333333]
            with self.assertRaisesRegex(calibration.CadenceMismatch,
                                        "incomplete client callback") as error:
                calibration.timing(Path(directory), "client", observer)
            self.assertEqual(error.exception.evidence["observed"]["callback"], 2)

    def test_shell_is_silent_and_retains_logs_and_exit(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tools = root / "test" / "packet-loss-timing"
            tools.mkdir(parents=True)
            script = tools / "calibrate.sh"
            shutil.copy2(Path(calibration.__file__).with_name("calibrate.sh"), script)
            mock = root / "bin"
            mock.mkdir()
            python = mock / "python3"
            python.write_text("#!/bin/sh\nprintf 'mock stdout\\n'\nprintf 'mock stderr\\n' >&2\n"
                              "printf '%s\\n' \"$@\" > \"$PWD/arguments.txt\"\n"
                              "printf '%s\\n' \"$JAMULUS_PACKET_LOSS_WRAPPER\" "
                              ">> \"$PWD/arguments.txt\"\n"
                              "exit \"$MOCK_EXIT\"\n")
            python.chmod(0o755)
            environment = dict(os.environ, PATH=str(mock) + os.pathsep + os.environ["PATH"],
                               MOCK_EXIT="0")
            command = ["bash", str(script), "--run-id", "silent", "--duration", "2"]
            for exit_code in ("0", "1"):
                environment["MOCK_EXIT"] = exit_code
                if exit_code == "1":
                    command[3] = "failure"
                result = subprocess.run(command, env=environment, capture_output=True,
                                        check=False)
                self.assertEqual((result.returncode, result.stdout, result.stderr),
                                 (int(exit_code), b"", b""))
                evidence = root / "build" / "packet-loss-timing" / "runs" / command[3]
                self.assertIn("mock stdout\nmock stderr\n", (evidence / "runner.log").read_text())
                self.assertIn("exit_code=" + exit_code, (evidence / "exit.txt").read_text())
                self.assertIn("--continue-on-cadence-mismatch",
                              (root / "arguments.txt").read_text())
                self.assertIn("1", (root / "arguments.txt").read_text().splitlines())
            result = subprocess.run(command, env=environment, capture_output=True, check=False)
            self.assertEqual((result.returncode, result.stdout, result.stderr), (2, b"", b""))

    def test_wrapper_precreated_directory_is_reserved_only_for_its_parent(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            run = root / "run"
            run.mkdir()
            args = type("Args", (), {"run_id": "run", "dummy_pipewire": False})()
            action = unittest.mock.Mock()
            with patch.object(calibration.smoke.build, "run_path", return_value=run):
                with patch.dict(os.environ, {}, clear=True):
                    with self.assertRaises(FileExistsError):
                        calibration.smoke.run_audio(args, action, Path("script"))
                (run / "runner.txt").touch()
                with patch.dict(os.environ, {"JAMULUS_PACKET_LOSS_WRAPPER": "1"}, clear=True):
                    calibration.smoke.run_audio(args, action, Path("script"))
                action.assert_called_once()
                with patch.dict(os.environ, {"JAMULUS_PACKET_LOSS_WRAPPER": "1",
                                             "JAMULUS_PACKET_LOSS_DBUS": "1"}, clear=True):
                    calibration.smoke.run_audio(args, action, Path("script"))


if __name__ == "__main__":
    unittest.main()
