"""A clock interval must not pass after a reset, silence, fatal, or wrong ELF."""
import importlib.util
from pathlib import Path
import unittest

spec=importlib.util.spec_from_file_location('collector',Path(__file__).resolve().parents[1]/'tools/collect_lab4.py')
collector=importlib.util.module_from_spec(spec);spec.loader.exec_module(collector)


class Continuity(unittest.TestCase):
    def test_whole_hour(self):
        text='BOOT build=abc\n'+''.join(f'DATA t_ms={t} mode=TRAINING\n' for t in range(0,3600001,200))
        self.assertTrue(collector.validate(text,3600000,'abc')['valid_interval'])
        self.assertFalse(collector.validate(text,3600001,'abc')['valid_interval'])

    def test_interrupted_hours_cannot_be_added(self):
        half=''.join(f'DATA t_ms={t}\n' for t in range(0,1800001,200))
        result=collector.validate('BOOT build=abc\n'+half+'BOOT build=abc\n'+half,3600000,'abc')
        self.assertFalse(result['valid_interval'])
        self.assertIn('BOOT_count_not_one',result['issues'])
        self.assertIn('MCU_continuity_gap',result['issues'])

    def test_drop_and_wrong_build(self):
        text='BOOT build=other\nDATA t_ms=0\nDATA t_ms=3600000\n'
        self.assertEqual(set(collector.validate(text,3600000,'abc')['issues']),{'build_mismatch','MCU_continuity_gap'})

    def test_storage_failure_does_not_fake_persistence(self):
        text='BOOT build=abc\nDATA t_ms=0\nSTORE result=ERROR\nDATA t_ms=200\n'
        result=collector.validate(text,200,'abc')
        self.assertTrue(result['valid_interval'])
        self.assertFalse(result['persistence_pass'])
        self.assertEqual(result['store_errors'],1)


if __name__=='__main__': unittest.main()
