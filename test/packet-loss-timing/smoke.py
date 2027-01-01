#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Run the no-loss raw-audio smoke test with a real Jamulus client and server."""

import argparse
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import platform
import select
import shlex
import socket
import struct
import subprocess
import sys
import time

import build


FREQUENCIES = (440, 660)
AMPLITUDES = (0.25, 0.20)
SAMPLE_RATE = 48000
CLIENT_INI = """<client>
 <audioquality>3</audioquality>
 <audiochannels>2</audiochannels>
 <enableopussmall>1</enableopussmall>
 <prefsndcrdbufidx>1</prefsndcrdbufidx>
 <autojitbuf>0</autojitbuf>
 <jitbuf>10</jitbuf>
 <jitbufserver>10</jitbufserver>
</client>
"""


def crc(data):
    """Compute Jamulus's inverted 16-bit CRC."""
    state = 0xffffffff
    for byte in data:
        for bit in range(7, -1, -1):
            state <<= 1
            if state & 0x10000:
                state |= 1
            if byte & (1 << bit):
                state ^= 1
            if state & 1:
                state ^= 0x1020
        state &= 0xffffffff
    return (~state) & 0xffff


def protocol(data):
    """Decode and validate a protocol frame; return None for audio or invalid data."""
    if len(data) < 9 or data[:2] != b"\0\0":
        return None
    message_id, counter, length = struct.unpack("<HBH", data[2:7])
    if len(data) != 9 + length or crc(data[:-2]) != int.from_bytes(data[-2:], "little"):
        return None
    return message_id, counter, data[7:-2]


def properties(body):
    """Decode the transport properties body, refusing malformed input."""
    if len(body) != 19:
        raise ValueError("invalid transport properties length: " + str(len(body)))
    size, factor, channels, rate, codec, flags, argument = struct.unpack("<IHBIHHI", body)
    if factor not in (1, 2, 4) or channels not in (1, 2) or codec not in (2, 3):
        raise ValueError(f"unsupported transport properties: {factor}, {channels}, {codec}")
    if flags not in (0, 1):
        raise ValueError(f"unsupported transport flags: {flags}")
    return {"base_size": size, "factor": factor, "channels": channels, "sample_rate": rate,
            "codec": codec, "flags": flags, "argument": argument,
            "samples": 64 if codec == 3 else 128}


def signal(data, channels):
    """Decode native-endian stereo PCM and return per-channel energy and peak."""
    samples = struct.unpack("=" + "h" * (len(data) // 2), data)
    result = {"peak": [], "rms": [], "samples": []}
    for channel in range(channels):
        values = [value / 32768 for value in samples[channel::channels]]
        result["samples"].append(values)
        result["peak"].append(max(map(abs, values), default=0))
        result["rms"].append(math.sqrt(sum(value * value for value in values) / len(values)))
    return result


def tone(values, frequency):
    """Fit a sine and cosine to a sample window without assuming its phase."""
    sine = cosine = sine_square = cosine_square = cross = sine_value = cosine_value = 0
    for index, value in enumerate(values):
        angle = 2 * math.pi * frequency * index / SAMPLE_RATE
        sine, cosine = math.sin(angle), math.cos(angle)
        sine_square += sine * sine
        cosine_square += cosine * cosine
        cross += sine * cosine
        sine_value += value * sine
        cosine_value += value * cosine
    determinant = sine_square * cosine_square - cross * cross
    if determinant <= 0:
        return 0
    return math.hypot((sine_value * cosine_square - cosine_value * cross) / determinant,
                      (cosine_value * sine_square - sine_value * cross) / determinant)


class Direction:  # pylint: disable=too-many-instance-attributes
    """Observe one direction without altering any forwarded datagram."""

    def __init__(self):
        self.count = 0
        self.signal_packets = 0
        self.peak = []
        self.squares = []
        self.tone = []
        self.window = []
        self.previous = None
        self.gaps = 0
        self.other_sizes = {}
        self.counter_packets = 0

    def observe(self, data, transport):
        """Record raw PCM, excluding the optional sequence byte."""
        size = transport["base_size"] * transport["factor"]
        if len(data) != size:
            self.other_sizes[len(data)] = self.other_sizes.get(len(data), 0) + 1
            return None
        pcm_size = transport["samples"] * transport["channels"] * 2
        if transport["base_size"] != pcm_size + transport["flags"]:
            return None
        if not self.peak:
            self.peak = [0] * transport["channels"]
            self.squares = [0] * transport["channels"]
            self.tone = [0] * transport["channels"]
            self.window = [[] for _ in range(transport["channels"])]
        block = data[-transport["base_size"]:]
        counter = block[-1] if transport["flags"] else None
        pcm = block[:-1] if transport["flags"] else block
        values = signal(pcm, transport["channels"])
        self.count += 1
        if counter is not None:
            self.counter_packets += 1
            if self.previous is not None and counter != (self.previous + 1) % 256:
                self.gaps += 1
                self.window = [[] for _ in range(transport["channels"])]
            self.previous = counter
        for channel in range(transport["channels"]):
            self.peak[channel] = max(self.peak[channel], values["peak"][channel])
            self.squares[channel] += values["rms"][channel] ** 2
            self.window[channel].extend(values["samples"][channel])
            if len(self.window[channel]) >= 256:
                self.tone[channel] = max(self.tone[channel],
                                         tone(self.window[channel][-256:], FREQUENCIES[channel]))
                self.window[channel] = self.window[channel][-256:]
        if all(peak > 0.05 for peak in values["peak"]):
            self.signal_packets += 1
        return {"sequence": counter, "length": len(data), "peak": values["peak"],
                "rms": values["rms"]}

    def summary(self):
        """Return measured evidence for the direction."""
        return {"packets": self.count, "signal_packets": self.signal_packets, "peak": self.peak,
                "rms": ([math.sqrt(square / self.count) for square in self.squares]
                        if self.count else [0] * (len(self.squares) or 2)),
                "tone_amplitude": self.tone, "sequence_gaps": self.gaps,
                "counter_packets": self.counter_packets, "other_sizes": self.other_sizes}


def udp_socket():
    """Bind an unprivileged IPv4 loopback socket and return it."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    return sock


def launch(command, log, environment):
    """Launch and log a process, retaining its command."""
    output = log.open("w")
    try:
        output.write("+ " + shlex.join(map(str, command)) + "\n")
        output.flush()
        # The caller's ExitStack owns this process and its output.
        process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT,  # pylint: disable=consider-using-with
                                   env=environment)
    except OSError:
        output.close()
        raise
    return process, output


def jack_stats(log):
    """Read the last available JACK report without requiring a process restart."""
    if not log.exists():
        return {}
    text = log.read_text()
    stats = [line for line in text.splitlines() if line.startswith("stats ")]
    if not stats:
        return {}
    fields = dict(field.split("=", 1) for field in stats[-1].split()[1:])
    result = {key: float(value) for key, value in fields.items()}
    for key in ("left_window_rms", "right_window_rms"):
        result[key] = max(float(dict(field.split("=", 1) for field in line.split()[1:])
                                .get(key, "0")) for line in stats)
    return result


def valid_direction(data):
    """Require raw packets and a known, non-silent transmitted signal."""
    return (data["packets"] >= 20 and data["signal_packets"] >= 20 and
            all(value >= 0.12 for value in data["peak"]) and
            all(value >= 0.08 for value in data["rms"]) and
            all(value >= 0.10 for value in data["tone_amplitude"]) and
            data["sequence_gaps"] == 0 and data.get("counter_packets", 0) >= 20)


def valid_jack(stats, samples=64):
    """Require measured JACK buffer size and non-silent output."""
    return (stats.get("size") == samples and stats.get("frames", 0) >= 20 and
            all(stats.get(key, 0) >= 0.12 for key in ("left_peak", "right_peak")) and
            all(stats.get(key, 0) >= 0.08 for key in ("left_window_rms", "right_window_rms")))


def valid_matrix_jack(stats, samples, channels):
    """Validate only transmitted channels, including mono's left JACK port."""
    keys = ("left", "right")[:channels]
    return (stats.get("size") == samples and stats.get("frames", 0) >= 20 and
            all(stats.get(key + "_peak", 0) >= 0.12 for key in keys) and
            all(stats.get(key + "_window_rms", 0) >= 0.08 for key in keys))


def client_ini(jitter, samples=64, channels=2):
    """Select the raw frame, channels and optional jitter without changing defaults."""
    config = CLIENT_INI
    if samples != 64:
        config = config.replace("<prefsndcrdbufidx>1</prefsndcrdbufidx>",
                                "<prefsndcrdbufidx>2</prefsndcrdbufidx>")
    if channels != 2:
        config = config.replace("<audiochannels>2</audiochannels>",
                                "<audiochannels>0</audiochannels>")
    if jitter is not None:
        for name in ("jitbuf", "jitbufserver"):
            config = config.replace(f"<{name}>10</{name}>", f"<{name}>{jitter}</{name}>")
    return config


class SmokeSession:  # pylint: disable=too-many-instance-attributes
    """Manage a single real client/server pair and a forwarding-only observer."""

    def __init__(self, name, binary, directory, args, environment):  # pylint: disable=too-many-arguments,too-many-positional-arguments
        self.name = name
        self.binary = binary
        self.directory = directory
        self.args = args
        self.environment = environment
        self.binaries = getattr(args, "binary_paths", {})
        self.sampler = None
        self.front = None
        self.back = None
        self.client = None
        self.server = None
        self.transport = None
        self.raw_supported = False
        self.client_id = None
        self.directions = {"client_to_server": Direction(), "server_to_client": Direction()}
        self.commands = {}
        self.processes = {}

    def start(self, stack, packet_log):
        """Launch the server, JACK generator/capture and real client."""
        self.front = stack.enter_context(udp_socket())
        self.back = stack.enter_context(udp_socket())
        self.server = ("127.0.0.1", build.available_port())
        self.front.setblocking(False)
        self.back.setblocking(False)
        ini = self.directory / "client.ini"
        ini.write_text(client_ini(getattr(self.args, "jitter", None),
                                  getattr(self.args, "frame_samples", 64),
                                  getattr(self.args, "channels", 2)))
        jack_name = "Jamulus smoke-" + self.name
        commands = {
            "server": [str(self.binaries.get("server", self.binary)), "-s", "-n", "--noipv6",
                       "--serverbindip4",
                       "127.0.0.1", "-p", str(self.server[1])],
            "jack": self.jack_command(jack_name),
            "client": shlex.split(self.args.client_prefix) +
                      [str(self.binaries.get("client", self.binary)), "-n", "-j",
                       "--clientname", "smoke-" + self.name,
                       "-i", str(ini), "-p", "0", "-c",
                       f"127.0.0.1:{self.front.getsockname()[1]}"],
        }
        if getattr(self.args, "recording", False):
            recording = self.directory / "recording"
            recording.mkdir()
            commands["server"].extend(["-R", str(recording)])
        if getattr(self.args, "server_fast", False):
            commands["server"].append("-F")
        if getattr(self.args, "server_threads", False):
            commands["server"].append("-T")
        if getattr(self.args, "clients", 1) > 10:
            commands["server"].extend(["-u", str(self.args.clients)])
        for name, command in commands.items():
            self.commands[name] = command
            log = self.directory / (name + ".log")
            environment = self.environment.copy()
            probe_mode = getattr(self.args, "probe_mode", None)
            if probe_mode is not None and name in ("client", "server"):
                environment["JAMULUS_PACKET_LOSS_PROBE"] = probe_mode
                environment["JAMULUS_PACKET_LOSS_PROBE_OUTPUT"] = str(self.directory /
                                                                       (name + "-timing.jsonl"))
            process, output = launch(command, log, environment)
            stack.callback(output.close)
            stack.callback(build.stop_process, process)
            self.processes[name] = process
        return packet_log

    def jack_command(self, jack_name):
        """Return the JACK generator/capture command."""
        command = [str(self.directory.parent / "smoke_jack"), jack_name]
        if getattr(self.args, "jack_frames", False):
            command.append("--frames")
        if getattr(self.args, "jack_client", None):
            command.extend(["--name", self.args.jack_client])
        return command

    def receive(self, packet_log):
        """Forward all datagrams unchanged and inspect validated protocol and raw audio."""
        if self.sampler:
            self.sampler.sample(self.processes)
        for sock in select.select([self.front, self.back], [], [], self.receive_timeout())[0]:
            data, address = sock.recvfrom(65535)
            if sock is self.front:
                if self.client is None:
                    self.client = address
                if address != self.client:
                    raise ValueError(f"unexpected client address: {address}")
                direction = "client_to_server"
            else:
                if address != self.server:
                    raise ValueError(f"unexpected server address: {address}")
                if self.client is None:
                    raise ValueError("server replied before the client sent a datagram")
                direction = "server_to_client"
            self.forward(data, direction, packet_log)

    def receive_timeout(self):
        """Return the maximum wait before the observer must run again."""
        return 0.1

    def forward(self, data, direction, packet_log):
        """Send a datagram to its endpoint and inspect it."""
        if direction == "client_to_server":
            self.back.sendto(data, self.server)
        else:
            self.front.sendto(data, self.client)
        self.inspect(data, direction, packet_log)

    def inspect(self, data, direction, packet_log):
        """Classify a forwarded datagram and retain its observed properties."""
        message = protocol(data)
        if message is not None:
            message_id, counter, body = message
            packet_log.write(json.dumps({"direction": direction, "message": message_id,
                                         "counter": counter, "length": len(body)}) + "\n")
            if direction == "server_to_client" and message_id == 36:
                if body:
                    raise ValueError("raw support message had unexpected data")
                self.raw_supported = True
            elif direction == "server_to_client" and message_id == 32 and len(body) == 1:
                self.client_id = body[0]
            elif direction == "client_to_server" and message_id == 20:
                self.transport = properties(body)
                packet_log.write(json.dumps({"direction": direction,
                                             "transport": self.transport}) + "\n")
        elif self.transport is not None:
            observed = self.directions[direction].observe(data, self.transport)
            if observed is not None:
                packet_log.write(json.dumps({"direction": direction, "audio": observed}) + "\n")

    def raw(self):
        """Return whether final transport advertises the selected raw frame and a counter."""
        if self.transport is None:
            return False
        samples = getattr(self.args, "frame_samples", 64)
        channels = getattr(self.args, "channels", 2)
        return (self.transport["samples"] == samples and self.transport["channels"] == channels and
                self.transport["sample_rate"] == SAMPLE_RATE and self.transport["factor"] == 1 and
                self.transport["flags"] == 1 and
                self.transport["base_size"] == samples * channels * 2 + 1)

    def wait_connected(self, packet_log):
        """Wait for raw negotiation and JACK, checking process health."""
        deadline = time.monotonic() + self.args.timeout
        while time.monotonic() < deadline:
            self.receive(packet_log)
            self.check_processes()
            if self.raw_supported and self.client_id is not None and self.raw():
                if "connected" in (self.directory / "jack.log").read_text().splitlines():
                    break
        else:
            raise ValueError(f"timed out waiting for raw negotiation and JACK: {self.directory}")

    def check_processes(self):
        """Report an unexpected child exit with its log."""
        for name, process in self.processes.items():
            if process.poll() is not None:
                raise ValueError(f"{name} exited with {process.returncode}: "
                                 f"{self.directory / (name + '.log')}")

    def observe_for(self, packet_log, duration):
        """Forward and inspect packets for the requested period."""
        deadline = time.monotonic() + duration
        while time.monotonic() < deadline:
            self.receive(packet_log)
            self.check_processes()

    def run(self, stack, packet_log):
        """Wait for connection, then observe for the requested stable period."""
        self.start(stack, packet_log)
        self.wait_connected(packet_log)
        self.observe_for(packet_log, self.args.duration)
        return {name: direction.summary() for name, direction in self.directions.items()}


def run_pair(name, binary, directory, args, environment, session_type=SmokeSession):  # pylint: disable=too-many-arguments,too-many-positional-arguments
    """Run and record a single pair, preserving evidence even if it fails."""
    directory.mkdir(parents=True)
    session = session_type(name, binary, directory, args, environment)
    result = {"started": build.utc_now(), "binary": str(binary), "status": "running"}
    with (directory / "packets.jsonl").open("w") as packet_log, ExitStack() as stack:
        try:
            result["directions"] = session.run(stack, packet_log)
            result["jack"] = jack_stats(directory / "jack.log")
            result["transport"] = session.transport
            result["raw_supported"] = session.raw_supported
            result["client_id"] = session.client_id
            if not all(valid_direction(data) for data in result["directions"].values()):
                raise ValueError("raw audio or known stereo signal missing in a direction")
            if not valid_jack(result["jack"], getattr(args, "frame_samples", 64)):
                raise ValueError("JACK buffer or captured stereo signal did not match")
            result["status"] = "passed"
        except (OSError, ValueError) as error:
            result.update(status="failed", error=str(error), transport=session.transport,
                          raw_supported=session.raw_supported, client_id=session.client_id,
                          jack=jack_stats(directory / "jack.log"),
                          directions={key: value.summary()
                                      for key, value in session.directions.items()})
        finally:
            finish_running_pair(directory, session, result)
    finish_pair(directory, session, result)
    return result


def finish_running_pair(directory, session, result):
    """Record commands and completion before stopping the child processes."""
    result["commands"] = session.commands
    result["finished"] = build.utc_now()
    build.write_json(directory / "status.json", result)


def finish_pair(directory, session, result):
    """Record child exit statuses after the caller's stack has stopped them."""
    result["teardown"] = {name: process.poll() for name, process in session.processes.items()}
    build.write_json(directory / "status.json", result)


def smoke(args, environment):
    """Run and retain separate main/main and branch/branch sessions."""
    manifest = build.read_json(build.run_path(args.build_id) / "manifest.json")
    if manifest["status"] != "passed":
        raise ValueError("build did not pass: " + manifest["status"])
    status = {"run_id": args.run_id, "build_id": args.build_id, "step": 2,
              "started": build.utc_now(), "revisions": manifest["revisions"],
              "merge_base": manifest["merge_base"], "platform": platform.platform(),
              "timeout": args.timeout, "duration": args.duration,
              "audio": {"rate": SAMPLE_RATE, "buffer": getattr(args, "frame_samples", 64),
                        "channels": getattr(args, "channels", 2),
                        "frequencies": FREQUENCIES, "amplitudes": AMPLITUDES,
                        "client_prefix": shlex.split(args.client_prefix)},
              "observer": "forward-only UDP loopback observer; no packet loss injection",
              "sessions": {}}
    run_pairs(args, environment, status, run_pair)


def run_pairs(args, environment, status, pair_runner):
    """Compile the shared helper and run selected pairs sequentially with retained status."""
    run = build.run_path(args.run_id)
    build.write_json(run / "status.json", status)
    try:
        compiler = [build.executable("c++"), "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-pthread", str(Path(__file__).with_name("smoke_jack.cpp")), "-o",
                    str(run / "smoke_jack"), "-ljack"]
        status["compiler"] = compiler
        build.run_logged(compiler, build.REPO, run / "jack-build.log")
        for name in getattr(args, "revisions", ("main", "branch")):
            instrumented = getattr(args, "instrumented", False)
            binary = build.binary_path(args.build_id, name, instrumented)
            if not binary.is_file():
                raise ValueError("missing executable: " + str(binary))
            status["sessions"][name] = pair_runner(name, binary, run / name, args, environment)
            build.write_json(run / "status.json", status)
        status["status"] = "passed" if all(item["status"] == "passed"
                                           for item in status["sessions"].values()) else "failed"
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        status.update(status="failed", error=str(error))
    finally:
        status["finished"] = build.utc_now()
        build.write_json(run / "status.json", status)
    if status["status"] != "passed":
        raise ValueError(f"step {status['step']} failed: {run / 'status.json'}")


def run_audio(args, action, script):
    """Run a test action in an existing JACK setup or a private D-Bus/PipeWire session."""
    run = build.run_path(args.run_id)
    wrapper = (os.environ.get("JAMULUS_PACKET_LOSS_WRAPPER") == "1" and
               os.environ.get("JAMULUS_PACKET_LOSS_DBUS") != "1" and
               run.is_dir() and (run / "runner.txt").is_file())
    run.mkdir(parents=True, exist_ok=wrapper or
              os.environ.get("JAMULUS_PACKET_LOSS_DBUS") == "1")
    if not args.dummy_pipewire:
        action(args, dict(os.environ))
    elif os.environ.get("JAMULUS_PACKET_LOSS_DBUS") == "1":
        build.start_dummy_pipewire(args, action, build.run_path(args.run_id) / "pipewire.log")
    else:
        command = [build.executable("dbus-run-session"), "--", sys.executable,
                   str(script), *sys.argv[1:]]
        subprocess.run(command, env=dict(os.environ, JAMULUS_PACKET_LOSS_DBUS="1"), check=True)


def instrumented_argument(parser):
    """Add the shared explicit executable selector."""
    parser.add_argument("--instrumented", action="store_true",
                        help="select main-instrumented and branch-instrumented")


def main():
    """Run with an existing JACK instance or the step 1 private PipeWire setup."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-id", type=build.build_id, required=True)
    parser.add_argument("--run-id", type=build.build_id, required=True)
    instrumented_argument(parser)
    parser.add_argument("--probe-mode", choices=("disabled", "probe-only", "record"))
    parser.add_argument("--jack-frames", action="store_true")
    parser.add_argument("--server-fast", action="store_true")
    parser.add_argument("--server-threads", action="store_true")
    parser.add_argument("--client-prefix", default="", help="e.g. 'pw-jack -p 64'")
    parser.add_argument("--timeout", type=float, default=15)
    parser.add_argument("--duration", type=float, default=3)
    parser.add_argument("--dummy-pipewire", action="store_true")
    parser.add_argument("--pipewire-config", default="/usr/share/pipewire/pipewire.conf")
    args = parser.parse_args()
    try:
        if args.timeout <= 0 or args.duration <= 0:
            raise ValueError("--timeout and --duration must be positive")
        run_audio(args, smoke, Path(__file__).resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
