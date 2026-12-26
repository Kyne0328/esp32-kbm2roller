import tempfile
import unittest
from pathlib import Path
from sys import path
path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from validate_ota_partition import verify

class TestOtaPartition(unittest.TestCase):
    def test_valid(self):
        table = Path(__file__).resolve().parents[1]/"firmware"/"partitions-ota-4mb.csv"
        self.assertEqual(verify(table), 0x1D0000)
    def test_oversize(self):
        with tempfile.TemporaryDirectory() as d:
            image=Path(d)/"oversize.bin"
            with image.open("wb") as f:
                f.truncate(0x1D0001)
            table=Path(__file__).resolve().parents[1]/"firmware"/"partitions-ota-4mb.csv"
            with self.assertRaisesRegex(ValueError, "exceeds"):
                verify(table,image)
    def test_overlap(self):
        with tempfile.TemporaryDirectory() as d:
            table=Path(d)/"overlap.csv"
            table.write_text("ota_0,app,ota_0,0x20000,0x1D0000\n"
                             "ota_1,app,ota_1,0x30000,0x1D0000\n")
            with self.assertRaisesRegex(ValueError,"overlap"):
                verify(table)
if __name__=="__main__":
    unittest.main()
