import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('b535_installer', HERE / 'b535_installer.py')
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)


class InstallerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.fake = self.root / 'fake_engine.py'
        self.fake.write_text(
            "import json, sys\n"
            "req = json.loads(sys.stdin.readline())\n"
            "print(json.dumps({'event': 'stage', 'stage': 'rom_found'}), flush=True)\n"
            "print(json.dumps({'event': 'result', 'result': {'ok': True, 'can_install': True}}), flush=True)\n"
        )
        self.old_engine, self.old_root, self.old_backup = (
            installer.ENGINE, installer.ROOT, installer.BACKUP_ROOT)
        installer.ENGINE, installer.ROOT = self.fake, self.root
        installer.BACKUP_ROOT = self.root / 'backup'

    def tearDown(self):
        installer.ENGINE, installer.ROOT, installer.BACKUP_ROOT = (
            self.old_engine, self.old_root, self.old_backup)
        self.tmp.cleanup()

    def test_events_and_result(self):
        events = []
        result = installer.run_engine({'mode': 'OfflineCheck'}, events.append)
        self.assertTrue(installer.ok(result))
        self.assertTrue(installer.flag(result, 'can_install'))
        self.assertEqual(events[0]['stage'], 'rom_found')

    def test_find_session(self):
        session = 'a' * 32
        folder = self.root / 'backup' / ('2026-12-20_10-00_' + session)
        folder.mkdir(parents=True)
        self.assertEqual(installer.find_session(session), folder)
        self.assertIsNone(installer.find_session('b' * 32))


if __name__ == '__main__':
    unittest.main()
