from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from aprs.settings import POSITION_OFFSET, configured_position

class SettingsTests(unittest.TestCase):
    def test_model_count_overlap_and_missing(self):
        record=bytes(range(12))
        row=f'{POSITION_OFFSET:08X}0C'+record.hex().upper()
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'test.icf'
            p.write_text('34840001\n#Comment=\n'+row+'\n')
            self.assertEqual(configured_position(p)[0],record)
            p.write_text('34840001\\r\\n'+row+'\\r\\n')
            self.assertEqual(configured_position(p)[0],record)
            # Five bytes early is the header, not the container: refuse it.
            early='00029D800C'+record.hex().upper()
            p.write_text('34840001\n'+early+'\n')
            with self.assertRaises(ValueError): configured_position(p)
            for text in ('00000000\n'+row,'34840001\n'+row+'\n'+row,
                         '34840001\n'+row[:-2], '34840001\n#Comment='):
                p.write_text(text)
                with self.assertRaises(ValueError): configured_position(p)
