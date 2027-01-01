#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Build and check clean or instrumented Linux Jamulus executables for packet-loss timing."""

import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
import time


REPO = Path(__file__).resolve().parents[2]
OUTPUT = REPO / "build" / "packet-loss-timing"
OVERLAY = {
    "packet-loss-timing.pro": "overlay.pro",
    "test/packet-loss-timing/probe.pri": "probe.pri",
    "test/packet-loss-timing/probe.h": "probe.h",
    "test/packet-loss-timing/probe.cpp": "probe.cpp",
    "test/packet-loss-timing/production.py": "production.py",
}
PRODUCTION = {"src/client.cpp", "src/server.cpp", "src/sound/jack/sound.cpp"}


def utc_now():
    """Return the current UTC timestamp."""
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def capture(command, cwd=REPO):
    """Run a command and return its stripped output."""
    return subprocess.check_output(command, cwd=cwd, text=True, stderr=subprocess.STDOUT).strip()


def executable(name):
    """Find a required executable on PATH."""
    path = shutil.which(name)
    if not path:
        raise ValueError("executable not found: " + name)
    return path


def resolve(revision):
    """Resolve a revision to a full commit ID."""
    return capture(["git", "rev-parse", "--verify", "--end-of-options", revision + "^{commit}"])


def select_revisions(main, branch):
    """Resolve the comparison and include the base if it differs from main."""
    main = resolve(main)
    branch = resolve(branch)
    base = capture(["git", "merge-base", main, branch])
    revisions = {"main": main, "branch": branch}
    if base != main:
        revisions["base"] = base
    return revisions, base


def write_json(path, data):
    """Write a JSON record, replacing it atomically."""
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(data, indent=2) + "\n")
    temporary.replace(path)


def read_json(path):
    """Read a JSON record."""
    return json.loads(path.read_text())


def run_logged(command, cwd, log):
    """Run a command, retaining its output and propagating failures."""
    print("+ " + shlex.join(map(str, command)), flush=True)
    with log.open("a") as output:
        output.write("\n+ " + shlex.join(map(str, command)) + "\n")
        output.flush()
        subprocess.run(command, cwd=cwd, stdout=output, stderr=subprocess.STDOUT, check=True)


def application_version(binary, log):
    """Read and retain the application's version line."""
    command = [str(binary), "--version"]
    version = capture(command)
    with log.open("a") as output:
        output.write("\n+ " + shlex.join(command) + "\n" + version + "\n")
    for line in version.splitlines():
        if "Jamulus, Version " in line:
            return line
    raise ValueError("unexpected executable version: " + version)


def binary_name(name, instrumented=False):
    """Name an instrumented executable without changing clean build names."""
    return name + "-instrumented" if instrumented else name


def binary_path(build_id, name, instrumented=False):
    """Return the named executable path."""
    return OUTPUT / "bins" / build_id / binary_name(name, instrumented)


def checkout_status(source, untracked):
    """Read porcelain status without stripping the leading worktree marker."""
    return subprocess.check_output(["git", "status", "--porcelain",
                                    "--untracked-files=" + untracked], cwd=source,
                                   text=True).splitlines()


def source_path(build_id, name):
    """Return the isolated checkout and build directory."""
    return OUTPUT / "sources" / build_id / name


def run_path(build_id):
    """Return the build's evidence directory."""
    return OUTPUT / "runs" / build_id


def overlay_hashes():
    """Hash the tooling checkout's exact overlay, including the qmake wrapper."""
    directory = Path(__file__).resolve().parent
    return {target: hashlib.sha256((directory / source).read_bytes()).hexdigest()
            for target, source in OVERLAY.items()}


def validate_overlay(source, hashes, install=False):
    """Validate isolated overlay contents and reject unrelated checkout changes."""
    allowed = set(hashes)
    for line in checkout_status(source, "all"):
        if line.startswith("?? ") and line[3:] in allowed:
            continue
        if line.startswith(" M ") and line[3:] in PRODUCTION | allowed:
            continue
        raise ValueError("checkout has unexpected changes: " + str(source) + ": " + line)
    directory = Path(__file__).resolve().parent
    for target, expected in hashes.items():
        path = source / target
        if not path.exists() and install:
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(directory / OVERLAY[target], path)
        if not path.is_file():
            raise ValueError("missing probe overlay: " + str(path))
        actual = hashlib.sha256(path.read_bytes()).hexdigest()
        if install and actual != expected and capture(["git", "ls-files", "--", target], source):
            shutil.copy2(directory / OVERLAY[target], path)
            actual = hashlib.sha256(path.read_bytes()).hexdigest()
        if actual != expected:
            raise ValueError("probe overlay hash mismatch: " + str(path))
    return sorted(allowed)

def production_overlay(source, apply=False):
    """Verify or apply only the known equivalent production probe edits."""
    command = [sys.executable, str(source / "test/packet-loss-timing/production.py"),
               str(source)]
    if apply:
        command.append("--apply")
    return json.loads(capture(command))


def checkout_revision(source, revision, log, overlay):
    """Prepare an isolated checkout and validate any explicitly installed overlay."""
    if not source.exists():
        source.parent.mkdir(parents=True, exist_ok=True)
        run_logged(["git", "clone", "--quiet", "--shared", "--no-checkout", str(REPO),
                    str(source)], REPO, log)
    if overlay and (source / "Jamulus.pro").exists():
        tracked = checkout_status(source, "no")
        if tracked and (not set(line[3:] for line in tracked) <= PRODUCTION | set(overlay) or
                        capture(["git", "rev-parse", "HEAD"], source) != revision):
            raise ValueError("checkout has unexpected tracked changes: " + str(source))
        if tracked and set(line[3:] for line in tracked) & PRODUCTION:
            production_overlay(source)
    if (not (source / "Jamulus.pro").exists()
            or capture(["git", "rev-parse", "HEAD"], source) != revision):
        run_logged(["git", "checkout", "--quiet", "--detach", revision], source, log)
    if not (source / "Jamulus.pro").exists():
        raise ValueError("checkout does not contain Jamulus.pro: " + str(source))
    tracked = checkout_status(source, "no")
    if tracked and not (overlay and
                        set(line[3:] for line in tracked) <= PRODUCTION | set(overlay)):
        raise ValueError("checkout has tracked changes: " + str(source))
    if overlay:
        validate_overlay(source, overlay, install=True)
        validate_overlay(source, overlay)
        production_overlay(source, apply=True)


def build(args):
    """Build each selected revision with identical release settings."""
    revisions, base = select_revisions(args.main, args.branch)
    run_dir = run_path(args.build_id)
    run_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = run_dir / "manifest.json"
    if manifest_path.exists():
        previous = read_json(manifest_path)
        if previous["revisions"] != revisions or previous.get("mode", "clean") != args.mode:
            raise ValueError("build ID already used for different revisions or mode; "
                             "choose a new ID")
        if args.mode == "instrumented" and previous["overlay"] != overlay_hashes():
            raise ValueError("build ID already used for a different probe overlay; "
                             "choose a new ID")
        shutil.copy2(manifest_path, run_dir /
                     f"manifest-attempt-{len(list(run_dir.glob('manifest-attempt-*.json'))) + 1}"
                     ".json")

    qmake_command = [executable(args.qmake),
                     "packet-loss-timing.pro" if args.mode == "instrumented" else "Jamulus.pro",
                     "CONFIG+=release"]
    if args.mode == "instrumented":
        qmake_command.append("CONFIG+=packet_loss_timing")
    make_command = [executable(args.make), "-j" + str(args.jobs), "release"]
    manifest = {
        "build_id": args.build_id, "step": 5 if args.mode == "instrumented" else 1,
        "mode": args.mode,
        "started": utc_now(),
        "revisions": revisions, "merge_base": base, "repository": str(REPO),
        "platform": platform.platform(), "machine": platform.machine(),
        "qmake": qmake_command[0],
        "qt_version": capture([qmake_command[0], "-query", "QT_VERSION"]),
        "qt_prefix": capture([qmake_command[0], "-query", "QT_INSTALL_PREFIX"]),
        "compiler": capture(["g++", "--version"]).splitlines()[0],
        "jack": capture(["pkg-config", "--modversion", "jack"]),
        "commands": {"qmake": qmake_command, "make": make_command},
        "binaries": {}, "binary_names": {}, "logs": {}, "status": "running",
    }
    if args.mode == "instrumented":
        manifest.update({
            "tooling_revision": resolve("HEAD"), "overlay": overlay_hashes(),
            "tooling_status": capture(["git", "status", "--porcelain", "--untracked-files=all",
                                       "--", "test/packet-loss-timing"]),
            "probe_mode": "disabled by default; runtime opt-in: probe-only or record",
            "startup": None,
        })
    write_json(manifest_path, manifest)
    for name, revision in revisions.items():
        source = source_path(args.build_id, name)
        binary = binary_path(args.build_id, name, args.mode == "instrumented")
        binary.parent.mkdir(parents=True, exist_ok=True)
        log = run_dir / (binary.name + "-build.log")
        manifest["binaries"][binary.name] = str(binary)
        manifest["binary_names"][name] = binary.name
        manifest["logs"][binary.name] = str(log)
        manifest["status"] = name + ": running"
        write_json(manifest_path, manifest)
        try:
            checkout_revision(source, revision, log, manifest.get("overlay"))
            if args.mode == "instrumented":
                manifest.setdefault("production", {})[name] = production_overlay(source)
                write_json(manifest_path, manifest)
            run_logged(qmake_command, source, log)
            run_logged(make_command, source, log)
            shutil.copy2(source / "Jamulus", binary)
            manifest.setdefault("versions", {})[binary.name] = application_version(binary, log)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            manifest["status"] = "failed: " + name
            manifest["error"] = str(error)
            raise
        finally:
            manifest["finished"] = utc_now()
            write_json(manifest_path, manifest)
    manifest["status"] = "passed"
    write_json(manifest_path, manifest)


def available_port():
    """Find an unused local UDP port for an isolated server."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def stop_process(process):
    """Stop a process and reap it, escalating only when needed."""
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def check_process(command, log, markers, timeout, environment=None):
    """Wait for startup markers and require the process to stay alive."""
    with log.open("w") as output:
        output.write("+ " + shlex.join(map(str, command)) + "\n")
        output.flush()
        with subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT,
                              env=environment) as process:
            try:
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    if process.poll() is not None:
                        raise ValueError(f"startup exited with {process.returncode}: {log}")
                    contents = log.read_text()
                    if all(marker in contents for marker in markers):
                        time.sleep(0.5)
                        if process.poll() is not None:
                            raise ValueError(f"startup exited with {process.returncode}: {log}")
                        return
                    time.sleep(0.1)
                raise ValueError(f"startup timed out ({timeout}s), missing {markers}: {log}")
            finally:
                stop_process(process)


def archive_startup(run_dir, status_path):
    """Retain an earlier startup attempt before replacing its evidence."""
    if status_path.exists():
        attempt = len(list(run_dir.glob("startup-attempt-*"))) + 1
        archive = run_dir / f"startup-attempt-{attempt}"
        archive.mkdir()
        shutil.copy2(status_path, archive / status_path.name)
        for mode in ("server", "client"):
            for log in run_dir.glob("*-" + mode + ".log"):
                shutil.copy2(log, archive / log.name)


def record_startup(run_dir, manifest, results):
    """Persist startup evidence and mirror it into instrumented build manifests."""
    write_json(run_dir / "startup.json", results)
    if manifest.get("mode") == "instrumented":
        manifest["startup"] = results
        write_json(run_dir / "manifest.json", manifest)


def check_startups(args, environment=None):
    """Start each binary independently as a headless server and a real client."""
    run_dir = run_path(args.build_id)
    manifest = read_json(run_dir / "manifest.json")
    if manifest["status"] != "passed":
        raise ValueError("build did not pass: " + manifest["status"])
    archive_startup(run_dir, run_dir / "startup.json")
    results = {"started": utc_now(), "client_prefix": shlex.split(args.client_prefix),
               "checks": {}}
    if args.dummy_pipewire:
        results["audio_environment"] = {
            "dbus": "fresh session", "pipewire_config": args.pipewire_config,
            "log": str(run_dir / "pipewire-dbus.log"),
        }
    write_json(run_dir / "startup.json", results)
    for name in manifest["revisions"]:
        binary = binary_path(args.build_id, name, manifest.get("mode") == "instrumented")
        if not binary.is_file():
            raise ValueError("missing executable: " + str(binary))
        checks = {"version": capture([str(binary), "--version"])}
        client_ini = run_dir / (binary.name + "-client.ini")
        client_ini.write_text("<client>\n</client>\n")
        commands = {
            "server": ([str(binary), "-s", "-n", "--noipv6", "--serverbindip4", "127.0.0.1",
                        "-p", str(available_port())],
                       ["IPv4 socket created", "Jamulus, Version"]),
            "client": (results["client_prefix"] +
                       [str(binary), "-n", "-j", "--clientname", "packet-loss-step1",
                        "-i", str(client_ini), "-p", "0"],
                       ["Connecting to JACK", "Jamulus, Version"]),
        }
        for mode, (command, markers) in commands.items():
            log = run_dir / (binary.name + "-" + mode + ".log")
            checks[mode] = {"command": command, "log": str(log), "status": "running"}
            results["checks"][binary.name] = checks
            write_json(run_dir / "startup.json", results)
            try:
                check_process(command, log, markers, args.timeout, environment)
                checks[mode]["status"] = "passed"
            except (OSError, ValueError) as error:
                checks[mode].update(status="failed", error=str(error))
                results["status"] = "failed"
                results.setdefault("failures", []).append(f"{name}/{mode}: {error}")
            finally:
                results["finished"] = utc_now()
                record_startup(run_dir, manifest, results)
    if results.get("failures"):
        raise ValueError("; ".join(results["failures"]))
    results["status"] = "passed"
    record_startup(run_dir, manifest, results)


def wait_pipewire(process, environment, log, timeout):
    """Wait until the isolated PipeWire core responds."""
    command = [executable("pw-cli"), "info", "0"]
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise ValueError(f"PipeWire exited with {process.returncode}: {log}")
        if subprocess.run(command, env=environment, stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL, check=False).returncode == 0:
            return
        time.sleep(0.1)
    raise ValueError(f"PipeWire did not become ready ({timeout}s): {log}")


def start_dummy_pipewire(args, action=check_startups, log=None):
    """Start a private dummy PipeWire under the fresh D-Bus session."""
    if log is None:
        log = run_path(args.build_id) / "pipewire-dbus.log"
    command = [executable("pipewire"), "-c", args.pipewire_config]
    if not args.client_prefix:
        args.client_prefix = "pw-jack -p " + str(getattr(args, "frame_samples", 64))
    with tempfile.TemporaryDirectory(prefix="jamulus-pw-") as runtime, log.open("a") as output:
        environment = dict(os.environ, XDG_RUNTIME_DIR=runtime, PIPEWIRE_REMOTE="pipewire-0")
        output.write("\n+ " + shlex.join(command) + "\nD-Bus: " +
                     environment["DBUS_SESSION_BUS_ADDRESS"] + "\nXDG_RUNTIME_DIR: " +
                     runtime + "\n")
        output.flush()
        with subprocess.Popen(command, env=environment, stdout=output,
                              stderr=subprocess.STDOUT) as process:
            try:
                wait_pipewire(process, environment, log, args.timeout)
                action(args, environment)
            finally:
                stop_process(process)


def check(args):
    """Use an existing audio setup or start a private dummy driver."""
    if not args.dummy_pipewire or os.environ.get("JAMULUS_PACKET_LOSS_DBUS") == "1":
        if args.dummy_pipewire:
            start_dummy_pipewire(args)
        else:
            check_startups(args)
        return
    command = [executable("dbus-run-session"), "--", sys.executable, str(Path(__file__).resolve()),
               "check", "--build-id", args.build_id, "--dummy-pipewire",
               "--pipewire-config", args.pipewire_config, "--timeout", str(args.timeout)]
    if args.client_prefix:
        command.extend(["--client-prefix", args.client_prefix])
    subprocess.run(command, env=dict(os.environ, JAMULUS_PACKET_LOSS_DBUS="1"), check=True)


def build_id(value):
    """Accept a safe, nonempty build identifier."""
    if not re.fullmatch(r"[A-Za-z0-9_-]+", value):
        raise argparse.ArgumentTypeError("use only letters, digits, underscores and hyphens")
    return value


def main():
    """Parse commands and report failures."""
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build_parser = commands.add_parser("build", help="build release executables")
    build_parser.add_argument("--build-id", type=build_id, default=utc_now().replace(":", ""))
    build_parser.add_argument("--main", default="refs/heads/main")
    build_parser.add_argument("--branch", default="refs/heads/packet-loss-interpolation")
    build_parser.add_argument("--mode", choices=("clean", "instrumented"), default="clean")
    build_parser.add_argument("--qmake", default="qmake")
    build_parser.add_argument("--make", default="make")
    build_parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 1, 2))
    build_parser.set_defaults(func=build)
    check_parser = commands.add_parser("check", help="start each binary in server and client mode")
    check_parser.add_argument("--build-id", type=build_id, required=True)
    check_parser.add_argument("--client-prefix", default="", help="e.g. 'pw-jack -p 64'")
    check_parser.add_argument("--timeout", type=float, default=10)
    check_parser.add_argument("--dummy-pipewire", action="store_true",
                              help="start private PipeWire with a fresh D-Bus session")
    check_parser.add_argument("--pipewire-config", default="/usr/share/pipewire/pipewire.conf",
                              help="system config to avoid user-specific mandatory modules")
    check_parser.set_defaults(func=check)
    args = parser.parse_args()
    try:
        if args.command == "build" and args.jobs < 1:
            raise ValueError("--jobs must be positive")
        if args.command == "check" and args.timeout <= 0:
            raise ValueError("--timeout must be positive")
        args.func(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
