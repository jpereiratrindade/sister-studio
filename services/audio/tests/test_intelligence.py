import importlib.util
import math
from pathlib import Path
import tempfile
import unittest
import wave
import numpy as np

spec = importlib.util.spec_from_file_location("worker", Path(__file__).resolve().parents[1] / "intelligence_worker.py")
worker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(worker)

class TestDSP(unittest.TestCase):
    def wav(self, path, data, rate=16000):
        with wave.open(str(path), "wb") as output:
            output.setnchannels(data.shape[1] if data.ndim == 2 else 1)
            output.setsampwidth(2)
            output.setframerate(rate)
            output.writeframes(data.astype("<i2").tobytes())
    def test_tone(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"audio.wav"
            tone=np.sin(2*math.pi*440*np.arange(16000)/16000)*16000
            self.wav(p,tone)
            v=worker.measure(p)
            self.assertEqual(v["dominant_hz"],440)
            self.assertAlmostEqual(v["duration_s"],1)
            self.assertAlmostEqual(v["rms_linear"],16000/32768/math.sqrt(2),places=3)
            self.assertEqual(len(v["waveform_peak"]),240)
    def test_silence(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"audio.wav";self.wav(p,np.zeros(16000))
            v=worker.measure(p);self.assertIsNone(v["dominant_hz"]);self.assertEqual(v["rms_linear"],0)
    def test_stereo_phase(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"audio.wav"
            tone=np.sin(2*math.pi*440*np.arange(16000)/16000)*16000
            self.wav(p,np.stack([tone,-tone],axis=1))
            self.assertEqual(worker.measure(p)["dominant_hz"],440)
    def test_limit(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"audio.wav";self.wav(p,np.zeros(31*8000),8000)
            with self.assertRaises(ValueError):worker.measure(p)
    def test_invalid(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"audio.wav";p.write_bytes(b"not audio")
            with self.assertRaises((wave.Error,EOFError)):worker.measure(p)
    def test_ir(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp);self.wav(p/"audio.wav",np.zeros(1000))
            (p/"prompt").write_text("Som%3F")
            result=worker.analyze(None,p,"dsp")
            self.assertEqual(result["schema"],"sis.audio-ir/1.0")
            self.assertEqual(result["semantic"]["state"],"not_requested")
            self.assertEqual(len(result["source_sha256"]),64)
    def test_mock_semantic(self):
        class FakeRuntime:
            def semantic(self,path,prompt):
                return {"state":"complete","text":"simulated","model":worker.MODEL,
                        "prompt":prompt,"precision":"fp16","architecture":"gfx1100",
                        "elapsed_s":0.0,"peak_allocated_gib":0.0,"cooperative_lease":False,
                        "classification":"unverified_interpretation"}
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp);self.wav(p/"audio.wav",np.zeros(1000))
            (p/"prompt").write_text("Som%3F")
            result=worker.analyze(FakeRuntime(),p,"semantic")
            self.assertEqual(result["semantic"]["text"],"simulated")
            self.assertTrue(result["uncertainties"])
    def test_semantic_error_preserves_dsp(self):
        class BrokenRuntime:
            def semantic(self,path,prompt): raise RuntimeError("simulated failure")
            def close(self): pass
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp);self.wav(p/"audio.wav",np.zeros(1000))
            (p/"prompt").write_text("Som%3F")
            result=worker.analyze(BrokenRuntime(),p,"semantic")
            self.assertEqual(result["semantic"]["state"],"error")
            self.assertEqual(result["evidence"]["rms_linear"],0)

    def test_diagnostics_clipping(self):
        with tempfile.TemporaryDirectory() as temp:
            p = Path(temp) / "clipping.wav"
            data = np.zeros(16000)
            data[::200] = 32767
            self.wav(p, data)

            result = worker.measure(p)
            diagnostics = result["diagnostics"]

            self.assertGreater(diagnostics["clipping_ratio"], 0)
            self.assertGreaterEqual(diagnostics["silence_ratio"], 0)
            self.assertGreaterEqual(diagnostics["dynamic_range_db"], 0)

    def test_diagnostics_silence(self):
        with tempfile.TemporaryDirectory() as temp:
            p = Path(temp) / "silence.wav"
            self.wav(p, np.zeros(16000))

            diagnostics = worker.measure(p)["diagnostics"]

            self.assertEqual(diagnostics["clipping_ratio"], 0)
            self.assertEqual(diagnostics["silence_ratio"], 1)
            self.assertEqual(diagnostics["transient_count"], 0)

    def test_diagnostics_transients(self):
        with tempfile.TemporaryDirectory() as temp:
            p = Path(temp) / "transients.wav"
            data = np.zeros(16000)

            for index in (1000, 4000, 7000, 10000, 13000):
                data[index:index + 80] = 24000

            self.wav(p, data)

            diagnostics = worker.measure(p)["diagnostics"]

            self.assertGreaterEqual(
                diagnostics["transient_count"], 5
            )
            self.assertGreater(
                diagnostics["silence_ratio"], 0
            )

if __name__=="__main__":unittest.main()
