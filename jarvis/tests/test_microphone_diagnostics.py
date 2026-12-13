"""PCM input evidence stays cheap, bounded and separate from wake admission."""
from array import array
import importlib.util
import math
from pathlib import Path
import sys
import tracemalloc
import unittest

from microphone_diagnostics import MicrophoneDiagnostics


def pcm(samples):
    values = array("h", samples)
    if sys.byteorder != "little":
        values.byteswap()
    return values.tobytes()


class MicrophoneDiagnosticsTests(unittest.TestCase):
    def meter(self, **kwargs):
        events = []
        meter = MicrophoneDiagnostics(lambda event, **fields: events.append((event, fields)), **kwargs)
        return meter, events

    def test_silent_pcm_and_missing_pcm_are_distinct(self):
        meter, events = self.meter()
        self.assertEqual(meter.summary()["reason"], "no_audio")
        meter.feed(bytes(32000), now=100)
        self.assertEqual(meter.summary()["reason"], "no_sound")
        self.assertEqual(meter.summary()["audioMs"], 1000)
        self.assertEqual(events[0][1]["level"], 0)
        self.assertEqual(events[0][1]["peak"], 0)
        self.assertFalse(events[0][1]["speech"])

    def test_rms_peak_and_device_are_finite_normalized_pcm_values(self):
        meter, events = self.meter(device="hw:2,0")
        meter.feed(pcm([-32768, 32767, 0, 0]), speech=True, phase="hearing", now=100)
        event, fields = events[0]
        self.assertEqual(event, "microphone_level")
        self.assertAlmostEqual(fields["level"], math.sqrt((32768**2 + 32767**2) / 4) / 32768)
        self.assertEqual(fields["peak"], 1)
        self.assertEqual(fields["device"], "hw:2,0")
        self.assertEqual(fields["phase"], "hearing")
        self.assertTrue(fields["speech"])
        for key in ("level", "peak"):
            self.assertTrue(math.isfinite(fields[key]))
            self.assertGreaterEqual(fields[key], 0)
            self.assertLessEqual(fields[key], 1)

    def test_low_input_and_audible_non_speech_noise_do_not_claim_a_wake(self):
        meter, _ = self.meter()
        meter.feed(pcm([20, -20] * 512), now=100)
        self.assertEqual(meter.summary()["reason"], "too_quiet")
        meter.reset()
        meter.feed(pcm([8000, -8000] * 512), now=101)
        self.assertEqual(meter.summary()["reason"], "no_speech")
        self.assertEqual(meter.summary(wake_accepted=True)["reason"], "no_speech")
        self.assertEqual(meter.summary()["speechMs"], 0)

    def test_recent_silence_does_not_keep_an_earlier_loud_level_alive(self):
        meter, _ = self.meter()
        meter.feed(pcm([16000, -16000] * 256), speech=True, now=100)
        self.assertGreater(meter.last_level, .4)
        self.assertGreater(meter.last_peak, .4)
        meter.feed(bytes(1024), now=101)
        self.assertEqual(meter.last_level, 0)
        self.assertEqual(meter.last_peak, 0)
        self.assertGreater(meter.summary()["maxLevel"], .4)
        self.assertGreater(meter.summary()["maxPeak"], .4)
        meter.reset()
        self.assertEqual(meter.last_level, 0)
        self.assertEqual(meter.last_peak, 0)

    def test_vad_activity_and_accepted_wake_are_separate_evidence(self):
        meter, _ = self.meter()
        meter.feed(pcm([1000, -1000] * 256), speech=True, now=100)
        self.assertEqual(meter.summary()["reason"], "no_accepted_wake")
        self.assertEqual(meter.summary(wake_accepted=True)["reason"], "speech_detected")
        self.assertEqual(meter.summary()["speechMs"], 32)
        self.assertEqual(meter.summary(suppressed=True)["reason"], "suppressed")

    def test_event_rate_is_bounded_and_window_retains_peak_and_activity(self):
        meter, events = self.meter()
        for index in range(1001):
            meter.feed(pcm([12000 if index == 3 else 1000] * 16),
                       speech=index == 3, phase="waiting_wake", now=100 + index / 1000)
        self.assertEqual(len(events), 5)  # t=0,.25,.5,.75,1; never a per-frame flood.
        self.assertEqual(events[1][1]["peak"], 12000 / 32768)
        self.assertTrue(events[1][1]["speech"])
        self.assertFalse(events[2][1]["speech"])
        meter.feed(pcm([1000] * 16), now=99)
        self.assertEqual(len(events), 5)  # A clock regression cannot add emissions.

    def test_odd_pipe_reads_preserve_samples_without_retaining_a_recording(self):
        meter, events = self.meter()
        data = pcm([-32768, 12345, -12345, 32767])
        for index in range(len(data)):
            meter.feed(data[index:index + 1], speech=True, now=100 + index)
        self.assertEqual(meter.summary()["sampleCount"], 4)
        self.assertEqual(meter.summary()["maxPeak"], 1)
        self.assertIsNone(meter._partial_byte)
        self.assertFalse(any(isinstance(value, (bytes, bytearray, list, array)) for value in vars(meter).values()))

    def test_large_input_uses_bounded_temporary_memory_and_no_output_queue(self):
        meter = MicrophoneDiagnostics(lambda *_args, **_fields: None)
        data = pcm([2000, -2000] * (128 * 1024))
        tracemalloc.start()
        try:
            meter.feed(data, speech=True, now=100)
            _, peak = tracemalloc.get_traced_memory()
        finally:
            tracemalloc.stop()
        self.assertLess(peak, 256 * 1024)
        self.assertEqual(meter.summary()["sampleCount"], len(data) // 2)
        self.assertLessEqual(meter._window_samples, len(data) // 2)

    def test_reset_discards_previous_peak_partial_byte_and_speech(self):
        meter, events = self.meter()
        meter.feed(pcm([32000] * 16) + b"x", speech=True, now=100)
        meter.reset(now=101)
        self.assertEqual(meter.summary()["reason"], "no_audio")
        self.assertIsNone(meter._partial_byte)
        meter.feed(bytes(32), now=101)
        self.assertEqual(meter.summary()["reason"], "no_sound")
        self.assertEqual(events[-1][1]["peak"], 0)
        self.assertFalse(events[-1][1]["speech"])

    def test_recognition_resets_cannot_bypass_meter_rate_limit(self):
        meter, events = self.meter()
        meter.feed(pcm([1000] * 16), now=100)
        for index in range(1, 25):
            meter.reset()
            meter.feed(pcm([1000] * 16), now=100 + index / 100)
        self.assertEqual(len(events), 1)
        meter.feed(pcm([1000] * 16), now=100.25)
        self.assertEqual(len(events), 2)

    def test_invalid_input_and_time_do_not_create_invalid_ui_values(self):
        meter, events = self.meter()
        for now in (float("nan"), float("inf"), True, "100"):
            with self.assertRaises(ValueError):
                meter.feed(bytes(32), now=now)
        with self.assertRaises(ValueError):
            meter.feed("not PCM", now=100)
        self.assertEqual(events, [])
        self.assertEqual(meter.summary()["sampleCount"], 0)

    def test_helper_imports_only_standard_library(self):
        source = Path(__file__).resolve().parents[1] / "microphone_diagnostics.py"
        spec = importlib.util.spec_from_file_location("isolated_microphone_diagnostics", source)
        module = importlib.util.module_from_spec(spec)
        before = set(sys.modules)
        spec.loader.exec_module(module)
        introduced = set(sys.modules) - before
        self.assertFalse(introduced & {"numpy", "onnxruntime", "torch", "vosk"})


if __name__ == "__main__":
    unittest.main()
