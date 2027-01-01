"""Check the power Inventory+ shows for weapons and fused parts (runtime/item_data.c), with made-up game files.

python tests/item_power_check.py --cc clang [--romfs <extracted RomFS> [--mod <a mod's romfs>]]
    --romfs also compares every melee weapon of the game with the number its own tables carry for it. Needs Python 3.14.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT / 'tools/coop'), str(ROOT / 'installer/companion')]
from gamefiles import byml_read, byml_write  # noqa: E402
from made_romfs import write_sarc  # noqa: E402

LISTS = {'RSDB/PouchActorInfo.Product.': 'pouch', 'RSDB/AttachmentActorInfo.Product.': 'parts'}
# Reads its files unpacked from the folder it is given, and prints a line per actor.
HOST = r'''
#include "item_data.c"
static const char *folder;
int sarc_member(const uint8_t *p, size_t n, const char *m, size_t *at, size_t *size) { (void)p, (void)n, (void)m, (void)at, (void)size; return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
void rt_log(const char *f, ...) { (void)f; }
const char *mods_mals_locale(void) { return "USen"; }
uint64_t romfs_file_count(void) { return 1; }
const char *romfs_find(const char *a, const char *b) {
    (void)b;
    return strstr(a, "PouchActorInfo") ? "pouch" : strstr(a, "AttachmentActorInfo") ? "parts" : NULL;
}
void *romfs_read_plain(const char *rel, size_t *n) {
    char path[1024];
    const char *name = strrchr(rel, '/');
    snprintf(path, sizeof path, "%s/%s", folder, name ? name + 1 : rel);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f), rewind(f);
    void *p = malloc(*n + 1);
    *n = fread(p, 1, *n, f), fclose(f);
    return p;
}
int main(int argc, char **argv) {
    char actor[ITEM_ACTOR];
    if (argc < 2) return 2;
    folder = argv[1];
    while (scanf("%63s", actor) == 1) {
        ItemData d;
        item_data(actor, &d);
        printf("%s %d %d\n", actor, d.power, d.fuse_power);
    }
}
'''


def pack(actor, folder, key, own, part=None):
    tables = {f'Component/{folder}/{actor}.game__made.bgyml': byml_write({key: own})}
    if part is not None:
        tables[f'Component/AttachmentParam/{actor}.game__made.bgyml'] = byml_write({'AdditionalDamage': part} if part else {'Other': 1})
    return write_sarc(tables)


def run(exe, folder, actors):
    out = subprocess.run([exe, folder], input='\n'.join(actors), capture_output=True, text=True, check=True).stdout
    return {name: (int(power), int(part)) for name, power, part in map(str.split, out.splitlines())}


def made_up(exe, folder):
    melee = ('WeaponParam', 'BaseAttack')
    actors = {   # its pack, its power and type in the list, its power as a part in the list, what is shown
        'Weapon_Sword_Vanilla': (pack('Weapon_Sword_Vanilla', *melee, 20, 20), 20, 'SmallSword', 20, (20, 20)),
        'Weapon_Sword_Modded': (pack('Weapon_Sword_Modded', *melee, 60, 13), 60, 'SmallSword', 13, (60, 13)),
        'Weapon_Lsword_Vanilla': (pack('Weapon_Lsword_Vanilla', *melee, 40, 38), 40, 'LargeSword', 38, (38, 38)),
        'Weapon_Lsword_Modded': (pack('Weapon_Lsword_Modded', *melee, 101, 38), 101, 'LargeSword', 38, (95, 38)),
        'Weapon_Spear_Vanilla': (pack('Weapon_Spear_Vanilla', *melee, 10, 14), 10, 'Spear', 14, (14, 14)),
        'Weapon_Spear_Modded': (pack('Weapon_Spear_Modded', *melee, 50, 14), 50, 'Spear', 14, (67, 14)),
        'Weapon_Lsword_Unlisted': (pack('Weapon_Lsword_Unlisted', *melee, 40, 38), None, None, None, (38, 38)),
        'Weapon_Sword_NoPart': (pack('Weapon_Sword_NoPart', *melee, 30), None, None, None, (30, 0)),
        'Weapon_Bow_Modded': (pack('Weapon_Bow_Modded', 'BowParam', 'BaseAttack', 14, 3), 44, 'Bow', None, (44, 3)),
        'Weapon_Shield_Modded': (pack('Weapon_Shield_Modded', 'ShieldParam', 'GuardPower', 16, 4), 70, None, None, (70, 4)),
        'Item_Enemy_Horn': (pack('Item_Enemy_Horn', 'Other', 'Nothing', 0, 20), None, None, 55, (-1, 55)),
        'Item_Enemy_Plain': (pack('Item_Enemy_Plain', 'Other', 'Nothing', 0, 0), None, None, None, (-1, 1)),
    }
    pouch, parts = [], []
    for actor, (data, power, kind, part, _) in sorted(actors.items()):
        (folder / f'{actor}.pack.zs').write_bytes(data)
        if power is not None:
            pouch.append({'EquipmentPerformance': power, '__RowId': actor, **({'WeaponType': kind} if kind else {})})
        if part is not None:
            parts.append({'AttachmentAdditionalDamage': part, '__RowId': actor})
    (folder / 'pouch').write_bytes(byml_write(pouch))
    (folder / 'parts').write_bytes(byml_write(parts))
    got = run(exe, folder, actors)
    wrong = [f'{a}: {got[a]} instead of {want[4]}' for a, want in actors.items() if got[a] != want[4]]
    for name in LISTS.values():   # without the lists the actors' own tables stand in
        (folder / name).unlink()
    alone = run(exe, folder, actors)
    wrong += [f'{a} without lists: {alone[a]}' for a, want in
              {'Weapon_Lsword_Vanilla': (38, 38), 'Weapon_Bow_Modded': (14, 3), 'Item_Enemy_Horn': (-1, 20)}.items() if alone[a] != want]
    return len(actors) + 3, wrong


def the_games(exe, folder, roots):
    import map_formats

    class Files(map_formats.Romfs):
        def __init__(self):
            self._dict_by_name = self._dict_by_id = None

        def raw(self, path):
            return next(r / path for r in roots if (r / path).is_file()).read_bytes()
    files, rows = Files(), {}
    for prefix, name in LISTS.items():
        found = next(p for r in roots for p in r.glob(prefix + '*.rstbl.byml.zs'))
        data = files.decompress_bytes(found.read_bytes(), found.name)
        (folder / name).write_bytes(data)
        rows[name] = {r['__RowId']: r for r in byml_read(data)}
        assert list(rows[name]) == sorted(rows[name], key=str.encode), f'{found.name} is not sorted'
    want = {}
    for actor in rows['pouch']:
        path = f'Pack/Actor/{actor}.pack.zs'
        if not actor.startswith('Weapon_') or not any((r / path).is_file() for r in roots):
            continue
        data = files.read(path)
        (folder / f'{actor}.pack.zs').write_bytes(data)
        table = map_formats.sarc(data)
        own = next((byml_read(d) for n, d in table.items() if n.startswith(f'Component/AttachmentParam/{actor}.')), {})
        if not actor.startswith(('Weapon_Bow_', 'Weapon_Shield_')) and 'AdditionalDamage' in own:
            want[actor] = own['AdditionalDamage']
    got = run(exe, folder, want)
    return len(want), [f'{a}: {got[a][0]} instead of {n}' for a, n in want.items() if got[a][0] != n]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--cc', default='clang')
    ap.add_argument('--romfs', type=Path)
    ap.add_argument('--mod', type=Path)
    args = ap.parse_args()
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'host.c').write_text(HOST, encoding='utf-8')
        exe = tmp / 'host.exe'
        subprocess.run([args.cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "runtime"}', tmp / 'host.c', '-o', exe, '-lm'], check=True)
        jobs = {'made-up weapons': lambda d: made_up(exe, d)}
        if args.romfs:
            jobs['melee weapons of the game'] = lambda d: the_games(exe, d, [r for r in (args.mod, args.romfs) if r])
        for name, job in jobs.items():
            folder = tmp / name.replace(' ', '-')
            folder.mkdir()
            count, wrong = job(folder)
            print(f'{name}: {count} checked, {len(wrong)} wrong', *wrong, sep='\n  ')
            bad += len(wrong)
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
