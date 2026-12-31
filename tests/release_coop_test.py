"""Both release packers put online co-op in: the 2.0.0 and 2.0.1 downloads had none, and Setup says nothing then.

    python tests/release_coop_test.py
"""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import make_release  # noqa: E402
import make_release_linux  # noqa: E402
import release_common  # noqa: E402
sys.path.insert(0, str(ROOT))
from installer.core import modparts  # noqa: E402


class ReleaseCoop(unittest.TestCase):
    def test_sources_are_there(self):
        self.assertEqual([p for p in release_common.COOP_SERVER_SOURCES if not p.is_file()], [])

    def test_setup_and_release_name_the_same_files(self):
        self.assertEqual(modparts.Coop.TOOL, release_common.COOP_TOOL)
        self.assertIn('coop', make_release.TOOLS_DIRS)
        self.assertIn('bin/' + modparts.Coop.SERVER, (make_release.COOP_SERVER, make_release_linux.COOP_SERVER))

    def test_a_release_without_it_stops(self):
        with tempfile.TemporaryDirectory() as folder:
            package = release_common.Package(Path(folder), Path(folder), python=sys.executable, ninja='', game='', start_in=folder)
            for server in make_release.COOP_SERVER, make_release_linux.COOP_SERVER:
                with self.assertRaisesRegex(SystemExit, 'co-op is not in the release'):
                    package.check_coop(server)

    def test_the_small_update_has_it(self):
        with tempfile.TemporaryDirectory() as folder:
            names = [make_release.COOP_SERVER, release_common.COOP_TOOL]
            for name in names:
                (Path(folder) / name).parent.mkdir(parents=True, exist_ok=True)
                (Path(folder) / name).write_text('x')
            found = {p.relative_to(folder).as_posix() for p in make_release.update_entries(Path(folder))}
            self.assertLessEqual(set(names), found)


if __name__ == '__main__':
    unittest.main()
