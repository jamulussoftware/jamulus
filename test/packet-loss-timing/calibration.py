#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Run Step 5 standalone, connected and bounded contention calibration only."""

import argparse
from functools import partial
import json
import math
from pathlib import Path
import platform
import shlex
import subprocess
import time

import loss
import smoke
import build


HERE = Path(__file__).resolve().parent
PROBES = ("callback", "jack-callback", "get-data", "receive-raw", "server-mutex", "put-audio")


class CadenceMismatch(ValueError):
    """A captured diagnostic cadence differs from its expectation."""

    def __init__(self, message, evidence=None):
        super().__init__(message)
        self.evidence = evidence


def summary(values):
    """Report nearest-rank tails and all samples, without discarding zeros."""
    values = sorted(values)
    return {"count": len(values),
            "p99": values[math.ceil(len(values) * .99) - 1] if values else None,
            "p999": values[math.ceil(len(values) * .999) - 1] if values else None,
            "max": values[-1] if values else None}


def standalone(directory, iterations):
    """Compile once and benchmark disabled, probe-only and active capture."""
    directory.mkdir()
    binary = directory / "probe-test"
    command = [build.executable("c++"), "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror",
               "-pthread", "-DPACKET_LOSS_TIMING", str(HERE / "probe.cpp"),
               str(HERE / "probe_test.cpp"), "-o", str(binary)]
    build.run_logged(command, build.REPO, directory / "build.log")
    result = {"command": command, "iterations": iterations, "modes": {}}
    for mode in ("disabled", "probe-only", "record"):
        path = directory / (mode + ".json")
        command = [str(binary), "benchmark", str(iterations), mode, str(path)]
        build.run_logged(command, build.REPO, directory / "benchmark.log")
        data = json.loads(path.read_text())
        data["cycle_summary"] = summary(data["cycles"])
        data["drain_summary"] = summary(data["drains"])
        if mode == "record":
            timing = Path(str(path) + ".timing.jsonl")
            data["recorded"] = len(timing.read_text().splitlines())
            status = json.loads(Path(str(timing) + ".status.json").read_text())
            data["complete"] = status["complete"]
            if data["recorded"] != iterations * 4 or not data["complete"]:
                raise ValueError("incomplete standalone probe capture: " + str(path))
        result["modes"][mode] = data
    build.write_json(directory / "summary.json", result)
    return result


def external(directory):
    """Summarise external JACK helper frame intervals, not Jamulus callback duration."""
    log = directory / "jack.log"
    frames = []
    if log.exists():
        for line in log.read_text().splitlines():
            if line.startswith("frame "):
                fields = dict(item.split("=", 1) for item in line.split()[1:])
                frames.append((int(fields["index"]), int(fields["time_ns"])))
    intervals = [second[1] - first[1] for first, second in zip(frames, frames[1:])
                 if second[0] == first[0] + 1]
    return {"count": len(frames), "timestamps": [frame[1] for frame in frames],
            "intervals": summary(intervals),
            "interval_overruns": sum(i > 1333333 for i in intervals),
            "source": "external JACK helper starts; not Jamulus callback durations"}


def probe_summary(rows):
    """Summarise one named production probe."""
    return {"duration": summary([row["duration_ns"] for row in rows]),
            "interval": summary([row["interval_ns"] for row in rows if row["interval_ns"]]),
            "deadline": sorted({row["deadline_ns"] for row in rows}),
            "overruns": sum(row["overrun"] for row in rows),
            "interval_overruns": sum(row["interval_overrun"] for row in rows),
            "status": {str(value): sum(row["status"] == value for row in rows)
                       for value in sorted({row["status"] for row in rows})},
            "codec": {value: sum(row["codec"] == value for row in rows)
                      for value in sorted({row["codec"] for row in rows})},
            "channels": sorted({row["channel"] for row in rows}),
            "threads": sorted({row["thread"] for row in rows})}


def timing(directory, endpoint, observer):
    """Validate and summarise separate application probe output."""
    path = directory / (endpoint + "-timing.jsonl")
    if not path.exists() or not Path(str(path) + ".status.json").exists():
        raise ValueError("missing endpoint timing/status: " + str(path))
    status = json.loads(Path(str(path) + ".status.json").read_text())
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    if not status["complete"] or status["dropped_callbacks"] or not rows:
        raise ValueError("incomplete endpoint capture: " + str(path))
    if any(row["endpoint"] != endpoint for row in rows):
        raise ValueError("wrong endpoint in timing output: " + str(path))
    probes = {name: [row for row in rows if row["probe"] == name] for name in PROBES}
    for name, samples in probes.items():
        if len(samples) != status["seen"][name] or len(samples) != status["retained"][name]:
            raise ValueError("probe counts do not match status: " + str(path) + " " + name)
    result = {"status": status, "probes": {name: probe_summary(samples)
                                          for name, samples in probes.items() if samples},
              "expected": {}, "observed": {}, "external_expected": {},
              "external_alignment_difference": {}}
    for name in ("callback", "jack-callback") if endpoint == "client" else ("callback",):
        samples = probes[name]
        if not samples:
            raise ValueError("missing whole callback: " + str(path) + " " + name)
        span = samples[-1]["timestamp_ns"] - samples[0]["timestamp_ns"]
        deadline = samples[0]["deadline_ns"]
        expected = round(span / deadline) + 1
        if endpoint == "client":
            external = sum(samples[0]["timestamp_ns"] - deadline // 2 <= stamp <=
                           samples[-1]["timestamp_ns"] + deadline // 2
                           for stamp in observer["timestamps"])
            result["external_expected"][name] = external
            result["external_alignment_difference"][name] = external - len(samples)
            if abs(external - len(samples)) > 1:
                message = ("external JACK and application callback counts disagree: " +
                           str(path) + " " + name)
                result["cadence_error"] = message
                raise CadenceMismatch(message, result)
        result["expected"][name] = expected
        result["observed"][name] = len(samples)
        if expected != len(samples):
            message = (f"incomplete {endpoint} {name}: expected {expected}, "
                       f"observed {len(samples)}: {path}")
            result["cadence_error"] = message
            raise CadenceMismatch(message, result)
    if not probes["get-data"] or not probes["receive-raw"]:
        raise ValueError("missing " + endpoint + " receive/raw spans: " + str(path))
    return result


class ContentionSession(smoke.SmokeSession):
    """Keep the real base client and add simultaneous real JACK clients to the server."""

    def run(self, stack, packet_log):
        self.start(stack, packet_log)
        self.wait_connected(packet_log)
        for index in range(2, self.args.contention_clients + 1):
            name = f"extra-{index}"
            ini = self.directory / (name + ".ini")
            ini.write_text(smoke.CLIENT_INI)
            command = shlex.split(self.args.client_prefix) + [
                str(self.binary), "-n", "-j", "--clientname", f"contention-{self.name}-{index}",
                "-i", str(ini), "-p", "0", "-c", f"127.0.0.1:{self.server[1]}"]
            environment = self.environment.copy()
            if getattr(self.args, "probe_mode", None) is not None:
                environment["JAMULUS_PACKET_LOSS_PROBE"] = self.args.probe_mode
                environment["JAMULUS_PACKET_LOSS_PROBE_OUTPUT"] = str(self.directory /
                                                                       (name + "-timing.jsonl"))
            log = self.directory / (name + ".log")
            process, output = smoke.launch(command, log, environment)
            stack.callback(output.close)
            stack.callback(build.stop_process, process)
            self.commands[name] = command
            self.processes[name] = process
        deadline = time.monotonic() + self.args.timeout
        while time.monotonic() < deadline:
            self.receive(packet_log)
            self.check_processes()
            if f"connected ({self.args.contention_clients})" in (
                    self.directory / "server.log").read_text():
                break
        else:
            raise ValueError("not all contention clients connected: " + str(self.directory))
        self.observe_for(packet_log, self.args.duration)
        return {name: direction.summary() for name, direction in self.directions.items()}


def connected(args, directory, label, build_id, instrumented, mode, environment,  # pylint: disable=too-many-arguments,too-many-positional-arguments,too-many-locals,too-many-branches
              runner=smoke.run_pair, contention=False):
    """Run one matched connected mode sequentially for both pinned revisions."""
    options = argparse.Namespace(**vars(args))
    options.build_id = build_id
    options.run_id = args.run_id + "/" + label
    options.instrumented = instrumented
    options.probe_mode = mode
    options.jack_frames = True
    options.server_fast = True
    options.server_threads = contention
    (directory / label).mkdir()
    manifest = build.read_json(build.run_path(build_id) / "manifest.json")
    if manifest["status"] != "passed":
        raise ValueError("build failed: " + build_id)
    status = {"run_id": options.run_id, "build_id": build_id, "step": 5,
              "started": build.utc_now(), "revisions": manifest["revisions"],
              "merge_base": manifest["merge_base"], "platform": platform.platform(),
              "mode": mode, "instrumented": instrumented, "contention": contention,
              "sessions": {}}
    if runner is loss.run_pair:
        status.update(warmup=args.warmup, direction=args.direction, schedule=args.schedule,
                      schedule_id="step5-single", groups=args.schedule)
        options.schedule_id = "step5-single"
    smoke.run_pairs(options, environment, status, runner)
    errors = []
    for name in ("main", "branch"):
        path = directory / label / name
        observer = external(path)
        result = {"external": observer, "timing": {}}
        if observer["count"] < 20:
            raise ValueError("insufficient external JACK evidence: " + str(path))
        if mode == "record":
            for endpoint in ("client", "server"):
                try:
                    result["timing"][endpoint] = timing(path, endpoint, observer)
                except CadenceMismatch as error:
                    if not getattr(args, "continue_on_cadence_mismatch", False):
                        raise
                    errors.append(str(error))
                    result["timing"][endpoint] = error.evidence
        if contention and mode == "record":
            for index in range(2, args.contention_clients + 1):
                endpoint = "extra-" + str(index)
                if not (path / (endpoint + "-timing.jsonl.status.json")).exists():
                    raise ValueError("missing contention client status: " + str(path))
                data = json.loads((path / (endpoint + "-timing.jsonl.status.json")).read_text())
                if not data["complete"] or not data["seen"]["get-data"]:
                    raise ValueError("incomplete contention client: " + str(path))
            server = result["timing"]["server"]
            if len(server["probes"]["get-data"]["channels"]) < args.contention_clients:
                raise ValueError("server did not receive from all contention clients: " +
                                 str(path))
        build.write_json(path / "calibration.json", result)
    if errors:
        status.update(status="cadence-mismatch", cadence_errors=errors)
        raise CadenceMismatch("; ".join(errors), status)
    return status


def compare(directory):
    """Compare independent clean and instrumented no-loss JACK observations."""
    result = {}
    for name in ("main", "branch"):
        result[name] = {}
        for label in ("clean", "disabled", "probe-only", "record"):
            path = directory / label / name / "calibration.json"
            data = json.loads(path.read_text())["external"]
            result[name][label] = data["intervals"]
    return result


def summarise(directory):
    """Refresh summaries from retained raw files without rerunning the workload."""
    for path in sorted(directory.glob("*/*/calibration.json")):
        data = json.loads(path.read_text())
        observer = external(path.parent)
        data["external"] = observer
        mode = json.loads((path.parent.parent / "status.json").read_text())["mode"]
        if mode == "record":
            for endpoint in ("client", "server"):
                data["timing"][endpoint] = timing(path.parent, endpoint, observer)
        build.write_json(path, data)
    status_path = directory / "status.json"
    status = json.loads(status_path.read_text())
    status["comparison"] = compare(directory)
    build.write_json(status_path, status)


def calibration(args, environment):  # pylint: disable=too-many-branches
    """Run the bounded calibration, retaining failed runs and each subprocess command."""
    directory = build.run_path(args.run_id)
    result = {"run_id": args.run_id, "started": build.utc_now(), "step": 5,
              "platform": platform.platform(), "iterations": args.iterations,
              "duration": args.duration, "contention_clients": args.contention_clients,
              "standalone": {}, "connected": {}}
    build.write_json(directory / "status.json", result)
    cadence_errors = []
    try:
        result["standalone"] = standalone(directory / "standalone", args.iterations)
        modes = (("clean", args.clean_build_id, False, None),
                 ("disabled", args.instrumented_build_id, True, "disabled"),
                 ("probe-only", args.instrumented_build_id, True, "probe-only"),
                 ("record", args.instrumented_build_id, True, "record"))
        for label, build_id, instrumented, mode in modes:
            try:
                result["connected"][label] = connected(args, directory, label, build_id,
                                                       instrumented, mode, environment)
            except CadenceMismatch as error:
                if not args.continue_on_cadence_mismatch:
                    raise
                cadence_errors.append(str(error))
                result["connected"][label] = error.evidence
        result["comparison"] = compare(directory)
        for label, build_id, instrumented, mode in (
                ("contention-clean", args.clean_build_id, False, None),
                ("contention-record", args.instrumented_build_id, True, "record")):
            runner = partial(smoke.run_pair, session_type=ContentionSession)
            try:
                result["connected"][label] = connected(args, directory, label, build_id,
                                                       instrumented, mode, environment,
                                                       runner, True)
            except CadenceMismatch as error:
                if not args.continue_on_cadence_mismatch:
                    raise
                cadence_errors.append(str(error))
                result["connected"][label] = error.evidence
        if args.loss:
            for direction in loss.DIRECTIONS:
                args.direction = direction
                args.schedule = ((42,),)
                label = "loss-" + direction
                try:
                    result["connected"][label] = connected(args, directory, label,
                                                           args.instrumented_build_id, True,
                                                           "record", environment, loss.run_pair)
                except CadenceMismatch as error:
                    if not args.continue_on_cadence_mismatch:
                        raise
                    cadence_errors.append(str(error))
                    result["connected"][label] = error.evidence
        if cadence_errors:
            result.update(status="failed", cadence_errors=cadence_errors)
            raise CadenceMismatch("; ".join(cadence_errors))
        result["status"] = "passed"
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        result.update(status="failed", error=str(error))
        raise
    finally:
        result["finished"] = build.utc_now()
        build.write_json(directory / "status.json", result)


def main():
    """Parse calibration arguments; this does not run a Step 6 matrix."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-id", type=build.build_id, required=True)
    parser.add_argument("--clean-build-id", type=build.build_id, default="step1-20261221")
    parser.add_argument("--instrumented-build-id", type=build.build_id, required=True)
    parser.add_argument("--iterations", type=int, default=4096)
    parser.add_argument("--duration", type=float, default=4)
    parser.add_argument("--timeout", type=float, default=15)
    parser.add_argument("--warmup", type=float, default=2)
    parser.add_argument("--contention-clients", type=int, default=4)
    parser.add_argument("--loss", action="store_true")
    parser.add_argument("--continue-on-cadence-mismatch", action="store_true",
                        help="retain cadence failures but continue later scenarios")
    parser.add_argument("--summarise-existing", action="store_true")
    parser.add_argument("--client-prefix", default="", help="e.g. 'pw-jack -p 64'")
    parser.add_argument("--dummy-pipewire", action="store_true")
    parser.add_argument("--pipewire-config", default="/usr/share/pipewire/pipewire.conf")
    args = parser.parse_args()
    args.mode = "sequence"
    if args.iterations < 256 or args.iterations % 256 or args.duration <= 0 or args.timeout <= 0:
        parser.error("iterations must be a positive multiple of 256; durations must be positive")
    if args.contention_clients < 2 or args.contention_clients > 10:
        parser.error("contention clients must be between 2 and 10")
    try:
        if args.summarise_existing:
            summarise(build.run_path(args.run_id))
        else:
            smoke.run_audio(args, calibration, Path(__file__).resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
