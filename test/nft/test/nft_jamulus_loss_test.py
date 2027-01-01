#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s):
#  The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Unit tests and optional, isolated nftables integration tests."""

import importlib.machinery
import importlib.util
import ipaddress
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import unittest
from contextlib import ExitStack, redirect_stderr
from io import StringIO
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "nft_jamulus_loss"
sys.dont_write_bytecode = True
LOADER = importlib.machinery.SourceFileLoader("nft_jamulus_loss", str(SCRIPT))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
loss = importlib.util.module_from_spec(SPEC)
LOADER.exec_module(loss)


class UnitTests(unittest.TestCase):
    """Exercise parsing, state handling and transaction generation without nft."""

    def test_ranges(self):
        loss.validate_starts([40000, 40200, 40400])
        loss.validate_starts([40000, 40100, 40200])
        for starts in ([40000, 40099, 40200], [40000, 40000, 40200], [65437, 40000, 40200]):
            with self.subTest(starts=starts), self.assertRaises(loss.LossError):
                loss.validate_starts(starts)

    def test_address_and_port(self):
        self.assertEqual(str(loss.address("192.0.2.1")), "192.0.2.1")
        for value in ("invalid", "192.0.2.1/24", "fe80::1%lo", "2001:0db8::1",
                      "::ffff:192.0.2.1"):
            with self.subTest(value=value), \
                    self.assertRaises(loss.LossError) as error:
                loss.address(value)
            self.assertEqual(str(error.exception), f"Invalid IPv4 address: {value}")
        for value in ("0", "65536", "-1", "abc", "１２"):
            with self.subTest(value=value), self.assertRaises(loss.LossError):
                loss.port(value)

    def test_network_and_broadcast_addresses(self):
        with patch.object(loss, "connected_networks",
                          return_value=[ipaddress.IPv4Network("192.168.1.0/24")]):
            for value in ("192.168.1.0", "192.168.1.255"):
                with self.subTest(value=value), self.assertRaisesRegex(
                        loss.LossError, "network or broadcast"):
                    loss.address(value)
            self.assertEqual(str(loss.address("192.168.1.1")), "192.168.1.1")
            self.assertEqual(str(loss.address("192.168.2.0")), "192.168.2.0")
        with patch.object(loss, "connected_networks",
                          return_value=[ipaddress.IPv4Network("192.168.0.0/16")]):
            self.assertEqual(str(loss.address("192.168.1.0")), "192.168.1.0")
            self.assertEqual(str(loss.address("192.168.1.255")), "192.168.1.255")
        for value in ("0.0.0.0", "255.255.255.255", "127.0.0.0", "127.255.255.255",
                      "224.0.0.1", "240.0.0.1"):
            with self.subTest(value=value), self.assertRaisesRegex(loss.LossError, "reserved"):
                loss.address(value)
        for value in ("127.0.0.1", "169.254.1.1"):
            self.assertEqual(str(loss.address(value)), value)

    def test_json_elements(self):
        data = [{"elem": {"val": {"range": [40000, 40099]}}},
                {"elem": {"val": 40200}}, "192.0.2.1"]
        self.assertEqual(loss.elements(data), [(40000, 40099), 40200, "192.0.2.1"])

    def test_membership(self):
        self.assertEqual(loss.directions([40000, 40200, 40400]),
                         {"client_to_server_drop": {40000, 40200},
                          "server_to_client": {40200, 40400}})

    def test_add_rejects_mismatched_ip(self):
        current = {"client_ipv4": ["192.0.2.1"], "client_ipv6": []}
        with patch.object(loss, "nft") as nft, \
                self.assertRaisesRegex(loss.LossError, "does not match"):
            loss.apply(loss.address("192.0.2.2"), [40000, 40200, 40400], current)
        nft.assert_not_called()

    def test_add_replaces_both_sets(self):
        current = {"client_ipv4": ["192.0.2.1"], "client_ipv6": [], "server_port": [22124]}
        with patch.object(loss, "nft") as nft:
            loss.apply(loss.address("192.0.2.1"), [40000, 40200, 40400], current)
        data = nft.call_args.kwargs["data"]
        self.assertIn("flush set inet jamulus_loss client_starts", data)
        self.assertIn("40000-40099, 40200-40299", data)
        self.assertIn("40200-40299, 40400-40499", data)
        self.assertNotIn("table inet", data)
        self.assertNotIn("server_port", data)

    def test_server_port_default_and_override(self):
        with patch.object(loss, "exists", return_value=False), patch.object(loss, "nft") as nft:
            self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400"]), 0)
            data = nft.call_args.kwargs["data"]
            self.assertIn("udp dport @server_port", data)
            self.assertIn("udp sport @server_port", data)
            self.assertNotIn("ip6", data)
            self.assertIn("add element inet jamulus_loss server_port { 22124 }", data)
            self.assertEqual(loss.main(["--server_port", "56850", "add", "192.0.2.1",
                                        "40000", "40200", "40400"]), 0)
            self.assertIn("add element inet jamulus_loss server_port { 56850 }",
                          nft.call_args.kwargs["data"])
            self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400",
                                        "--server-port", "22224"]), 0)
            self.assertIn("add element inet jamulus_loss server_port { 22224 }",
                          nft.call_args.kwargs["data"])

    def test_invalid_server_port(self):
        with patch.object(loss, "nft") as nft, redirect_stderr(StringIO()), \
                self.assertRaises(SystemExit):
            loss.main(["--server_port", "0", "delete"])
        nft.assert_not_called()

    def test_sudo_authentication_suggests_original_command(self):
        failures = ["sudo: No askpass program specified in SUDO_ASKPASS",
                    "sudo: a password is required", "sudo: a terminal is required to read "
                    "the password"]
        for failure in failures:
            result = subprocess.CompletedProcess([], 1, "", failure)
            with self.subTest(failure=failure), patch.object(loss.os, "geteuid", return_value=1), \
                    patch.object(loss.subprocess, "run", return_value=result), \
                    patch.object(sys, "argv", ["./test/nft/nft_jamulus_loss"]), \
                    redirect_stderr(StringIO()) as error:
                self.assertEqual(loss.main(["status"]), 1)
            self.assertIn("Try: sudo ./test/nft/nft_jamulus_loss status", error.getvalue())
            self.assertIn("prompt for your password", error.getvalue())

    def test_sudo_permission_failure_is_not_relabelled(self):
        result = subprocess.CompletedProcess([], 1, "", "sudo: user is not in the sudoers file")
        with patch.object(loss.os, "geteuid", return_value=1), \
                patch.object(loss.subprocess, "run", return_value=result), \
                self.assertRaisesRegex(loss.LossError, "not in the sudoers"):
            loss.nft("list", "tables")

    def test_privilege_hint_quotes_arguments(self):
        with patch.object(sys, "argv", ["/path with spaces/nft_jamulus_loss"]):
            self.assertEqual(loss.privilege_hint(["add", "192.0.2.1", "40000", "40200", "40400"]),
                             "sudo '/path with spaces/nft_jamulus_loss' "
                             "add 192.0.2.1 40000 40200 40400")

    def test_delete_removes_both_directions(self):
        current = {"client_starts": [40000, 40200, 40400],
                   "client_to_server_drop": [(40000, 40099), (40200, 40299)],
                   "server_to_client": [(40200, 40299), (40400, 40499)]}
        with patch.object(loss, "nft") as nft:
            loss.remove(40200, current)
        data = nft.call_args.kwargs["data"]
        self.assertIn("40000, 40400", data)
        self.assertIn("40000-40099", data)
        self.assertIn("40400-40499", data)
        self.assertNotIn("40200", data)
        with self.assertRaisesRegex(loss.LossError, "not configured"):
            loss.remove(40201, current)

    def test_delete_all_without_table(self):
        with patch.object(loss, "nft") as nft:
            loss.remove(None, None)
        nft.assert_not_called()
        with patch.object(loss, "exists", return_value=False), \
                patch.object(loss, "listing") as listing, patch.object(loss, "nft") as nft:
            self.assertEqual(loss.main(["delete"]), 0)
        listing.assert_not_called()
        nft.assert_not_called()

    def test_bare_delete_rejects_unmanaged_table(self):
        data = [{"table": {"family": loss.FAMILY, "name": loss.TABLE}}]
        with patch.object(loss, "exists", return_value=True), \
                patch.object(loss, "listing", return_value=data) as listing, \
                patch.object(loss, "nft") as nft, redirect_stderr(StringIO()) as error:
            self.assertEqual(loss.main(["delete"]), 1)
        self.assertIn("not managed by this script", error.getvalue())
        listing.assert_called_once_with("list", "table", loss.FAMILY, loss.TABLE)
        nft.assert_not_called()

    def test_bare_delete_removes_managed_table(self):
        with patch.object(loss, "exists", return_value=True), \
                patch.object(loss, "state", return_value={}) as state, \
                patch.object(loss, "nft") as nft:
            self.assertEqual(loss.main(["delete"]), 0)
        state.assert_called_once_with()
        nft.assert_called_once_with("delete", "table", loss.FAMILY, loss.TABLE)

    def test_status_when_inactive(self):
        with patch.object(loss, "exists", return_value=False), patch.object(loss, "nft") as nft, \
                patch("sys.stdout", new_callable=StringIO) as output:
            self.assertEqual(loss.main(["status"]), 0)
        nft.assert_not_called()
        self.assertEqual(output.getvalue(), "Jamulus loss: inactive\n")

    def test_status_formats_ports_and_sums_counters(self):
        current = {"client_ipv4": ["192.0.2.1"], "client_ipv6": [], "server_port": [56850],
                   "client_starts": [40000, 40200, 40400],
                   "client_to_server_drop": [(40000, 40099), (40200, 40299)],
                   "server_to_client": [(40200, 40299), (40400, 40499)]}
        data = [{"rule": {"chain": chain, "comment": label,
                          "expr": [{"counter": {"packets": packets, "bytes": packets * 10}}]}}
                for chain, labels in loss.RULES.items()
                for label in labels for packets in (1, 2)]
        with patch("sys.stdout", new_callable=StringIO) as output:
            loss.status(current, loss.counters(data))
        self.assertEqual(output.getvalue().splitlines(), [
            "Client IP: 192.0.2.1", "Server UDP port: 56850",
            "Client UDP ports: 40000-40099 (client-to-server)",
            "Client UDP ports: 40200-40299 (both)",
            "Client UDP ports: 40400-40499 (server-to-client)",
            "client-to-server: seen 3 packets / 30 bytes; dropped 3 packets / 30 bytes",
            "server-to-client: seen 3 packets / 30 bytes; dropped 3 packets / 30 bytes"])

    def test_preflight_requires_ip(self):
        with patch.object(shutil, "which",
                          side_effect=lambda tool: None if tool == "ip" else tool):
            with self.assertRaisesRegex(unittest.SkipTest, "ip unavailable"):
                IntegrationLauncher().test_isolated_nft()

    def test_lock_does_not_block(self):
        with patch.object(loss.fcntl, "flock", side_effect=BlockingIOError), \
                patch.object(loss.time, "monotonic", side_effect=[0, 6]), \
                self.assertRaisesRegex(loss.LossError, "lock is busy"):
            with loss.configuration_lock():
                self.fail("lock should not be acquired")


class IntegrationLauncher(unittest.TestCase):
    """Launch real firewall tests only inside a disposable network namespace."""

    def test_isolated_nft(self):
        if not all(shutil.which(tool) for tool in ("nft", "unshare", "ip")):
            self.skipTest("nft, unshare or ip unavailable")
        probe = subprocess.run(["unshare", "-Urn", "true"], capture_output=True, check=False)
        if probe.returncode:
            self.skipTest("isolated network namespaces unavailable")
        env = dict(os.environ, NFT_JAMULUS_TEST="1",
                   NFT_JAMULUS_HOST_NETNS=str(os.stat("/proc/self/ns/net").st_ino))
        result = subprocess.run(
            ["unshare", "-Urn", sys.executable, str(Path(__file__).resolve()), "--integration"],
            text=True, capture_output=True, check=False, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class IntegrationTests(unittest.TestCase):
    """Run only via IntegrationLauncher, never against the host firewall."""

    __test__ = False

    @classmethod
    def setUpClass(cls):
        if os.environ.get("NFT_JAMULUS_TEST") != "1" or os.geteuid() != 0:
            raise unittest.SkipTest("isolated nft test environment required")
        host_namespace = os.environ.get("NFT_JAMULUS_HOST_NETNS")
        if not host_namespace or host_namespace == str(os.stat("/proc/self/ns/net").st_ino):
            raise unittest.SkipTest("network namespace must be separate from the host")

    def setUp(self):
        if loss.exists():
            loss.nft("delete", "table", loss.FAMILY, loss.TABLE)

    def tearDown(self):
        if loss.exists():
            loss.nft("delete", "table", loss.FAMILY, loss.TABLE)

    def test_create_update_conflict_and_delete(self):
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400"]), 0)
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400"]), 0)
        self.assertEqual(loss.main(["add", "192.0.2.1", "41000", "41200", "41400"]), 0)
        current = loss.state()
        self.assertEqual(set(current["client_starts"]), {41000, 41200, 41400})
        self.assertEqual(set(current["client_to_server_drop"]), {(41000, 41099), (41200, 41299)})
        self.assertEqual(set(current["server_to_client"]), {(41200, 41299), (41400, 41499)})
        self.assertEqual(loss.client(current), loss.address("192.0.2.1"))
        with redirect_stderr(StringIO()):
            self.assertEqual(loss.main(["add", "192.0.2.2", "40000", "40200", "40400"]), 1)
        self.assertEqual(set(loss.state()["client_starts"]), {41000, 41200, 41400})
        self.assertEqual(loss.main(["delete", "41200"]), 0)
        current = loss.state()
        self.assertEqual(set(current["client_starts"]), {41000, 41400})
        self.assertEqual(set(current["client_to_server_drop"]), {(41000, 41099)})
        self.assertEqual(set(current["server_to_client"]), {(41400, 41499)})
        self.assertEqual(loss.main(["delete"]), 0)
        self.assertFalse(loss.exists())
        self.assertEqual(loss.main(["delete"]), 0)

    def test_server_port_reused_and_delete_guard(self):
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400"]), 0)
        self.assertEqual(loss.state()["server_port"], [22124])
        with redirect_stderr(StringIO()):
            self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400",
                                        "--server_port", "56850"]), 1)
        self.assertEqual(loss.main(["delete"]), 0)
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400",
                                    "--server_port", "56850"]), 0)
        self.assertEqual(loss.state()["server_port"], [56850])
        self.assertEqual(loss.main(["add", "192.0.2.1", "41000", "41200", "41400"]), 0)
        self.assertEqual(loss.state()["server_port"], [56850])
        with redirect_stderr(StringIO()):
            self.assertEqual(loss.main(["--server_port", "22124", "delete"]), 1)
        self.assertTrue(loss.exists())
        self.assertEqual(loss.main(["--server_port", "56850", "delete", "41200"]), 0)
        self.assertEqual(set(loss.state()["client_starts"]), {41000, 41400})
        self.assertEqual(loss.main(["delete"]), 0)

    def test_concurrent_adds_preserve_client_identity(self):
        commands = [[sys.executable, str(SCRIPT), "add", ip, "40000", "40200", "40400"]
                    for ip in ("192.0.2.1", "192.0.2.2")]
        with ExitStack() as stack:
            processes = [stack.enter_context(subprocess.Popen(
                command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True))
                         for command in commands]
            results = [process.communicate(timeout=15) for process in processes]
            self.assertEqual(sorted(process.returncode for process in processes), [0, 1])
            winner = next(index for index, process in enumerate(processes)
                          if not process.returncode)
            self.assertEqual(loss.client(loss.state()), loss.address(commands[winner][3]))
            self.assertTrue(any("client_ip does not match" in error for _, error in results))

    def test_missing_namespace_marker_skips_without_deleting(self):
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40200", "40400"]), 0)
        env = dict(os.environ, NFT_JAMULUS_TEST="1")
        env.pop("NFT_JAMULUS_HOST_NETNS", None)
        result = subprocess.run([sys.executable, str(Path(__file__).resolve()), "--integration"],
                                text=True, capture_output=True, check=False, env=env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("skipped", result.stderr)
        self.assertTrue(loss.exists())

    def test_ipv6_rejected_and_adjacent_ranges(self):
        with redirect_stderr(StringIO()) as error:
            self.assertEqual(loss.main(["add", "2001:0db8::1", "40000", "40100", "40200"]), 1)
        self.assertIn("Invalid IPv4 address: 2001:0db8::1", error.getvalue())
        self.assertFalse(loss.exists())
        self.assertEqual(loss.main(["add", "192.0.2.1", "40000", "40100", "40200"]), 0)
        current = loss.state()
        self.assertEqual(loss.client(current), loss.address("192.0.2.1"))
        self.assertEqual(set(current["client_starts"]), {40000, 40100, 40200})
        self.assertTrue(loss.contains(current["client_to_server_drop"], 40100))
        self.assertTrue(loss.contains(current["server_to_client"], 40200))
        self.assertEqual(loss.main(["delete", "40100"]), 0)
        current = loss.state()
        self.assertEqual(set(current["client_to_server_drop"]), {(40000, 40099)})
        self.assertEqual(set(current["server_to_client"]), {(40200, 40299)})

    def test_packets_follow_each_direction(self):
        subprocess.run(["ip", "link", "set", "dev", "lo", "up"], check=True)
        with patch.object(loss, "LOSS_PERCENT", 100):
            loss.main(["add", "127.0.0.1", "40000", "40200", "40400"])
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
            server.bind(("127.0.0.1", loss.SERVER_PORT))
            server.settimeout(0.2)
            for client_port, incoming, outgoing in ((40000, False, True), (40200, False, False),
                                                    (40400, True, False), (40600, True, True)):
                with self.subTest(client_port=client_port), \
                        socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
                    client.bind(("127.0.0.1", client_port))
                    client.settimeout(0.2)
                    client.sendto(b"test", ("127.0.0.1", loss.SERVER_PORT))
                    if incoming:
                        self.assertEqual(server.recvfrom(32)[0], b"test")
                    else:
                        with self.assertRaises(socket.timeout):
                            server.recvfrom(32)
                    if outgoing:
                        server.sendto(b"reply", ("127.0.0.1", client_port))
                        self.assertEqual(client.recvfrom(32)[0], b"reply")
                    else:
                        try:
                            server.sendto(b"reply", ("127.0.0.1", client_port))
                        except PermissionError:
                            continue
                        with self.assertRaises(socket.timeout):
                            client.recvfrom(32)

    def test_custom_server_port_isolated(self):
        subprocess.run(["ip", "link", "set", "dev", "lo", "up"], check=True)
        with patch.object(loss, "LOSS_PERCENT", 100):
            self.assertEqual(loss.main(["--server_port", "56850", "add", "127.0.0.1",
                                        "40000", "40200", "40400"]), 0)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
            server.bind(("127.0.0.1", 56850))
            server.settimeout(0.2)
            client.bind(("127.0.0.1", 40000))
            client.sendto(b"test", ("127.0.0.1", 56850))
            with self.assertRaises(socket.timeout):
                server.recvfrom(32)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
            server.bind(("127.0.0.1", 22124))
            server.settimeout(0.2)
            client.bind(("127.0.0.1", 40000))
            client.sendto(b"test", ("127.0.0.1", 22124))
            self.assertEqual(server.recvfrom(32)[0], b"test")

    def test_status_reports_real_counters_without_resetting(self):
        subprocess.run(["ip", "link", "set", "dev", "lo", "up"], check=True)
        with patch.object(loss, "LOSS_PERCENT", 100):
            self.assertEqual(loss.main(["add", "127.0.0.1", "40000", "40200", "40400"]), 0)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
            server.bind(("127.0.0.1", loss.SERVER_PORT))
            server.settimeout(0.2)
            client.bind(("127.0.0.1", 40000))
            client.sendto(b"test", ("127.0.0.1", loss.SERVER_PORT))
            with self.assertRaises(socket.timeout):
                server.recvfrom(32)
            server.sendto(b"reply", ("127.0.0.1", 40000))
        for _ in range(2):
            with patch("sys.stdout", new_callable=StringIO) as output:
                self.assertEqual(loss.main(["status"]), 0)
            text = output.getvalue()
            self.assertIn("Server UDP port: 22124", text)
            self.assertIn("40000-40099 (client-to-server)", text)
            self.assertIn("client-to-server: seen 1 packets / 32 bytes; "
                          "dropped 1 packets / 32 bytes", text)
            self.assertIn("server-to-client: seen 0 packets / 0 bytes; "
                          "dropped 0 packets / 0 bytes", text)


if __name__ == "__main__":
    if "--integration" in sys.argv:
        if os.environ.get("NFT_JAMULUS_TEST") != "1":
            sys.exit("integration tests must be launched by IntegrationLauncher")
        sys.argv.remove("--integration")
        unittest.main(defaultTest="IntegrationTests")
    else:
        suite = unittest.TestSuite([unittest.defaultTestLoader.loadTestsFromTestCase(UnitTests),
                                    unittest.defaultTestLoader.loadTestsFromTestCase(
                                        IntegrationLauncher)])
        result = unittest.TextTestRunner().run(suite)
        sys.exit(not result.wasSuccessful())
