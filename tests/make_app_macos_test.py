"""tools/make_app_macos.py with a small program in place of the game: the application starts with no library from elsewhere,
finds both Vulkan drivers in itself, and holds nothing else of the build folder.

    python tests/make_app_macos_test.py --deps FOLDER         CC: the clang to use
"""
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import make_app_macos as tool  # noqa: E402

DEPS = Path(sys.argv.pop(sys.argv.index('--deps') + 1)).resolve() if '--deps' in sys.argv else None
if DEPS:
    sys.argv.remove('--deps')
SOURCE = (ROOT / 'runtime/gfx_window_sdl.c').read_text(encoding='utf-8')
OWN_DRIVERS = SOURCE[SOURCE.index('static void own_drivers(void) {'):].split('\n}\n')[0] + '\n}\n'
GAME = r'''
#include <SDL3/SDL.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
''' + OWN_DRIVERS + r'''
int main(void) {
    own_drivers();
    const char *const ext[] = {"VK_KHR_portability_enumeration"};
    VkInstance v;
    VkPhysicalDevice d[8];
    uint32_t n = 8;
    printf("sdl %d\n", SDL_GetVersion());
    if (vkCreateInstance(&(VkInstanceCreateInfo){.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
                         .pApplicationInfo = &(VkApplicationInfo){.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3},
                         .enabledExtensionCount = 1, .ppEnabledExtensionNames = ext}, NULL, &v)) return 1;
    vkEnumeratePhysicalDevices(v, &n, d);
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceVulkan12Properties p12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
        VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12};
        vkGetPhysicalDeviceProperties2(d[i], &p);
        printf("driver %s\n", p12.driverName);
    }
    for (uint32_t i = 0; i < _dyld_image_count(); i++)
        if (strncmp(_dyld_get_image_name(i), "/usr/lib/", 9) && strncmp(_dyld_get_image_name(i), "/System/", 8)) printf("image %s\n", _dyld_get_image_name(i));
    return 0;
}
'''


class Parts(unittest.TestCase):
    def test_icon(self):
        data = tool.icns(ROOT / 'runtime/totk.ico')
        self.assertEqual((data[:4], int.from_bytes(data[4:8], 'big')), (b'icns', len(data)))
        at, kinds = 8, []
        while at < len(data):
            kinds.append(data[at:at + 4].decode())
            self.assertEqual(data[at + 8:at + 12], b'\x89PNG')
            at += int.from_bytes(data[at + 4:at + 8], 'big')
        self.assertEqual(at, len(data))
        self.assertEqual(sorted(kinds), ['ic07', 'ic08', 'ic11', 'ic12', 'ic13'])

    def test_version(self):
        with tempfile.TemporaryDirectory() as t:
            header = Path(t) / 'totk_version.h'
            header.write_text('#define TOTK_VERSION_TEXT "1.5.0-custom+abc"\n')
            self.assertEqual(tool.version_of(Path(t)), '1.5.0')
            header.unlink()
            with self.assertRaises(SystemExit):
                tool.version_of(Path(t))


@unittest.skipUnless(sys.platform == 'darwin' and DEPS, 'macOS and --deps')
class Application(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = Path(tempfile.mkdtemp(prefix='app test ')).resolve()
        cls.addClassCleanup(shutil.rmtree, cls.folder)
        cls.build = cls.folder / 'build'
        for name in ('romfs/romfs.bin', 'exefs/main.npdm', 'profile/save', 'logs/totk.log', 'totk.ini', 'libtotkrt.a'):
            (cls.build / name).parent.mkdir(parents=True, exist_ok=True)
            (cls.build / name).write_text('private')
        (cls.build / 'totk_version.h').write_text('#define TOTK_VERSION_TEXT "2.0.2"\n')
        (cls.folder / 'game.c').write_text(GAME)
        subprocess.run([os.environ.get('CC', 'clang'), '-I', DEPS / 'include', cls.folder / 'game.c', '-o', cls.build / 'totk', '-L', DEPS / 'lib',
                        f'-Wl,-rpath,{DEPS / "lib"}', '-Wl,-rpath,@executable_path', '-lSDL3', '-lvulkan', '-lopus', '-lvpx', '-lzstd', '-lc++'], check=True)
        cls.app = tool.make(cls.build, DEPS, cls.folder / 'out')
        cls.app = tool.make(cls.build, DEPS, cls.folder / 'out')        # over the first one

    def run_it(self, app):
        env = {k: v for k, v in os.environ.items() if not k.startswith(('VK_', 'DYLD_', 'VULKAN'))}
        done = subprocess.run([app / 'Contents/MacOS/totk'], capture_output=True, text=True, env=dict(env, MVK_CONFIG_LOG_LEVEL='1'), timeout=60)
        self.assertEqual(done.returncode, 0, done.stderr)
        return done.stdout.splitlines()

    def test_runs_elsewhere(self):
        moved = self.folder / 'Other Place' / self.app.name
        moved.parent.mkdir()
        shutil.copytree(self.app, moved, symlinks=True)
        said = self.run_it(moved)
        self.assertEqual({s for s in said if s.startswith('driver')}, {'driver KosmicKrisp', 'driver MoltenVK'})
        self.assertEqual(sum(s.startswith('driver') for s in said), 2, said)
        for s in said:
            if s.startswith('image'):
                self.assertTrue(s[6:].startswith(str(moved)), s)

    def test_contents(self):
        names = {p.relative_to(self.app / 'Contents').as_posix() for p in self.app.rglob('*') if p.is_file()}
        names = {n for n in names if not n.startswith('Frameworks/')}
        self.assertEqual(names, {'Info.plist', 'MacOS/totk', 'Resources/LICENSE', 'Resources/THIRD_PARTY_NOTICES.md', 'Resources/totk.icns',
                                 'Resources/vulkan/icd.d/kosmickrisp.json', 'Resources/vulkan/icd.d/moltenvk.json', '_CodeSignature/CodeResources'})
        self.assertEqual([p.name for p in (self.folder / 'out').iterdir()], [self.app.name])

    def test_no_path_of_this_machine(self):
        for file in [self.app / 'Contents/MacOS/totk', *(self.app / 'Contents/Frameworks').iterdir()]:
            self.assertEqual(tool.rpaths(file), [tool.RPATH] if file.name == 'totk' else [], file)
            for name in tool.needs(file):
                self.assertTrue(tool.is_system(name) or name.startswith('@rpath/'), f'{file.name}: {name}')

    def test_info(self):
        about = plistlib.loads((self.app / 'Contents/Info.plist').read_bytes())
        self.assertEqual((about['CFBundleName'], about['CFBundleShortVersionString']), ('TOTK: Unbound', '2.0.2'))
        oldest = tuple(map(int, about['LSMinimumSystemVersion'].split('.')))
        self.assertGreaterEqual(oldest, max(tool.minimum(f) for f in (self.app / 'Contents/Frameworks').iterdir()))

    def test_signed(self):
        subprocess.run(['codesign', '--verify', '--deep', '--strict', self.app], check=True)
        broken = self.folder / 'broken.app'
        shutil.copytree(self.app, broken)
        (broken / 'Contents/Resources/totk.ini').write_text('x')
        self.assertNotEqual(subprocess.run(['codesign', '--verify', '--deep', '--strict', broken], capture_output=True).returncode, 0)


if __name__ == '__main__':
    unittest.main()
