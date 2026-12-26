import json
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from analyze_input_trace import TraceError, load, report

def key(t, stage, codes):
    return {"timestamp_us": t, "stage": stage, "kind": "keyboard",
            "keys": codes, "modifiers": 0}

class TestInputTrace(unittest.TestCase):
    def test_preserved_tap(self):
        rows = [key(0,"physical",[4]), key(10,"emitted",[4]),
                key(20,"physical",[]), key(30,"emitted",[])]
        data = report([__import__("analyze_input_trace").decode(x,i) for i,x in enumerate(rows)])
        self.assertTrue(data["passed"])
        self.assertEqual(data["classes"]["keyboard"]["latency_us"]["max"], 10)
    def test_lost_press(self):
        rows = [key(0,"physical",[4]), key(1,"physical",[]),
                key(2,"emitted",[])]
        data = report([__import__("analyze_input_trace").decode(x,i) for i,x in enumerate(rows)])
        self.assertFalse(data["passed"])
    def test_mouse_motion(self):
        rows = [
            {"timestamp_us":0,"stage":"physical","kind":"mouse","dx":20},
            {"timestamp_us":1,"stage":"emitted","kind":"mouse","dx":12},
            {"timestamp_us":2,"stage":"emitted","kind":"mouse","dx":8}
        ]
        mod=__import__("analyze_input_trace")
        data=report([mod.decode(x,i) for i,x in enumerate(rows)])
        self.assertEqual(data["classes"]["mouse"]["relative_delta_error"]["dx"],0)
    def test_file_validation(self):
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/"input.jsonl"
            p.write_text(json.dumps(key(10,"physical",[4])) + "\n"+
                         json.dumps(key(9,"physical",[])))
            with self.assertRaisesRegex(TraceError,"backward"):
                load(p)
            p.write_text(json.dumps(key(10,"physical",[4,4])))
            with self.assertRaisesRegex(TraceError,"duplicate"):
                load(p)

if __name__=="__main__":
    unittest.main()
