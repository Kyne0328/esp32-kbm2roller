import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from analyze_input_trace import TraceError, load
from replay_input_trace import replay, write_replay


def packet(time, stage, kind="keyboard", **data):
    return {"timestamp_us": time, "stage": stage, "kind": kind, **data}


class TestTraceReplay(unittest.TestCase):
    def test_preserves_press_release_and_relative_timing(self):
        with tempfile.TemporaryDirectory() as dirname:
            src, dst = (Path(dirname) / name for name in ("source.jsonl", "replay.jsonl"))
            rows = [
                packet(1000, "physical", keys=[4], modifiers=0),
                packet(1040, "emitted", keys=[4]),
                packet(1050, "physical", keys=[]),
                packet(1070, "emitted", keys=[]),
                packet(1090, "physical", "mouse", buttons=1, dx=10, dy=-3, wheel=0),
            ]
            src.write_text("\n".join(json.dumps(row) for row in rows) + "\n",
                           encoding="utf-8")
            self.assertEqual(write_replay(src, dst), 3)
            got = [json.loads(row) for row in dst.read_text(encoding="utf-8").splitlines()]
            self.assertEqual([r["timestamp_us"] for r in got], [0, 50, 90])
            self.assertEqual([r["kind"] for r in got], ["keyboard", "keyboard", "mouse"])
            self.assertEqual(got[-1]["dx"], 10)
            self.assertEqual(got[-1]["dy"], -3)
            self.assertEqual(got[-1]["stage"], "physical")
            self.assertEqual(len(load(dst)), 3)

    def test_can_select_emitted(self):
        decoded = [
            (10, "physical", "consumer", 0),
            (20, "emitted", "consumer", 233),
            (25, "emitted", "consumer", 0),
        ]
        self.assertEqual(list(replay(decoded, "emitted")), [
            packet(0, "physical", "consumer", usage=233),
            packet(5, "physical", "consumer", usage=0)
        ])

    def test_errors_do_not_overwrite_original(self):
        with tempfile.TemporaryDirectory() as dirname:
            p = Path(dirname) / "capture.jsonl"
            p.write_text(json.dumps(packet(0, "physical", keys=[])) + "\n")
            original = p.read_bytes()
            with self.assertRaisesRegex(TraceError, "overwrite"):
                write_replay(p, p)
            self.assertEqual(p.read_bytes(), original)
            with self.assertRaisesRegex(TraceError, "no events"):
                write_replay(p, Path(dirname) / "out.jsonl", "emitted")

    def test_rejects_corrupt_trace(self):
        with tempfile.TemporaryDirectory() as dirname:
            src, dst = Path(dirname) / "bad.jsonl", Path(dirname) / "out.jsonl"
            src.write_text('{"timestamp_us":1,"stage":"physical","kind":"keyboard","keys":[4,4]}\n')
            with self.assertRaises(TraceError):
                write_replay(src, dst)
            self.assertFalse(dst.exists())


if __name__ == "__main__":
    unittest.main()
