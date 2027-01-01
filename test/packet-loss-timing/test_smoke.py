#!/usr/bin/env python3
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

"""Focused tests for raw-audio smoke observation."""

import math
import struct
import unittest

import smoke


def frame(message_id, counter, body):
    """Build a test protocol frame."""
    data = struct.pack("<HHBH", 0, message_id, counter, len(body)) + body
    return data + smoke.crc(data).to_bytes(2, "little")


def raw(samples=64, phase=0):
    """Build an interleaved, known stereo signal."""
    return b"".join(struct.pack("=hh", *(round(32768 * amplitude *
                                              math.sin(2 * math.pi * frequency *
                                                        (i + phase) / smoke.SAMPLE_RATE))
                                         for frequency, amplitude in
                                         zip(smoke.FREQUENCIES, smoke.AMPLITUDES)))
                    for i in range(samples))


class SmokeTests(unittest.TestCase):
    """Check wire parsing and direction verification without running JACK."""

    def test_validates_protocol_crc_and_length(self):
        packet = frame(36, 7, b"")
        self.assertEqual(smoke.protocol(packet), (36, 7, b""))
        self.assertIsNone(smoke.protocol(packet[:-1]))
        damaged = bytearray(packet)
        damaged[-1] ^= 1
        self.assertIsNone(smoke.protocol(damaged))
        self.assertIsNone(smoke.protocol(raw()))

    def test_transport_body_and_rejects_invalid_lengths(self):
        body = struct.pack("<IHBIHHI", 257, 1, 2, 48000, 3, 1, 0)
        self.assertEqual(smoke.properties(body), {"base_size": 257, "factor": 1, "channels": 2,
                                                  "sample_rate": 48000, "codec": 3, "flags": 1,
                                                  "argument": 0, "samples": 64})
        with self.assertRaises(ValueError):
            smoke.properties(body[:-1])

    def test_direction_distinguishes_pcm_counter_and_gaps(self):
        transport = {"base_size": 257, "factor": 1, "channels": 2, "flags": 1, "samples": 64}
        direction = smoke.Direction()
        for index, sequence in enumerate((254, 255, 0, 1)):
            observed = direction.observe(raw(phase=index * 64) + bytes([sequence]), transport)
            self.assertEqual(observed["sequence"], sequence)
            self.assertEqual(observed["length"], 257)
        summary = direction.summary()
        self.assertEqual(summary["packets"], 4)
        self.assertEqual(summary["signal_packets"], 4)
        self.assertEqual(summary["sequence_gaps"], 0)
        self.assertAlmostEqual(summary["tone_amplitude"][0], 0.25, places=2)
        self.assertAlmostEqual(summary["tone_amplitude"][1], 0.20, places=2)
        direction.observe(raw() + b"\3", transport)
        self.assertEqual(direction.summary()["sequence_gaps"], 1)

    def test_silence_and_wrong_packet_size_do_not_count(self):
        transport = {"base_size": 257, "factor": 1, "channels": 2, "flags": 1, "samples": 64}
        direction = smoke.Direction()
        self.assertIsNone(direction.observe(b"x", transport))
        direction.observe(bytes(256) + b"\0", transport)
        summary = direction.summary()
        self.assertEqual(summary["signal_packets"], 0)
        self.assertEqual(summary["rms"], [0, 0])
        self.assertFalse(smoke.valid_direction(summary))

    def test_jack_requires_actual_buffer_size_and_both_channels(self):
        self.assertTrue(smoke.valid_jack({"size": 64, "frames": 40, "left_peak": 0.25,
                                          "right_peak": 0.20, "left_window_rms": 0.17,
                                          "right_window_rms": 0.14}))
        self.assertFalse(smoke.valid_jack({"size": 128, "frames": 40, "left_peak": 0.25,
                                           "right_peak": 0.20, "left_window_rms": 0.17,
                                           "right_window_rms": 0.14}))

    def test_optional_jitter_changes_both_endpoint_settings_only_when_requested(self):
        self.assertEqual(smoke.client_ini(None), smoke.CLIENT_INI)
        config = smoke.client_ini(1)
        self.assertIn("<jitbuf>1</jitbuf>", config)
        self.assertIn("<jitbufserver>1</jitbufserver>", config)
        self.assertIn("<autojitbuf>0</autojitbuf>", config)

    def test_raw_frame_and_mono_selectors_preserve_defaults(self):
        self.assertIn("<prefsndcrdbufidx>2</prefsndcrdbufidx>", smoke.client_ini(None, 128, 1))
        self.assertIn("<audiochannels>0</audiochannels>", smoke.client_ini(None, 128, 1))
        self.assertIn("<audiochannels>2</audiochannels>", smoke.client_ini(None, 128, 2))
        self.assertIn("<prefsndcrdbufidx>1</prefsndcrdbufidx>", smoke.client_ini(None, 64, 2))
        direction = smoke.Direction()
        transport = {"base_size": 257, "factor": 1, "channels": 1, "flags": 1, "samples": 128}
        data = b"".join(struct.pack("=h", round(32768 * 0.25 *
                                               math.sin(2 * math.pi * 440 * index / 48000)))
                        for index in range(128))
        for sequence in range(4):
            self.assertEqual(direction.observe(data + bytes([sequence]), transport)["sequence"],
                             sequence)
        self.assertEqual(len(direction.summary()["peak"]), 1)


if __name__ == "__main__":
    unittest.main()
