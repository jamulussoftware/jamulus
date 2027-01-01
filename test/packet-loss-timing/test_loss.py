#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Focused tests for deterministic raw-audio UDP loss."""

import argparse
import io
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import ANY, Mock, call, patch

import loss
import smoke
import test_smoke


def transport(flags=1, factor=1, samples=64, channels=2):
    """Create the transport fields used by the injector."""
    return {"base_size": samples * channels * 2 + flags, "factor": factor, "channels": channels,
            "flags": flags, "samples": samples, "sample_rate": 48000}


def raw(sequence, flags=1, phase=0):
    """Build one non-silent raw stereo frame with an optional trailing counter."""
    return test_smoke.raw(phase=phase) + (bytes([sequence]) if flags else b"")


def interpolated(previous, following):
    """Create the branch's single-frame concealment from neighbouring PCM."""
    before = struct.unpack("=128h", previous[:-1])
    after = struct.unpack("=128h", following[:-1])
    values = [before[index % 2 + 126] * (64 - index // 2) +
              after[index % 2] * (index // 2 + 1) for index in range(128)]
    return struct.pack("=128h", *(value // 65 if value >= 0 else -((-value) // 65)
                                 for value in values)) + bytes([(previous[-1] + 1) % 256])


def samples(data):
    """Select the samples captured by JACK from raw stereo PCM."""
    values = struct.unpack("=128h", data[:-1])
    return [[values[index * 2 + channel] / 32768 for index in loss.sample_positions(64)]
            for channel in range(2)]


def scaled(data, gain):
    """Scale known PCM without modifying its sequence counter."""
    values = struct.unpack("=128h", data[:-1])
    return struct.pack("=128h", *(round(value * gain) for value in values)) + data[-1:]


def faded(data):
    """Create the first 16 samples of a faded recovery frame."""
    values = list(struct.unpack("=128h", data[:-1]))
    for index in range(32):
        numerator = values[index] * (index // 2 + 1)
        values[index] = numerator // 16 if numerator >= 0 else -((-numerator) // 16)
    return struct.pack("=128h", *values) + data[-1:]


def session_at(directory, direction, schedule):
    """Prepare an injector without launching any child processes."""
    args = argparse.Namespace(direction=direction, schedule=loss.parse_schedule(schedule),
                              mode="sequence", schedule_id="fixed", duration=0.1, warmup=0.1,
                              pre_fade=False, delay_next=0)
    session = loss.LossSession("main", Path("binary"), Path(directory), args, {})
    session.transport = transport()
    session.front, session.back = Mock(), Mock()
    session.client, session.server = ("127.0.0.1", 1), ("127.0.0.1", 2)
    session.loss_log = io.StringIO()
    session.schedule.arm()
    (Path(directory) / "jack.log").touch()
    return session


def send(session, direction, data, timestamp):
    """Send a synthetic datagram at a known monotonic timestamp."""
    with patch("loss.time.monotonic_ns", return_value=timestamp):
        session.forward(data, direction, io.StringIO())


def controls(session):
    """Supply one forwarded control frame per direction."""
    for direction in loss.DIRECTIONS:
        send(session, direction, test_smoke.frame(36, 1, b""), 0)


def jack_frame(index, timestamp, data):
    """Build one synthetic JACK capture frame."""
    return {"index": index, "timestamp_ns": timestamp,
            "peak": [max(map(abs, channel)) for channel in samples(data)],
            "positions": loss.sample_positions(64), "samples": samples(data)}


class LossTests(unittest.TestCase):
    """Exercise scheduling and fallback independently of JACK."""

    def test_128_positions_straddle_fade_and_final_samples(self):
        self.assertEqual(loss.sample_positions(64), [0, 1, 2, 15, 16, 32, 62, 63])
        self.assertEqual(loss.sample_positions(128), [0, 1, 2, 15, 16, 32, 126, 127])

    def test_wrap_and_direction_select_once_after_arm(self):
        schedule = loss.LossSchedule(("client_to_server",), loss.parse_schedule("254-1"))
        for sequence in (254, 255, 0, 1):
            event = schedule.decide(raw(sequence), "client_to_server", transport())
            self.assertEqual(event["action"], "forward")
        schedule.arm()
        for sequence in (253, 254, 255, 0, 1, 2):
            action = schedule.decide(raw(sequence), "client_to_server", transport())
            self.assertEqual(action["action"], "drop" if sequence not in (253, 2)
                             else "forward")
            if action["action"] == "drop":
                self.assertEqual(action["sequence"], sequence)
                self.assertEqual(action["group"], 0)
        self.assertEqual(schedule.decide(raw(255), "client_to_server", transport())["action"],
                         "forward")
        self.assertEqual(schedule.decide(raw(255), "server_to_client", transport())["action"],
                         "forward")
        self.assertEqual(schedule.missing(), {})

    def test_legacy_fallback_is_explicit_and_counts_only_counterless_audio(self):
        schedule = loss.LossSchedule(("client_to_server",), loss.parse_schedule("1-2"))
        schedule.arm()
        for _ in range(3):
            event = schedule.decide(raw(1, 0), "client_to_server", transport(0))
            self.assertEqual(event["action"], "forward")
        self.assertEqual(schedule.missing(), {"client_to_server": [1, 2]})
        legacy = loss.LossSchedule(("client_to_server",), loss.parse_schedule("1-2"),
                                   "observed-order")
        legacy.arm()
        event = legacy.decide(raw(1), "client_to_server", transport())
        self.assertEqual(event["action"], "forward")
        self.assertEqual(legacy.decide(test_smoke.frame(36, 2, b""), "client_to_server",
                                       transport(0))["kind"], "control")
        self.assertEqual(legacy.decide(raw(0, 0), "client_to_server", transport(0))["order"], 0)
        for order in (1, 2):
            event = legacy.decide(raw(0, 0), "client_to_server", transport(0))
            self.assertEqual(event["action"], "drop")
            self.assertEqual(event["order"], order)
            self.assertNotIn("sequence", event)
        self.assertEqual(legacy.decide(raw(0, 0), "client_to_server", transport(0))["action"],
                         "forward")
        self.assertEqual(legacy.missing(), {})

    def test_control_crc_size_and_opus_are_not_dropped(self):
        schedule = loss.LossSchedule(loss.DIRECTIONS, loss.parse_schedule("0-255"))
        schedule.arm()
        for direction in loss.DIRECTIONS:
            packet = test_smoke.frame(36, 9, b"")
            event = schedule.decide(packet, direction, transport())
            self.assertEqual((event["action"], event["kind"], event["message"]),
                             ("forward", "control", 36))
            self.assertEqual(schedule.decide(b"x" * 257, direction, None)["kind"], "other")
            self.assertEqual(schedule.decide(b"x" * 255, direction, transport())["kind"], "other")
            event = schedule.decide(b"x" * 257, direction, transport(1, samples=128))
            self.assertEqual(event["kind"], "other")
        self.assertTrue(all(len(values) == 256 for values in schedule.missing().values()))

    def test_multiple_frames_in_a_packet_expose_each_sequence(self):
        schedule = loss.LossSchedule(("server_to_client",), loss.parse_schedule("10,11"))
        schedule.arm()
        data = raw(10) + raw(11)
        event = schedule.decide(data, "server_to_client", transport(factor=2))
        self.assertEqual(event["sequences"], [10, 11])
        self.assertEqual(event["selected"], [10, 11])
        self.assertEqual(event["action"], "drop")
        self.assertEqual(schedule.missing(), {})

    def test_injector_forwards_unchanged_or_does_not_send(self):
        args = argparse.Namespace(direction="both", schedule=[[42]], mode="sequence",
                                  schedule_id="fixed")
        with tempfile.TemporaryDirectory() as directory:
            session = loss.LossSession("main", Path("binary"), Path(directory), args, {})
            session.transport = transport()
            session.front, session.back = Mock(), Mock()
            session.client, session.server = ("127.0.0.1", 1), ("127.0.0.1", 2)
            session.loss_log, packet_log = io.StringIO(), io.StringIO()
            session.schedule.arm()
            data = raw(42)
            session.forward(data, "client_to_server", packet_log)
            session.back.sendto.assert_not_called()
            data = raw(43)
            session.forward(data, "client_to_server", packet_log)
            session.back.sendto.assert_called_once_with(data, session.server)
            control = test_smoke.frame(20, 5, struct.pack("<IHBIHHI", 257, 1, 2, 48000, 3, 1, 0))
            session.forward(control, "server_to_client", packet_log)
            session.front.sendto.assert_called_once_with(control, session.client)
            self.assertEqual(len(session.events), 3)
            self.assertEqual(session.events[-1]["kind"], "control")

    def test_bounded_silence_requires_consecutive_frames(self):
        records = [{"timestamp_ns": index, "peak": [0, 0]} for index in range(8)]
        records[3]["peak"] = [0.02, 0]
        self.assertEqual(loss.silent_window(records, 0, 8), (True, 4))
        self.assertEqual(loss.silent_window(records, 0, 3), (False, 3))
        self.assertEqual(loss.silent_window(records, 8, 9), (False, 0))

    def test_combined_loss_observes_server_echo_before_reverse_drop(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "both", "42-45")
            controls(session)
            for sequence in range(42, 46):
                send(session, "client_to_server", raw(sequence), sequence * 1_000_000)
                send(session, "server_to_client", bytes(256) + bytes([sequence]),
                     (sequence + 4) * 1_000_000)
            frames = [jack_frame(index, (index + 48) * 1_000_000, bytes(256) + b"\0")
                      for index in range(4)]
            with patch("loss.capture_frames", return_value=frames):
                result = session.verification()
            self.assertEqual(result["dropped"], {"client_to_server": 4, "server_to_client": 4})
            self.assertTrue(result["endpoint_silence"]["client_to_server/0"]["passed"])
            self.assertTrue(result["endpoint_silence"]["server_to_client/0"]["passed"])
            self.assertTrue(result["passed"], result["failures"])

    def test_single_loss_verifies_silence_and_interpolation_at_receiver(self):
        for direction in loss.DIRECTIONS:
            for concealed in (False, True):
                with self.subTest(direction=direction, concealed=concealed), \
                     tempfile.TemporaryDirectory() as directory:
                    session = session_at(directory, direction, "42")
                    session.name = "branch" if concealed else "main"
                    controls(session)
                    previous = raw(41, phase=0)
                    selected = raw(42, phase=64)
                    following = raw(43, phase=128)
                    send(session, direction, previous, 1_000_000)
                    send(session, direction, selected, 2_000_000)
                    send(session, direction, following, 3_000_000)
                    if concealed:
                        receiver = interpolated(previous, following)
                    else:
                        receiver = bytes(256) + b"\x2a"
                    if direction == "client_to_server":
                        send(session, "server_to_client", receiver, 4_000_000)
                        send(session, "server_to_client", following, 5_500_000)
                        frames = []
                    else:
                        frames = [jack_frame(0, 4_000_000, receiver),
                                  jack_frame(1, 5_500_000, following)]
                    with patch("loss.capture_frames", return_value=frames):
                        result = session.verification()
                    self.assertTrue(result["passed"], result["failures"])
                    self.assertEqual(result["receiver_checks"][direction + "/0"]["sequence"], 42)
                    self.assertEqual(result["receiver_checks"][direction + "/0"]["matched"],
                                     "interpolation" if concealed else "silence")
                    self.assertEqual(result["receiver_checks"][direction + "/0"]["recovery"]
                                     ["matched"], "ordinary")

    def test_single_loss_rejects_forwarded_audio_or_missing_receiver_evidence(self):
        for receiver in (raw(42, phase=64), None):
            with self.subTest(receiver=receiver), tempfile.TemporaryDirectory() as directory:
                session = session_at(directory, "client_to_server", "42")
                controls(session)
                send(session, "client_to_server", raw(41, phase=0), 1_000_000)
                send(session, "client_to_server", raw(42, phase=64), 2_000_000)
                send(session, "client_to_server", raw(43, phase=128), 3_000_000)
                if receiver is not None:
                    send(session, "server_to_client", receiver, 4_000_000)
                with patch("loss.capture_frames", return_value=[]):
                    result = session.verification()
                self.assertFalse(result["passed"])
                self.assertFalse(result["receiver_checks"]["client_to_server/0"]["passed"])

    def test_server_echo_accounts_for_fade_gain_when_matching_single_loss(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "client_to_server", "42")
            session.name = "branch"
            controls(session)
            previous = raw(41, phase=0)
            selected = raw(42, phase=64)
            following = raw(43, phase=128)
            send(session, "client_to_server", previous, 1_000_000)
            send(session, "client_to_server", selected, 2_000_000)
            send(session, "client_to_server", following, 3_000_000)
            send(session, "server_to_client", scaled(raw(40), 0.7), 1_500_000)
            send(session, "server_to_client", scaled(interpolated(previous, following), 0.7),
                 4_000_000)
            send(session, "server_to_client", scaled(following, 0.7), 5_500_000)
            send(session, "server_to_client", scaled(raw(44), 0.7), 6_000_000)
            with patch("loss.capture_frames", return_value=[]):
                result = session.verification()
            self.assertTrue(result["passed"], result["failures"])
            self.assertAlmostEqual(result["receiver_checks"]["client_to_server/0"]["gain"][0],
                                   0.7, places=2)
            self.assertEqual(result["receiver_checks"]["client_to_server/0"]["recovery"]
                             ["matched"], "ordinary")

    def test_recovery_verifies_the_current_fade_but_not_on_the_pre_fade_control(self):
        for direction in loss.DIRECTIONS:
            for pre_fade in (False, True):
                with self.subTest(direction=direction, pre_fade=pre_fade), \
                     tempfile.TemporaryDirectory() as directory:
                    session = session_at(directory, direction, "42")
                    session.name = "branch"
                    session.args.pre_fade = pre_fade
                    controls(session)
                    previous = raw(41, phase=0)
                    selected = raw(42, phase=64)
                    following = raw(43, phase=128)
                    send(session, direction, previous, 1_000_000)
                    send(session, direction, selected, 2_000_000)
                    send(session, direction, following, 3_000_000)
                    receiver = (following if pre_fade else faded(following))
                    if direction == "client_to_server":
                        send(session, "server_to_client", interpolated(previous, following),
                             4_000_000)
                        send(session, "server_to_client", receiver, 5_500_000)
                        frames = []
                    else:
                        frames = [jack_frame(0, 4_000_000, interpolated(previous, following)),
                                  jack_frame(1, 5_500_000, receiver)]
                    with patch("loss.capture_frames", return_value=frames):
                        result = session.verification()
                    recovery = result["receiver_checks"][direction + "/0"]["recovery"]
                    self.assertEqual(recovery["matched"], "ordinary" if pre_fade else "fade")
                    self.assertEqual(recovery["expected_for_revision"], pre_fade)
                    self.assertEqual(result["passed"], pre_fade)

    def test_recovery_requires_adjacent_pcm_and_rejects_an_unexpected_fade_on_main(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "server_to_client", "42")
            controls(session)
            send(session, "server_to_client", raw(41), 1_000_000)
            send(session, "server_to_client", raw(42, phase=64), 2_000_000)
            following = raw(43, phase=128)
            send(session, "server_to_client", following, 3_000_000)
            for frames in ([], [jack_frame(0, 4_000_000, bytes(256) + b"\0")],
                           [jack_frame(0, 4_000_000, bytes(256) + b"\0"),
                            jack_frame(1, 5_500_000, faded(following))]):
                with patch("loss.capture_frames", return_value=frames):
                    result = session.verification()
                self.assertFalse(result["passed"])
            self.assertEqual(result["receiver_checks"]["server_to_client/0"]["recovery"]
                             ["matched"], "fade")

    def test_recovery_fades_when_missing_frame_had_no_lookahead(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "server_to_client", "42")
            session.name = "branch"
            controls(session)
            previous = raw(41)
            send(session, "server_to_client", previous, 1_000_000)
            send(session, "server_to_client", raw(42, phase=64), 2_000_000)
            following = raw(43, phase=128)
            send(session, "server_to_client", following, 3_000_000)
            concealed = interpolated(previous, bytes(257))
            frames = [jack_frame(0, 4_000_000, concealed),
                      jack_frame(1, 5_500_000, faded(following))]
            with patch("loss.capture_frames", return_value=frames):
                result = session.verification()
            check = result["receiver_checks"]["server_to_client/0"]
            self.assertEqual(check["matched"], "interpolation_zero")
            self.assertEqual(check["recovery"]["matched"], "fade")
            self.assertTrue(check["recovery"]["expected_for_revision"])
            self.assertTrue(result["passed"])

    def test_delay_next_holds_later_audio_in_order_without_dropping_it(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "client_to_server", "42")
            session.args.delay_next = 16
            send(session, "client_to_server", raw(42), 1_000_000)
            send(session, "client_to_server", raw(43), 2_000_000)
            send(session, "client_to_server", raw(44), 3_000_000)
            session.back.sendto.assert_not_called()
            with patch("loss.time.monotonic_ns", return_value=4_000_000):
                self.assertAlmostEqual(session.receive_timeout(), 0.014)
            with patch("loss.time.monotonic_ns", return_value=18_000_000):
                self.assertAlmostEqual(session.receive_timeout(), 0.001)
            self.assertEqual(session.back.sendto.call_args_list, [call(raw(43), session.server)])
            with patch("loss.time.monotonic_ns", return_value=19_000_000):
                self.assertEqual(session.receive_timeout(), 0.1)
            self.assertEqual(session.back.sendto.call_args_list[-1], call(raw(44), session.server))
            self.assertEqual(session.events[1]["action"], "forward")
            self.assertIn('"action": "forwarded-delayed"', session.loss_log.getvalue())

    def test_multiframe_counts_datagrams_but_verifies_each_selected_group(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "server_to_client", "10,11")
            session.transport = transport(factor=2)
            controls(session)
            send(session, "server_to_client", raw(10) + raw(11), 1_000_000)
            frames = [jack_frame(index, (index + 2) * 1_000_000, bytes(256) + b"\0")
                      for index in range(4)]
            with patch("loss.capture_frames", return_value=frames):
                result = session.verification()
            self.assertEqual(result["dropped"]["server_to_client"], 1)
            self.assertEqual(result["selected"]["server_to_client"], 2)
            self.assertEqual(result["groups"]["server_to_client/0"]["selected"], [10])
            self.assertEqual(result["groups"]["server_to_client/1"]["selected"], [11])
            self.assertTrue(result["passed"], result["failures"])

    def test_run_observes_after_last_drop_even_when_duration_is_short(self):
        with tempfile.TemporaryDirectory() as directory:
            session = session_at(directory, "client_to_server", "42")
            session.start = Mock()
            session.wait_connected = Mock()

            def observe(_packet_log, duration):
                if duration == 0.1 and observe.calls == 1:
                    session.events.append({"action": "drop", "timestamp_ns": 900_000_000})
                observe.calls += 1

            observe.calls = 0
            session.observe_for = Mock(side_effect=observe)
            with patch("loss.time.monotonic_ns", return_value=1_000_000_000):
                session.run(None, io.StringIO())
            self.assertEqual(session.observe_for.call_args_list[-1], call(ANY, 0.02))

    def test_rejects_invalid_schedules(self):
        for value in ("256", "-1", "3-2-1", "1,1", "x"):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                loss.parse_schedule(value)

    def test_smoke_parser_rejects_bad_crc(self):
        data = test_smoke.frame(36, 1, b"")
        self.assertEqual(smoke.protocol(data), (36, 1, b""))
        self.assertIsNone(smoke.protocol(data[:-1] + bytes([data[-1] ^ 1])))


if __name__ == "__main__":
    unittest.main()
