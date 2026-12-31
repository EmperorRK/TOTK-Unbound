"""tools/ainb_graph.py on made-up graphs, the installer's ZgwArm step on a made-up ZGW folder, and the tool in a packed
kit. No game files.

    python tests/zgw_arm_setup_test.py
"""
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
import ainb_graph as ag  # noqa: E402


def empty_graph(filename='Test.root'):
    """A graph with no nodes, built the way the reader leaves one: header, empty pool sections, the name first."""
    graph = ag.Graph.__new__(ag.Graph)
    graph.header = bytearray(ag.HEADER)
    graph.header[:8] = b'AIB ' + struct.pack('<I', 0x407)
    graph.commands, graph.list, graph.tail = b'', b'', b'\x01\x00\x00\x00' * 6
    graph.tail_fields = {f: 4 * i for i, f in enumerate(ag.TAIL_FIELDS)}
    graph.pool = filename.encode() + b'\0AI\0'
    graph.nodes = []
    struct.pack_into('<I', graph.header, 0x60, graph.intern('AI'))
    return graph


def query(graph, name):
    """An action node turned into a query node, the kind that serves outputs to others."""
    index = graph.add_node(name, bytes(range(16)), inputs=[(ag.STRING, 'Out', 'x')])
    graph.nodes[index].entry[6] = ag.QUERY_FLAG
    graph.nodes[index].outputs[ag.STRING].append(struct.pack('<I', graph.intern('Name')))
    return index


def parsed(graph):
    data = graph.to_bytes()
    again = ag.Graph(data)
    return again, data


class Graphs(unittest.TestCase):
    def test_hash_is_murmur3(self):
        self.assertEqual(ag.murmur3(''), 0)
        self.assertEqual(ag.murmur3('hello'), 0x248bfa47)
        self.assertEqual(ag.murmur3('The quick brown fox jumps over the lazy dog'), 0x2e4ff723)

    def test_written_graphs_read_back_the_same(self):
        graph = empty_graph()
        q = query(graph, 'QueryName')
        runner = graph.add_node('Element_Simultaneous', bytes(16))
        struct.pack_into('<H', graph.nodes[runner].entry, 0, ag.SIMULTANEOUS)
        action = graph.add_node('SetString', b'\xaa' * 16, queries=[q],
                                properties=[(ag.BOOL, 'ExecuteEveryFrame', True), (ag.INT, 'Count', -2)],
                                inputs=[(ag.INT, 'Index', -1), (ag.STRING, 'Value', '', (q, 0))])
        graph.plug(runner, ag.CHILD, action, '')
        graph.plug(q, ag.GENERIC, action, 'Value')
        again, data = parsed(graph)
        self.assertEqual(again.to_bytes(), data)
        self.assertEqual([again.name(i) for i in range(3)], ['QueryName', 'Element_Simultaneous', 'SetString'])
        self.assertEqual(again.nodes[runner].type, ag.SIMULTANEOUS)
        self.assertEqual(again.nodes[action].queries, [q])
        self.assertEqual(again.source(action, ag.STRING, 'Value'), (q, 0))
        self.assertEqual(again.source(action, ag.INT, 'Index'), (-1, 0))
        self.assertEqual(again.default(action, ag.INT, 'Index'), 0xffffffff)
        self.assertEqual([n for n, _ in again.nodes[runner].plug(ag.CHILD)], [action])
        self.assertEqual(struct.unpack_from('<I', again.nodes[action].entry, 0x0c)[0], ag.murmur3('SetString'))
        self.assertEqual(struct.unpack_from('<III', data, 0x0c), (0, 3, 1))

    def test_queries_point_at_the_rank_of_the_query_node(self):
        graph = empty_graph()
        graph.add_node('Plain', bytes(16))
        first, second = query(graph, 'QueryA'), query(graph, 'QueryB')
        reader = graph.add_node('Reader', bytes(16), queries=[second, first])
        again, data = parsed(graph)
        self.assertEqual(again.nodes[reader].queries, [second, first])
        table = struct.unpack_from('<I', data, 0x30)[0]
        self.assertEqual(struct.unpack_from('<2I', data, table), (1, 0))

    def test_links_and_plugs_change_in_place(self):
        graph = empty_graph()
        q = query(graph, 'Query')
        node = graph.add_node('Set', bytes(16), inputs=[(ag.STRING, 'Value', 'CurrentUpper')])
        self.assertEqual(graph.default(node, ag.STRING, 'Value'), 'CurrentUpper')
        graph.link(node, ag.STRING, 'Value', q, 0)
        graph.plug(node, ag.STRING_PLUG, q, 'Value')
        graph.nodes[q].plugs[ag.GENERIC].clear()
        again, _ = parsed(graph)
        self.assertEqual(again.source(node, ag.STRING, 0), (q, 0))
        self.assertEqual(again.nodes[node].plug(ag.STRING_PLUG), [(q, again.intern('Value'))])
        with self.assertRaises(ValueError):
            graph.input(node, ag.STRING, 'Missing')
        with self.assertRaises(ValueError):
            graph.input(node, ag.STRING, 3)

    def test_a_new_name_keeps_the_nameless_plugs(self):
        graph = empty_graph('Old_Name.root')
        runner = graph.add_node('Runner', bytes(16))
        child = graph.add_node('Child', bytes(16))
        graph.nodes[runner].plugs[ag.CHILD].append(struct.pack('<iI', child, 0))
        graph.filename = 'New_Name.root'
        again, _ = parsed(graph)
        self.assertEqual(again.filename, 'New_Name.root')
        name = again.nodes[runner].plug(ag.CHILD)[0][1]
        self.assertEqual(again.string(name), 'Old_Name.root')
        with self.assertRaises(ValueError):
            graph.filename = 'Longer_Name.root'

    def test_other_files_are_refused(self):
        data = bytearray(empty_graph().to_bytes())
        with self.assertRaises(ValueError):
            ag.Graph(b'AIB ' + struct.pack('<I', 0x404) + bytes(data[8:]))
        struct.pack_into('<I', data, 0x44, 4)       # expressions, which these graphs never have
        with self.assertRaises(ValueError):
            ag.Graph(data)


class SetupStep(unittest.TestCase):
    def setUp(self):
        from installer.core import buildparts, modparts
        from installer.core.engine import Engine
        self.modparts, self.Engine = modparts, Engine
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dest = Path(self.tmp.name) / 'game'
        self.zgw = self.dest / 'mods' / 'ZGW' / 'romfs'
        for path in modparts.ZgwArm.SOURCES:
            (self.zgw / path).parent.mkdir(parents=True, exist_ok=True)
            (self.zgw / path).write_bytes(path.encode())
        self.runs, self.code = [], 0
        self.kit = buildparts.Kit(ROOT)

        def fake_tool(job, script, *args, line=None):
            self.runs.append(args)
            if not self.code:
                out = Path(args[3])
                (out / 'romfs/Model').mkdir(parents=True)
                (out / 'romfs/Model/arm.bfres.mc').write_bytes(b'arm')
            return self.code, ['ZGW is not one this tool knows'] if self.code else []

        self.kit.tool = fake_tool

        class _ZgwArm(modparts.ZgwArm):
            needs = after = ()
        self.part_cls = _ZgwArm

    def ini(self, text):
        self.dest.mkdir(parents=True, exist_ok=True)
        (self.dest / 'totk.ini').write_text(text, encoding='utf-8')

    def go(self):
        part = self.part_cls(self.kit, '1.2.1', 'en-US', self.dest)
        return part, self.Engine(self.dest, [part]).run()

    @property
    def patch(self):
        return self.dest / 'mod-patches' / 'zgw-arm'

    def test_off_unless_asked(self):
        for text in ('', 'zgw_arm = off\n', 'zgw_arm = maybe\n', '# zgw_arm = on\n'):
            self.ini(text)
            part, warnings = self.go()
            self.assertEqual(part.mode(), 'off', text)
            self.assertIsNone(part.key())
            self.assertEqual((warnings, self.runs), ({}, []))
            self.assertFalse(self.patch.exists())

    def test_on_makes_a_patch_for_both_looks_once(self):
        self.ini('[mods]\nTOTK_ZGW_ARM = On\n')
        part, warnings = self.go()
        self.assertEqual(warnings, {})
        self.assertEqual(len(self.runs), 1)
        self.assertNotIn('--rings', self.runs[0])
        self.assertTrue((self.patch / 'romfs/Model/arm.bfres.mc').is_file())
        text = (self.patch / 'patch.txt').read_text(encoding='utf-8').splitlines()
        self.assertIn('target=ZGW', text)
        self.assertIn('order=1', text)
        self.assertFalse([ln for ln in text if ln.startswith('when=')])     # cel shading on and off
        self.assertEqual(sorted(ln.split('\t')[0] for ln in text if ln.startswith('source=')),
                         sorted('source=' + p for p in self.modparts.ZgwArm.SOURCES))
        self.go()
        self.assertEqual(len(self.runs), 1)         # nothing changed: not made again
        os.utime(self.zgw / self.modparts.ZgwArm.SOURCES[0], ns=(10 ** 18, 10 ** 18))
        self.go()
        self.assertEqual(len(self.runs), 1)         # a merge that rewrote the same bytes
        (self.zgw / self.modparts.ZgwArm.SOURCES[0]).write_bytes(b'new ZGW')
        self.go()
        self.assertEqual(len(self.runs), 2)

    def test_the_setting_names_off_on_and_any_extras(self):
        for text, mode in (('on', 'on'), ('rings', 'rings'), ('Tattoos', 'tattoos'), ('rings+tattoos', 'rings+tattoos'),
                           ('tattoos, rings', 'rings+tattoos'), ('rings tattoos', 'rings+tattoos'),
                           ('rings+wings', 'off'), ('+', 'off')):
            self.ini(f'zgw_arm = {text}\n')
            self.assertEqual(self.part_cls(self.kit, '1.2.1', 'en-US', self.dest).mode(), mode, text)

    def test_each_choice_is_made_again_with_its_options(self):
        seen = []
        for text, args in (('on', []), ('rings', ['--rings']), ('tattoos', ['--tattoos']),
                           ('rings+tattoos', ['--rings', '--tattoos']), ('tattoos+rings', None)):
            self.ini(f'zgw_arm = {text}\n')
            _, warnings = self.go()
            self.assertEqual(warnings, {})
            if args is None:            # the same choice, written another way: nothing to make
                self.assertEqual(len(self.runs), len(seen))
                continue
            seen.append(text)
            self.assertEqual(len(self.runs), len(seen), text)
            self.assertEqual([a for a in self.runs[-1] if str(a).startswith('--') and a not in ('--zgw', '--out', '--romfs')],
                             args)
            self.assertTrue((self.patch / 'patch.txt').is_file())
        self.ini('zgw_arm = off\n')
        self.go()
        self.assertFalse(self.patch.exists())

    def test_rings_follow_the_setting(self):
        ring = self.zgw / 'TexToGo/Link_RaulSkin_Ring_Alb.txtg'
        ring.write_bytes(b'ring')
        self.ini('zgw_arm = on\n')
        part, _ = self.go()
        self.assertNotIn('TexToGo/' + ring.name, part.sources(self.zgw))
        self.ini('zgw_arm = rings\n')
        part, _ = self.go()
        self.assertEqual(self.runs[-1][-1], '--rings')
        self.assertIn('TexToGo/' + ring.name, part.sources(self.zgw))
        self.assertIn(f'source=TexToGo/{ring.name}', (self.patch / 'patch.txt').read_text(encoding='utf-8'))
        ring.write_bytes(b'other ring')
        self.go()
        self.assertEqual(len(self.runs), 3)

    def test_off_again_removes_the_patch(self):
        self.ini('zgw_arm = on\n')
        self.go()
        self.ini('zgw_arm = off\n')
        part, warnings = self.go()
        self.assertEqual(warnings, {})
        self.assertFalse(self.patch.exists())
        self.assertTrue(part.ready(self.dest))

    def test_an_unknown_zgw_warns_once_and_installs(self):
        self.ini('zgw_arm = on\n')
        self.code = 1
        part, warnings = self.go()
        self.assertEqual(warnings['zgw_arm'].reason, 'zgw_arm')
        self.assertIn('not one this tool knows', warnings['zgw_arm'].detail)
        self.assertFalse(self.patch.exists())
        self.assertFalse((self.dest / 'build-cache/work/zgw-arm').exists())
        part, warnings = self.go()
        self.assertEqual((warnings, len(self.runs)), ({}, 1))      # the same ZGW is not tried again
        self.code = 0
        (self.zgw / self.modparts.ZgwArm.SOURCES[0]).write_bytes(b'new ZGW')
        part, warnings = self.go()
        self.assertEqual((warnings, len(self.runs)), ({}, 2))
        self.assertTrue((self.patch / 'patch.txt').is_file())
        self.assertFalse((self.dest / self.modparts.ZgwArm.CHECKED).exists())

    def test_a_players_own_folder_stays(self):
        self.ini('zgw_arm = on\n')
        self.patch.mkdir(parents=True)
        (self.patch / 'mine.txt').write_text('x')
        _, warnings = self.go()
        self.assertEqual((warnings, self.runs), ({}, []))
        self.assertTrue((self.patch / 'mine.txt').is_file())

    def test_sources_are_the_files_the_tool_reads(self):
        text = (ROOT / 'tools/zgw_arm.py').read_text(encoding='utf-8')
        read = set(re.findall(r'"((?:Model|Pack/Actor|AI|TexToGo)/[^"{}]+\.[a-z.]+)"', text))
        # Written, not read: the hand's controller is made from the upper one; the idle pose only with --relaxed-idle,
        # which Setup does not pass.
        read -= {'AI/ZGW_Armor_Dye_Hands.root.ainb', 'Model/Player_Zelda_Animation.anim.bfres.zs'}
        read |= {'TexToGo/ZeldaV3_RaulSkin_Alb.0.txtg', 'TexToGo/ZeldaV3_RaulSkinNailUpper_Alb.0.txtg'}
        self.assertEqual(read, set(self.modparts.ZgwArm.SOURCES))

    def test_texts_in_every_language(self):
        for path in sorted((ROOT / 'installer' / 'core' / 'text').glob('*.json')):
            text = json.loads(path.read_text(encoding='utf-8'))
            self.assertIn('part_zgw_arm', text, path.name)
            self.assertEqual(len(text['bad_zgw_arm']), 2, path.name)


class PackedKit(unittest.TestCase):
    """The release kit (Windows zip and AppImage, tools/make_release.py) and the custom Setup's kit
    (tools/make_custom_setup.py) carry what tools/zgw_arm.py imports, with or without the rest of tools/coop."""

    def kit_of(self, module, folder):
        import importlib
        maker = importlib.import_module(module)
        tools = folder / 'tools'
        for name in maker.TOOLS_FILES:
            if (ROOT / 'tools' / name).is_file():
                (tools / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / 'tools' / name, tools / name)
        for name in maker.TOOLS_DIRS:
            if (ROOT / 'tools' / name).is_dir():
                shutil.copytree(ROOT / 'tools' / name, tools / name, dirs_exist_ok=True,
                                ignore=shutil.ignore_patterns('__pycache__'))
        return tools

    def test_the_tool_and_its_part_run_from_each_kit(self):
        from installer.core import modparts
        for module in ('make_release', 'make_custom_setup'):
            with self.subTest(module), tempfile.TemporaryDirectory() as tmp:
                tools = self.kit_of(module, Path(tmp))
                for name in modparts.ZgwArm.TOOLS:
                    self.assertTrue((tools / name).is_file(), f'{module}: {name}')
                # -I: only the kit's own folder, as Setup's Python runs it
                result = subprocess.run([sys.executable, '-I', str(tools / 'zgw_arm.py'), '--help'],
                                        capture_output=True, text=True, cwd=tmp)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn('--rings', result.stdout)


if __name__ == '__main__':
    unittest.main()
