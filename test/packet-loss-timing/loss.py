#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Inject fixed raw-audio UDP loss and verify it with a real Jamulus pair."""

import argparse
from contextlib import ExitStack
import json
import math
from pathlib import Path
import platform
import statistics
import struct
import subprocess
import time

import smoke
import build


DIRECTIONS = ("client_to_server", "server_to_client")
DEFAULT_SCHEDULE = "252-3,80-87"
RECEIVER_WINDOW_NS = 120_000_000
SINGLE_WINDOW_NS = 60_000_000


def parse_schedule(text):
    """Parse inclusive 8-bit ranges (including wrap) into independent groups."""
    groups = []
    for group in text.split(","):
        parts = group.split("-")
        if len(parts) not in (1, 2) or not all(part.isascii() and part.isdigit()
                                                for part in parts):
            raise argparse.ArgumentTypeError("use comma-separated 0-255 values or ranges")
        first, last = int(parts[0]), int(parts[-1])
        if first > 255 or last > 255:
            raise argparse.ArgumentTypeError("schedule values must be between 0 and 255")
        values = list(range(first, last + 1)) if first <= last else (
            list(range(first, 256)) + list(range(last + 1)))
        if any(set(values) & set(previous) for previous in groups):
            raise argparse.ArgumentTypeError("schedule groups must not overlap")
        groups.append(values)
    return groups


def raw_audio(data, transport):
    """Return whether a datagram matches the negotiated raw payload, not Opus."""
    if transport is None or not transport["sample_rate"] or transport["factor"] not in (1, 2, 4):
        return False
    pcm = transport["samples"] * transport["channels"] * 2
    return (transport["base_size"] == pcm + transport["flags"] and
            len(data) == transport["base_size"] * transport["factor"])


class LossSchedule:
    """Select each configured sequence (or legacy order) once after arming."""

    def __init__(self, directions, groups, mode="sequence"):
        self.directions = directions
        self.groups = groups
        self.mode = mode
        self.armed = False
        self.used = {direction: set() for direction in directions}
        self.orders = {direction: 0 for direction in directions}
        self.targets = {direction: {value: index for index, group in enumerate(groups)
                                    for value in group} for direction in directions}

    def arm(self):
        """Start selection; earlier negotiation traffic is never eligible."""
        self.armed = True

    def decide(self, data, direction, transport):
        """Classify a packet and select loss without altering control traffic."""
        result = {"direction": direction, "timestamp_ns": time.monotonic_ns(),
                  "action": "forward", "mode": self.mode, "armed": self.armed}
        message = smoke.protocol(data)
        if message is not None:
            result.update(kind="control", message=message[0], counter=message[1])
            return result
        if not raw_audio(data, transport):
            result.update(kind="other", length=len(data))
            return result
        result.update(kind="audio", length=len(data))
        if transport["flags"]:
            result["sequence"] = data[-1]
            if transport["factor"] > 1:
                result["sequences"] = [data[(index + 1) * transport["base_size"] - 1]
                                       for index in range(transport["factor"])]
        if not self.armed or direction not in self.directions:
            return result
        if transport["flags"]:
            if self.mode != "sequence":
                return result
            values = result.get("sequences", [result["sequence"]])
        else:
            if self.mode != "observed-order":
                return result
            values = [self.orders[direction]]
            self.orders[direction] += 1
            result["order"] = values[0]
        selected = [value for value in values if value in self.targets[direction]
                    and value not in self.used[direction]]
        if selected:
            self.used[direction].update(selected)
            result.update(action="drop", group=self.targets[direction][selected[0]],
                          groups=sorted({self.targets[direction][value] for value in selected}),
                          selected=selected)
        return result

    def missing(self):
        """Return any selected values that never appeared in their direction."""
        return {direction: sorted(set(target) - self.used[direction])
                for direction, target in self.targets.items()
                if set(target) - self.used[direction]}


def capture_frames(log, channels=2):
    """Read JACK's optional per-callback signal capture, outside the callback."""
    frames = []
    if not log.exists():
        return frames
    for line in log.read_text().splitlines():
        if line.startswith("frame "):
            fields = dict(field.split("=", 1) for field in line.split()[1:])
            frame = {"index": int(fields["index"]), "timestamp_ns": int(fields["time_ns"]),
                     "peak": [float(fields["left_peak"]), float(fields["right_peak"])][:channels]}
            if "positions" in fields:
                frame["positions"] = list(map(int, fields["positions"].split(",")))
                frame["samples"] = [list(map(float, fields[key].split(",")))
                                    for key in ("left_samples", "right_samples")][:channels]
            frames.append(frame)
    return frames


def sample_positions(size):
    """Capture adjacent recovery samples and both sides of the 16-sample fade."""
    return [0, min(1, size - 1), min(2, size - 1), min(15, size - 1),
            min(16, size - 1), min(32, size - 1), max(0, size - 2), max(0, size - 1)]


def raw_samples(data, transport, index, positions):
    """Read selected native-endian PCM samples from one frame, excluding its counter."""
    offset = index * transport["base_size"]
    return [[struct.unpack_from("=h", data, offset +
                                (position * transport["channels"] + channel) * 2)[0] / 32768
             for position in positions] for channel in range(transport["channels"])]


def distance(first, second):
    """Return RMS sample error, not a peak or silence heuristic."""
    if first is None or second is None or len(first) != len(second):
        return math.inf
    differences = [(left - right) ** 2 for one, two in zip(first, second)
                   if len(one) == len(two) for left, right in zip(one, two)]
    return math.sqrt(sum(differences) / len(differences)) if differences else math.inf


def interpolate(first, last, position, size):
    """Reproduce the channel's integer interpolation, including truncation towards zero."""
    numerator = round(first * 32768) * (size - position) + round(last * 32768) * (position + 1)
    value = numerator // (size + 1) if numerator >= 0 else -((-numerator) // (size + 1))
    return value / 32768


def predictions(selected, previous, following):
    """Return baseline silence and branch interpolation possibilities."""
    positions, normal, size = selected["positions"], selected["samples"], selected["size"]
    result = {"silence": [[0] * len(positions) for _ in normal]}
    if previous is not None and previous.get("samples") is not None:
        first = [channel[-1] for channel in previous["samples"]]
        endpoints = [("interpolation_zero", None)]
        if following is not None and following.get("samples") is not None:
            endpoints.append(("interpolation", following))
        for label, last in endpoints:
            endpoint = ([channel[0] for channel in last["samples"]] if last else [0] * len(first))
            result[label] = [[interpolate(start_value, end_value, position, size)
                              for position in positions]
                             for start_value, end_value in zip(first, endpoint)]
    return result


def faded(samples, positions, size, gain):
    """Apply the endpoint's integer fade to input PCM and then the echo gain."""
    length = min(size, 16)
    result = []
    for channel, values in enumerate(samples):
        output = []
        for position, value in zip(positions, values):
            if position < length:
                numerator = int(round(value * 32768)) * (position + 1)
                value = (numerator // length if numerator >= 0 else
                         -((-numerator) // length)) / 32768
            output.append(value * gain[channel])
        result.append(output)
    return result


def best_receiver(records, start, positions, normal, expected):
    """Find the nearest receiver frame and its distance from loss and ordinary PCM."""
    best = {}
    count = 0
    for record in records:
        if not start <= record["timestamp_ns"] <= start + SINGLE_WINDOW_NS:
            continue
        if record.get("samples") is None or record.get("positions") != positions:
            continue
        count += 1
        error = distance(record["samples"], normal)
        for label, prediction in expected.items():
            predicted = distance(record["samples"], prediction)
            if not best or predicted < best["expected"]:
                best = {"expected": predicted, "label": label, "normal": error,
                        "timestamp": record["timestamp_ns"], "samples": record["samples"],
                        "sequence": record.get("sequence")}
    return count, best or None


def receiver_match(selected, previous, following, records, gain, name):  # pylint: disable=too-many-arguments,too-many-positional-arguments
    """Match a single loss to silence or interpolation, never to an ordinary frame."""
    result = {"sequence": selected["sequence"], "passed": False, "matched": None,
              "receiver_frames": 0, "input_samples": selected.get("samples"),
              "previous_samples": previous.get("samples") if previous else None,
              "following_samples": following.get("samples") if following else None}
    if selected.get("samples") is None:
        result["reason"] = "selected PCM unavailable"
        return result
    expected = predictions(selected, previous, following)
    if name == "main":
        expected = {"silence": expected["silence"]}
    elif len(expected) > 1:
        del expected["silence"]
    normal = [[value * gain[channel] for value in values]
              for channel, values in enumerate(selected["samples"])]
    expected = {label: [[value * gain[channel] for value in values]
                        for channel, values in enumerate(prediction)]
                for label, prediction in expected.items()}
    count, best = best_receiver(records, selected["timestamp_ns"], selected["positions"],
                                normal, expected)
    result["receiver_frames"] = count
    if best is None:
        result["reason"] = "no receiver PCM in the loss window"
        return result
    result.update(expected_distance=best["expected"], normal_distance=best["normal"],
                  receiver_timestamp_ns=best["timestamp"], matched=best["label"],
                  expected=expected, receiver_samples=best["samples"],
                  receiver_sequence=best["sequence"])
    if best["expected"] > 0.01 or best["normal"] < best["expected"] + 0.01:
        result["reason"] = "receiver did not distinguish loss from forwarded PCM"
        return result
    result["passed"] = True
    return result


def recovery_match(following, missing, records, gain, delayed=False):
    """Match adjacent receiver PCM to the forwarded recovery or its 16-sample fade."""
    result = {"passed": False, "matched": None, "receiver_frames": 0}
    if following is None:
        result["reason"] = "following PCM unavailable"
        return result
    if missing is None or missing.get("receiver_timestamp_ns") is None:
        result["reason"] = "missing receiver frame unavailable"
        return result
    positions = following["positions"]
    result.update(sequence=following["sequence"], positions=positions,
                  input_samples=following["samples"])
    expected = {"ordinary": [[value * gain[channel] for value in values]
                             for channel, values in enumerate(following["samples"])],
                "fade": faded(following["samples"], positions, following["size"], gain)}
    result.update(expected=expected)
    start = missing["receiver_timestamp_ns"] + 1
    candidates = [record for record in records if start <= record["timestamp_ns"] <=
                  missing["receiver_timestamp_ns"] + (30_000_000 if delayed else 6_000_000) and
                  record.get("positions") == positions and record.get("samples") is not None and
                  (delayed or missing.get("receiver_sequence") is None or record.get("sequence") ==
                   (missing["receiver_sequence"] + 1) % 256)]
    result["receiver_frames"] = len(candidates)
    if not candidates:
        result["reason"] = "no adjacent receiver PCM after the missing frame"
        return result
    for record in candidates:
        errors = {label: distance(record["samples"], values) for label, values in expected.items()}
        if "expected_distance" not in result or min(errors.values()) < result["expected_distance"]:
            result.update(expected_distance=min(errors.values()),
                          distances=errors, matched=min(errors, key=errors.get),
                          receiver_timestamp_ns=record["timestamp_ns"],
                          receiver_samples=record["samples"],
                          receiver_sequence=record.get("sequence"))
    preceding = [record for record in records if missing["receiver_timestamp_ns"] <=
                 record["timestamp_ns"] < result["receiver_timestamp_ns"] and
                 record.get("positions") == positions and record.get("samples") is not None]
    if preceding:
        record = preceding[-1]
        result["preceding_receiver"] = {key: record.get(key) for key in
                                        ("timestamp_ns", "sequence", "samples", "peak")}
    if result["expected_distance"] > 0.01 or abs(result["distances"]["ordinary"] -
                                                result["distances"]["fade"]) < 0.01:
        result["reason"] = "receiver did not distinguish ordinary recovery from a fade"
        return result
    result["passed"] = True
    return result


def recovery_expected(name, pre_fade, missing, recovery, delayed):
    """Classify recovery against the selected revision and missing-frame look-ahead."""
    if not missing["passed"] or not recovery["passed"]:
        return None
    if name == "main" or pre_fade:
        return recovery["matched"] == "ordinary"
    if delayed and recovery["matched"] == "fade":
        return True
    if missing["matched"] == "interpolation":
        return recovery["matched"] == "ordinary"
    if missing["matched"] == "interpolation_zero":
        return recovery["matched"] == "fade"
    return None


def echo_gain(records, timestamp, peaks):
    """Estimate each echo gain from the strongest nearby ordinary frames."""
    gain = [1] * len(peaks)
    for channel, peak in enumerate(peaks):
        if peak > 0.05:
            nearby = [record["peak"][channel] for record in records
                      if abs(record["timestamp_ns"] - timestamp) <= 30_000_000 and
                      record["peak"][channel] > 0.05]
            if nearby:
                strongest = [value for value in nearby if value >= max(nearby) * 0.95]
                gain[channel] = statistics.median(strongest) / peak
    return gain


def silent_window(records, start, end, minimum=4):
    """Find consecutive silent stereo frames in a bounded post-drop window."""
    best = 0
    current = 0
    for record in records:
        if start <= record["timestamp_ns"] <= end:
            if len(record["peak"]) in (1, 2) and max(record["peak"]) < 0.01:
                current += 1
                best = max(best, current)
            else:
                current = 0
    return best >= minimum, best


class LossSession(smoke.SmokeSession):  # pylint: disable=too-many-instance-attributes
    """Reuse the real smoke pair, replacing only its forwarding policy."""

    def __init__(self, name, binary, directory, args, environment):  # pylint: disable=too-many-arguments,too-many-positional-arguments
        super().__init__(name, binary, directory, args, environment)
        directions = (() if args.direction == "none" else
                      DIRECTIONS if args.direction == "both" else (args.direction,))
        self.schedule = LossSchedule(directions, args.schedule, args.mode)
        self.loss_log = None
        self.events = []
        self.echo = []
        self.audio_samples = {direction: {} for direction in DIRECTIONS}
        self.single_targets = {direction: {value for group in args.schedule for value in group
                                           if len(group) < 4 or
                                           getattr(args, "matrix", False)}
                               for direction in directions}
        self.echo_until = 0
        self.pending = []
        self.delay_next = {}
        self.measured = False
        self.measured_start = self.measured_end = None

    def jack_command(self, jack_name):
        """Capture per-callback signal levels when checking client receive loss."""
        command = super().jack_command(jack_name)
        return command if "--frames" in command else command + ["--frames"]

    def audio_record(self, data, direction, decision, index):
        """Retain selected PCM and neighbouring frames, and observe server echo before loss."""
        targets = self.single_targets.get(direction, set())
        timestamp = decision["timestamp_ns"]
        sequence = decision.get("sequences", [decision["sequence"]])[index]
        if (sequence in targets or  # pylint: disable=too-many-boolean-expressions
                any((target - sequence) % 256 in (1, 255) or
                    (getattr(self.args, "matrix", False) and (target - sequence) % 256 == 254)
                    for target in targets) or
                (getattr(self.args, "recording", False) and not targets and self.schedule.armed
                 and direction == "client_to_server" and len(self.audio_samples[direction]) < 3)):
            positions = sample_positions(self.transport["samples"])
            base = self.transport["base_size"]
            record = {"sequence": sequence, "positions": positions,
                      "size": self.transport["samples"],
                      "samples": raw_samples(data, self.transport, index, positions),
                      "peak": smoke.signal(data[index * base:(index + 1) * base - 1],
                                           self.transport["channels"])["peak"],
                      "available": decision["action"] == "forward", "timestamp_ns": timestamp}
            if getattr(self.args, "matrix", False):
                pcm = data[index * base:(index + 1) * base - self.transport["flags"]]
                record["pcm"] = list(struct.unpack("=" + "h" * (len(pcm) // 2), pcm))
            self.audio_samples[direction].setdefault(sequence, []).append(record)
        if (decision["action"] == "drop" and direction == "client_to_server" and
                sequence in targets):
            self.echo_until = max(self.echo_until, timestamp + RECEIVER_WINDOW_NS)
        if direction == "server_to_client" and self.schedule.armed:
            base = self.transport["base_size"]
            peak = smoke.signal(data[index * base:(index + 1) * base - 1],
                                self.transport["channels"])["peak"]
            record = {"timestamp_ns": timestamp, "sequence": sequence, "peak": peak}
            if timestamp <= self.echo_until:
                positions = sample_positions(self.transport["samples"])
                record.update(positions=positions,
                              samples=raw_samples(data, self.transport, index, positions))
            self.echo.append(record)

    def receive_timeout(self):
        """Flush any delayed recovery frame on time, without delaying control traffic."""
        now = time.monotonic_ns()
        while self.pending and self.pending[0][0] <= now:
            _, data, direction, packet_log = self.pending.pop(0)
            super().forward(data, direction, packet_log)
            self.loss_log.write(json.dumps({"action": "forwarded-delayed", "direction": direction,
                                            "timestamp_ns": time.monotonic_ns(),
                                            "sequence": data[-1] if self.transport["flags"]
                                            else None})
                                + "\n")
        return min(0.1, max(0, (self.pending[0][0] - time.monotonic_ns()) / 1_000_000_000)) \
            if self.pending else 0.1

    def delay_audio(self, data, direction, packet_log, decision):
        """Hold subsequent audio in order after the first delayed recovery frame."""
        if not self.transport["flags"]:
            return False
        for sequence in decision.get("sequences", [decision["sequence"]]):
            if self.delay_next.pop((direction, sequence), False):
                self.delay_next[(direction, None)] = True
                self.loss_log.write(json.dumps({"action": "delayed", "direction": direction,
                                                "sequence": sequence,
                                                "delay_ms": self.args.delay_next,
                                                "deadline_ns": time.monotonic_ns() +
                                                self.args.delay_next * 1_000_000}) + "\n")
        if not self.delay_next.get((direction, None), False):
            return False
        deadline = time.monotonic_ns() + self.args.delay_next * 1_000_000
        self.pending.append((deadline, data, direction, packet_log))
        self.pending.sort(key=lambda entry: entry[0])
        return True

    def forward(self, data, direction, packet_log):
        """Forward control unchanged and log every decision, including dropped audio."""
        decision = self.schedule.decide(data, direction, self.transport)
        decision["schedule_id"] = self.args.schedule_id
        self.events.append(decision)
        if decision["kind"] == "audio" and self.transport["flags"]:
            sequences = decision.get("sequences", [decision["sequence"]])
            for index in range(len(sequences)):
                self.audio_record(data, direction, decision, index)
                if index == len(sequences) - 1 and self.schedule.armed:
                    if direction == "server_to_client":
                        decision["peak"] = self.echo[-1]["peak"]
                    else:
                        base = self.transport["base_size"]
                        decision["peak"] = smoke.signal(data[-base:-1],
                                                        self.transport["channels"])["peak"]
        elif decision["kind"] == "audio" and self.schedule.armed:
            base = self.transport["base_size"]
            decision["peak"] = smoke.signal(data[-base:], self.transport["channels"])["peak"]
        self.loss_log.write(json.dumps(decision) + "\n")
        if decision["action"] == "drop":
            if getattr(self.args, "delay_next", 0):
                for sequence in decision["selected"]:
                    self.delay_next[(direction, (sequence + 1) % 256)] = True
            return
        if decision["kind"] == "audio" and self.delay_audio(data, direction, packet_log, decision):
            return
        super().forward(data, direction, packet_log)

    def end_measurement(self):
        """Sample the last measured instant before recording the end boundary."""
        if self.sampler:
            self.sampler.sample(self.processes, force=True)
        self.measured = False
        self.measured_end = time.monotonic_ns()

    def run(self, stack, packet_log):
        """Wait for raw and JACK, warm up, then exercise the fixed schedule."""
        self.start(stack, packet_log)
        self.wait_connected(packet_log)
        self.observe_for(packet_log, self.args.warmup)
        self.schedule.arm()
        self.measured = True
        self.measured_start = time.monotonic_ns()
        if self.sampler:
            self.sampler.sample(self.processes, force=True)
        self.loss_log.write(json.dumps({"armed": True, "timestamp_ns": time.monotonic_ns(),
                                        "directions": self.schedule.directions,
                                        "groups": self.schedule.groups,
                                        "action": "arm" if self.schedule.groups
                                        else "no-selection",
                                        "schedule_id": self.args.schedule_id}) + "\n")
        self.observe_for(packet_log, self.args.duration)
        self.end_measurement()
        last = max((event["timestamp_ns"] for event in self.events
                    if event.get("action") == "drop"), default=None)
        while last is not None:
            remaining = (last + RECEIVER_WINDOW_NS - time.monotonic_ns()) / 1_000_000_000
            if remaining <= 0:
                break
            self.observe_for(packet_log, remaining)
            latest = max(event["timestamp_ns"] for event in self.events
                         if event.get("action") == "drop")
            if latest == last:
                break
            last = latest
        return {name: direction.summary() for name, direction in self.directions.items()}

    def single_verification(self, direction, sequence, timestamp, frames, group_context=None):  # pylint: disable=too-many-arguments,too-many-positional-arguments,too-many-locals
        """Verify a single selected loss against receiver PCM."""
        audio = self.audio_samples[direction]
        selected = next((record for record in audio.get(sequence, [])
                         if record["timestamp_ns"] == timestamp), None)
        if selected is None:
            return {"sequence": sequence, "passed": False, "matched": None,
                    "reason": "selected PCM unavailable"}
        previous = next((record for record in reversed(audio.get((sequence - 1) % 256, []))
                         if timestamp - SINGLE_WINDOW_NS <= record["timestamp_ns"] < timestamp),
                        None)
        following = next((record for record in audio.get((sequence + 1) % 256, [])
                          if timestamp < record["timestamp_ns"] <= timestamp + SINGLE_WINDOW_NS),
                         None)
        previous = previous if previous and previous["available"] else None
        following = following if following and following["available"] else None
        if group_context is not None:
            previous = group_context["previous"]
            if group_context["following_selected"]:
                following = None
        records = self.echo if direction == "client_to_server" else frames
        gain = [1] * self.transport["channels"]
        if direction == "client_to_server":
            gain = echo_gain(records, timestamp, selected["peak"])
        endpoint = "server" if direction == "client_to_server" else "client"
        name = getattr(self.args, "pair_names", {}).get(endpoint, self.name)
        result = receiver_match(selected, previous, following, records, gain, name)
        result["gain"] = gain
        result["receiver"] = ("server echo before reverse loss" if direction == "client_to_server"
                              else "client JACK output")
        recovery = recovery_match(following, result, records, gain,
                                  getattr(self.args, "delay_next", 0) > 0)
        result["recovery"] = recovery
        recovery["expected_for_revision"] = recovery_expected(
            name, getattr(self.args, "pre_fade", False), result, recovery,
            getattr(self.args, "delay_next", 0) > 0)
        if recovery["expected_for_revision"] is False:
            result["passed"] = False
            result["reason"] = "recovery did not match the revision's expected behaviour"
        if not recovery["passed"] and len(self.schedule.groups) == 1 and group_context is None:
            result["passed"] = False
            result["reason"] = recovery["reason"]
        return result

    def group_verification(self, direction, index, frames, result):  # pylint: disable=too-many-locals,too-many-branches,too-many-statements
        """Verify a schedule group, including multiple groups in one datagram."""
        group = self.schedule.groups[index]
        events = [event for event in self.events if event.get("direction") == direction]
        dropped = [event for event in events if event["action"] == "drop" and
                   index in event.get("groups", [event.get("group")])]
        if not dropped:
            return
        selected = [value for value in group
                    if any(value in event["selected"] for event in dropped)]
        key = f"{direction}/{index}"
        result["groups"][key] = {"selected": selected, "expected": group}
        start = min(event["timestamp_ns"] for event in dropped)
        records = self.echo if direction == "client_to_server" else frames
        if getattr(self.args, "matrix", False):
            checks = {}
            group_previous = None
            for sequence in group:
                event = next((event for event in dropped if sequence in event["selected"]), None)
                if event is None:
                    checks[str(sequence)] = {"sequence": sequence, "passed": False,
                                             "reason": "selected datagram unavailable"}
                    continue
                context = {"previous": group_previous,
                           "following_selected": (sequence + 1) % 256 in group}
                if sequence == group[0]:
                    audio = self.audio_samples[direction]
                    context["previous"] = next((record for record in reversed(
                        audio.get((sequence - 1) % 256, [])) if record["available"] and
                        event["timestamp_ns"] - SINGLE_WINDOW_NS <= record["timestamp_ns"] <
                        event["timestamp_ns"]), None)
                check = self.single_verification(direction, sequence, event["timestamp_ns"],
                                                 frames, context)
                if sequence == group[0] and len(group) == 1:
                    checks[str(sequence)] = check
                    group_previous = None
                    continue
                if len(group) > 1:
                    check["following_selected"] = (sequence + 1) % 256 in group
                    check["recovery"] = {"sequence": (group[-1] + 1) % 256,
                                         "verified": False,
                                         "reason": "group recovery checked separately"}
                    check["passed"] = check.get("matched") is not None and (
                        check.get("expected_distance", math.inf) <= 0.01) and (
                            check.get("normal_distance", 0) >= check["expected_distance"] + 0.01)
                    if check["passed"]:
                        check["reason"] = None
                        predicted = check.get("expected", {}).get(check["matched"])
                        if predicted:
                            group_previous = {"samples": predicted}
                checks[str(sequence)] = check
                if not check["passed"]:
                    result["failures"].append(f"receiver frame {direction}/{sequence} unverified: "
                                               + str(check.get("reason")))
            result["receiver_checks"][key] = checks[str(group[0])] if len(group) == 1 else checks
            if len(group) == 1:
                check = checks[str(group[0])]
                if not check.get("recovery", {}).get("passed"):
                    check["passed"] = False
                    check["reason"] = check.get("recovery", {}).get("reason")
                result["endpoint_silence"][key] = {"passed": checks[str(group[0])]["passed"],
                                                   "heuristic": False}
                return
            final = group[-1]
            final_check = checks.get(str(final), {})
            following = (final + 1) % 256
            audio = self.audio_samples[direction].get(following, [])
            last_time = max(event["timestamp_ns"] for event in dropped)
            recovery_input = next((record for record in audio if record["available"] and
                                   last_time < record["timestamp_ns"] <=
                                   last_time + SINGLE_WINDOW_NS), None)
            if final_check.get("receiver_timestamp_ns") and recovery_input:
                gain = final_check.get("gain", [1] * self.transport["channels"])
                recovery = recovery_match(recovery_input, final_check, records, gain,
                                          getattr(self.args, "delay_next", 0) > 0)
                endpoint = "server" if direction == "client_to_server" else "client"
                name = getattr(self.args, "pair_names", {}).get(endpoint, self.name)
                recovery["expected_for_revision"] = recovery_expected(
                    name, getattr(self.args, "pre_fade", False), final_check, recovery,
                    getattr(self.args, "delay_next", 0) > 0)
                if recovery["expected_for_revision"] is False:
                    recovery["passed"] = False
                recovery["verified"] = recovery["passed"]
                final_check["recovery"] = recovery
                if not recovery["passed"]:
                    result["failures"].append(f"group recovery {direction}/{final} unverified: "
                                               + str(recovery.get("reason")))
            else:
                result["failures"].append(f"group recovery {direction}/{final} unverified")
            if not final_check.get("recovery", {}).get("passed"):
                final_check["passed"] = False
            result["groups"][key].update(final_missing=final, first_present=following,
                                          recovery=final_check["recovery"])
            result["endpoint_silence"][key] = {"passed": all(item["passed"]
                                                              for item in checks.values()),
                                               "receiver": "server echo before reverse loss"
                                               if direction == "client_to_server"
                                               else "client JACK output",
                                               "heuristic": False}
            return
        silence = silent_window(records, start, max(event["timestamp_ns"] for event in dropped) +
                                RECEIVER_WINDOW_NS, min(4, len(group)))
        result["endpoint_silence"][key] = {
            "passed": silence[0], "consecutive_silent_frames": silence[1],
            "receiver": "server echo before reverse loss" if direction == "client_to_server"
                        else "client JACK output"}
        if len(group) < 4:
            first = next(event for event in dropped if group[0] in event["selected"])
            check = self.single_verification(direction, group[0], first["timestamp_ns"], frames)
            result["receiver_checks"][key] = check
            result["endpoint_silence"][key]["passed"] = check["passed"]

    def verification(self):  # pylint: disable=too-many-branches
        """Verify selected frames and receive-side evidence independently of forwarding."""
        result = {"missing": self.schedule.missing(), "dropped": {}, "forwarded": {},
                  "controls": {}, "groups": {}, "endpoint_silence": {}, "receiver_checks": {},
                  "selected": {}, "expected": {direction: sum(map(len, self.schedule.groups))
                                                for direction in self.schedule.directions},
                  "failures": []}
        frames = capture_frames(self.directory / "jack.log", self.transport["channels"])
        jack_log = self.directory / "jack.log"
        if jack_log.exists() and "JACK frame capture overflow" in jack_log.read_text():
            result["failures"].append("JACK frame capture overflow")
        if frames and any(second["index"] != first["index"] + 1
                          for first, second in zip(frames, frames[1:])):
            result["failures"].append("JACK frame capture has gaps")
        for direction in DIRECTIONS:
            events = [event for event in self.events if event.get("direction") == direction]
            result["dropped"][direction] = sum(event["action"] == "drop" for event in events)
            result["forwarded"][direction] = sum(event["action"] == "forward" for event in events)
            result["selected"][direction] = sum(len(event.get("selected", [])) for event in events)
            result["controls"][direction] = sum(event.get("kind") == "control" and
                                                event["action"] == "forward"
                                                for event in events)
            if direction not in self.schedule.directions:
                continue
            for index in range(len(self.schedule.groups)):
                self.group_verification(direction, index, frames, result)
        if result["missing"]:
            result["failures"].append("scheduled packets did not arrive: " +
                                      str(result["missing"]))
        for direction in self.schedule.directions:
            expected = sum(map(len, self.schedule.groups))
            if result["selected"][direction] != expected:
                result["failures"].append("wrong number of drops: " + direction)
        if any(result["controls"][direction] == 0 for direction in DIRECTIONS):
            result["failures"].append("did not observe forwarded control in both directions")
        if any(not result["endpoint_silence"][f"{direction}/{index}"]["passed"]
               for direction in self.schedule.directions
               for index, group in enumerate(self.schedule.groups) if len(group) >= 4
               and f"{direction}/{index}" in result["endpoint_silence"]):
            result["failures"].append("selected loss did not produce silence at the receiver")
        if any(not (item["passed"] if "passed" in item else
                    all(check["passed"] for check in item.values()))
               for item in result["receiver_checks"].values()):
            result["failures"].append("selected loss was not distinguished at the receiver")
        if len(result["endpoint_silence"]) != (len(self.schedule.directions) *
                                               len(self.schedule.groups)):
            result["failures"].append("not all loss groups were verified at the receiver")
        result["passed"] = not result["failures"]
        return result


def run_pair(name, binary, directory, args, environment):
    """Run a pair and retain logs and status even if verification fails."""
    directory.mkdir(parents=True)
    session = LossSession(name, binary, directory, args, environment)
    result = {"started": build.utc_now(), "binary": str(binary), "status": "running"}
    with (directory / "packets.jsonl").open("w") as packet_log, \
         (directory / "loss.jsonl").open("w") as loss_log, ExitStack() as stack:
        session.loss_log = loss_log
        try:
            result["directions"] = session.run(stack, packet_log)
            result["jack"] = smoke.jack_stats(directory / "jack.log")
            result["transport"] = session.transport
            result["raw_supported"] = session.raw_supported
            result["client_id"] = session.client_id
            if not smoke.valid_jack(result["jack"], getattr(args, "frame_samples", 64)):
                raise ValueError("JACK buffer or captured signal did not match")
            for direction in result["directions"].values():
                if (direction["packets"] < 20 or direction["signal_packets"] < 20 or
                        any(value < 0.12 for value in direction["peak"])):
                    raise ValueError("raw audio or known stereo signal missing in a direction")
            result["verification"] = session.verification()
            if not result["verification"]["passed"]:
                raise ValueError("; ".join(result["verification"]["failures"]))
            result["status"] = "passed"
        except (OSError, ValueError) as error:
            result.update(status="failed", error=str(error), transport=session.transport,
                          raw_supported=session.raw_supported, client_id=session.client_id,
                          jack=smoke.jack_stats(directory / "jack.log"),
                          directions={key: value.summary()
                                      for key, value in session.directions.items()})
        finally:
            smoke.finish_running_pair(directory, session, result)
    smoke.finish_pair(directory, session, result)
    return result


def loss(args, environment):
    """Run both clean pairs sequentially, retaining one evidence directory."""
    manifest = build.read_json(build.run_path(args.build_id) / "manifest.json")
    if manifest["status"] != "passed":
        raise ValueError("build did not pass: " + manifest["status"])
    status = {"run_id": args.run_id, "build_id": args.build_id, "step": 3,
              "started": build.utc_now(), "revisions": manifest["revisions"],
              "merge_base": manifest["merge_base"], "platform": platform.platform(),
              "timeout": args.timeout, "warmup": args.warmup, "duration": args.duration,
              "schedule_id": args.schedule_id, "groups": args.schedule,
              "direction": args.direction, "mode": args.mode,
              "pre_fade": args.pre_fade, "jitter": args.jitter, "delay_next_ms": args.delay_next,
              "sessions": {}}
    smoke.run_pairs(args, environment, status, run_pair)


def main():
    """Run against an existing JACK instance or a private dummy PipeWire."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-id", type=build.build_id, required=True)
    parser.add_argument("--run-id", type=build.build_id, required=True)
    smoke.instrumented_argument(parser)
    parser.add_argument("--probe-mode", choices=("disabled", "probe-only", "record"))
    parser.add_argument("--server-fast", action="store_true")
    parser.add_argument("--server-threads", action="store_true")
    parser.add_argument("--direction", choices=(*DIRECTIONS, "both"), default="both")
    parser.add_argument("--schedule", type=parse_schedule, default=DEFAULT_SCHEDULE,
                        help="inclusive comma-separated 0-255 values/ranges; wrap e.g. 252-3")
    parser.add_argument("--schedule-id", default="step3-wrap-and-burst")
    parser.add_argument("--pre-fade", action="store_true",
                        help="label an explicitly selected historical branch as un-faded")
    parser.add_argument("--jitter", type=int, choices=range(1, 21),
                        help="override client and server jitter blocks (default: 10)")
    parser.add_argument("--delay-next", type=int, default=0,
                        help="delay subsequent audio in order after a drop, in milliseconds")
    parser.add_argument("--mode", choices=("sequence", "observed-order"), default="sequence",
                        help="observed-order explicitly selects counterless raw audio only")
    parser.add_argument("--client-prefix", default="", help="e.g. 'pw-jack -p 64'")
    parser.add_argument("--timeout", type=float, default=15)
    parser.add_argument("--warmup", type=float, default=2)
    parser.add_argument("--duration", type=float, default=2)
    parser.add_argument("--dummy-pipewire", action="store_true")
    parser.add_argument("--pipewire-config", default="/usr/share/pipewire/pipewire.conf")
    args = parser.parse_args()
    try:
        if args.timeout <= 0 or args.warmup <= 0 or args.duration <= 0:
            raise ValueError("timeout, warmup and duration must be positive")
        if args.delay_next < 0:
            raise ValueError("delay-next must not be negative")
        if args.mode == "observed-order":
            raise ValueError("observed-order is a unit-tested legacy fallback; "
                             "real endpoint verification requires negotiated sequence numbers")
        smoke.run_audio(args, loss, Path(__file__).resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
