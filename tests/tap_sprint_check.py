"""Check when a tap keeps Link sprinting (runtime/tap_sprint.c), with a made-up Link and no game.

python tests/tap_sprint_check.py --cc clang
    runs the checks, then plants faults in copies of the source and expects the checks to notice each one.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import tempfile

RUNTIME = Path(__file__).resolve().parents[1] / 'runtime'

HOST = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "tap_sprint.h"
int cfg_bool(const char *k) { (void)k; return 1; }
unsigned cfg_version(void) { return 0; }
const char *cfg_get(const char *k) { (void)k; return 0; }
void rt_log(const char *f, ...) { (void)f; }
uint64_t plat_now_ns(void) { return 0; }
int plat_mem_read(uint64_t at, void *out, size_t n) { memcpy(out, (const void *)(uintptr_t)at, n); return 1; }
static uint64_t the_actor;
uint64_t frame_player_actor(void) { return the_actor; }
'''

CHECKS = r'''
static int failed;
#define CHECK(x) do { if (!(x)) failed++, printf("line %d: %s\n", __LINE__, #x); } while (0)
static TapSprint t;
static uint64_t now, held, game, sprinter = BIT(B_B);   // held: by the player; game: what it gets
static int32_t stick[2];
static int link = LINK_WALKS, tired;
static int asked(void) { return link; }
static void run(int ms) {   // the game takes a sixtieth to act on a button
    for (int n = 0; n < ms; n += 16) {
        now += 16 * MS;
        game = held | tap_sprint_step(&t, now, held, stick, asked);
        if (link == LINK_WALKS || link == LINK_SPRINTS) link = game & sprinter && stick[1] && !tired ? LINK_SPRINTS : LINK_WALKS;
    }
}
static void press(uint64_t b, int ms) { held |= b; run(ms); held &= ~b; run(16); }
static void fresh(void) { held = 0, stick[0] = 0, stick[1] = 32767, link = LINK_WALKS, tired = 0; t = (TapSprint){0}, now += 5000 * MS, run(100); }
#define ON (link == LINK_SPRINTS && game & sprinter && !(held & sprinter))

static void taps(void) {
    fresh(); CHECK(!game); press(BIT(B_B), 100); CHECK(ON); run(20000); CHECK(ON);
    stick[1] = 0; run(80); stick[1] = -32767; run(500); CHECK(ON);                    // turning round
    stick[1] = 0; run(200); CHECK(!game); stick[1] = 32767; run(500); CHECK(!game);   // let go: over, also when he walks on
    fresh(); press(BIT(B_B), 16); CHECK(ON); run(1000); CHECK(ON);                    // shorter than the game needs
    fresh(); press(BIT(B_B), 700); CHECK(!game); run(500); CHECK(!game);              // held as ever
    fresh(); press(BIT(B_B), 100); run(500); press(BIT(B_B), 100); CHECK(!game); run(500); CHECK(!game && link == LINK_WALKS);
    press(BIT(B_B), 100); CHECK(ON);                                                  // and a third starts it again
    fresh(); stick[1] = 0; press(BIT(B_B), 100); CHECK(!game); stick[1] = 32767; run(300); CHECK(!game);   // standing still
    fresh(); stick[1] = 9000; press(BIT(B_B), 100); CHECK(ON);                        // a small push
}

static void ends(void) {
    static const int cancels[] = {B_L, B_R, B_ZL, B_ZR, B_PLUS, B_MINUS, B_LEFT, B_UP, B_RIGHT, B_DOWN};
    for (int i = 0; i < 10; i++) { fresh(); press(BIT(B_B), 100); CHECK(ON); press(BIT(cancels[i]), 32); CHECK(!game); run(300); CHECK(!game); }
    fresh(); press(BIT(B_B), 100); press(BIT(B_A), 100); press(BIT(B_Y), 100); CHECK(ON);
    fresh(); held = BIT(B_ZR); press(BIT(B_B), 100); CHECK(!(game & BIT(B_B))); held = 0; run(300); CHECK(!game);   // the bow put away
    link = LINK_WALKS;
    for (int where = LINK_UNKNOWN; where <= LINK_ELSEWHERE; where += LINK_ELSEWHERE) {
        fresh(); press(BIT(B_B), 100); link = where; run(16); CHECK(!game); link = LINK_WALKS; run(300); CHECK(!game);
        fresh(); link = where; press(BIT(B_B), 100); link = LINK_WALKS; run(300); CHECK(!game);
    }
    fresh(); press(BIT(B_B), 100); link = LINK_BUSY; run(1000); CHECK(game); link = LINK_WALKS; run(100); CHECK(ON);   // a jump
    link = LINK_BUSY; run(1500); CHECK(!game);                                                                       // a talk
    fresh(); press(BIT(B_B), 100); tired = 1; run(1500); CHECK(!game); tired = 0; run(500); CHECK(!game);
    fresh(); tired = 1; press(BIT(B_B), 16); CHECK(game); run(200); CHECK(game); run(100); CHECK(!game);            // the trial ends
}

static void swapped(void) {   // the game's option: X sprints, B jumps
    sprinter = BIT(B_X);
    fresh(); press(BIT(B_X), 100); CHECK(ON); press(BIT(B_X), 100); press(BIT(B_B), 16); CHECK(!game);
    press(BIT(B_X), 16); CHECK(ON);                                              // it is known by now
    press(BIT(B_B), 100); CHECK(ON);                                             // the jump out of it ends nothing
    sprinter = BIT(B_B); fresh(); press(BIT(B_X), 16); CHECK(!game);             // a jump is not held
    fresh(); held = BIT(B_X) | BIT(B_B); run(100); held = 0; run(16); CHECK(!game);
}

static uint8_t actor[0x400], parts[0x400], state[0xb00], invoker[0x400], action[0x100];
static void put(uint8_t *at, const void *v) { uint64_t p = (uintptr_t)v; memcpy(at, &p, 8); }
static void of_the_game(void) {
    CHECK(link_does() == LINK_UNKNOWN); the_actor = (uintptr_t)actor; put(actor + PARTS, parts); CHECK(link_does() == LINK_UNKNOWN);
    put(parts + STATE, state); CHECK(link_does() == LINK_UNKNOWN); put(parts + INVOKER, invoker); put(invoker + ACTION, action);
    action[VERB] = 0x41; CHECK(link_does() == LINK_WALKS); state[FLAGS] = 1; CHECK(link_does() == LINK_SPRINTS);
    action[VERB] = 0x46; CHECK(link_does() == LINK_ELSEWHERE); action[VERB] = 0x77; CHECK(link_does() == LINK_BUSY);
    state[FLAGS + 2] = 8; CHECK(link_does() == LINK_ELSEWHERE); state[FLAGS + 2] = 0;
    action[VERB] = 0x1c, action[VERB + 1] = 1, action[VERB_INVOKED] = 1; CHECK(link_does() == LINK_SPRINTS);
}

int main(void) { taps(); ends(); swapped(); of_the_game(); return failed != 0; }
'''

FAULTS = [
    ('any push counts as let go', 'x * x + y * y > ', 'x + y > 20000 && x * x + y * y > '),
    ('no time to turn round', 'REST_MS = 120', 'REST_MS = 20'),
    ('it goes on without the stick', 'REST_MS = 120', 'REST_MS = 60000'),
    ('a second press does nothing', 'if (t->step == TAP_ON && pressed & t->button)', 'if (0)'),
    ('a long press is a tap', 'if (now - t->since > TAP_MS * MS)', 'if (0)'),
    ('two buttons are one', 'if (!press || press & (press - 1)) return 0;', 'if (!press) return 0; press &= -press;'),
    ('the bow is not put away', 'buttons & others ||', '0 ||'),
    ('it holds on in the air', 'does == LINK_UNKNOWN || does == LINK_ELSEWHERE', 'does == LINK_UNKNOWN'),
    ('it holds on in no world', 'does == LINK_UNKNOWN || does == LINK_ELSEWHERE', 'does == LINK_ELSEWHERE'),
    ('the swapped button is not found', ', t->learned = t->button;', ';'),
    ('a jump is held', 't->button == t->learned ? TAP_TRY', '1 ? TAP_TRY'),
    ('no trial', '? TAP_TRY : TAP_NONE, now)', '? TAP_NONE : TAP_NONE, now)'),
    ('a trial without end', 'else if (now - t->since > TRY_MS * MS)', 'else if (0)'),
    ('standing still', '!out || !t->from_rest', '!t->from_rest'),
    ('it holds on in a talk', 'else if (now - t->sprinted > LOST_MS * MS)', 'else if (0)'),
    ('a jump ends it', 'LOST_MS = 1200', 'LOST_MS = 800'),
    ('the wrong flag', 'flags & 1 ? LINK_SPRINTS', 'flags & 2 ? LINK_SPRINTS'),
    ('swimming is not seen', 'flags >> 19 & 1 ?', '0 ?'),
    ('the invoked verb is not read', 'if (verb == DOES_INVOKER && ', 'if (0 && '),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--cc', default=os.environ.get('CC', 'clang'))
    cc = parser.parse_args().cc
    source = (RUNTIME / 'tap_sprint.c').read_text(encoding='utf-8')
    with tempfile.TemporaryDirectory(prefix='totk-tap-sprint-') as temp:
        def run(name, body):
            main_c, exe = Path(temp) / f'{name}.c', Path(temp) / f'{name}.exe'
            main_c.write_text(HOST + body + CHECKS, encoding='utf-8')
            done = subprocess.run([cc, '-std=gnu11', '-O1', '-Wall', '-Wno-unused', '-I', str(RUNTIME), '-I', temp, str(main_c), '-o', str(exe)],
                                  capture_output=True, text=True)
            if done.returncode:
                raise SystemExit(f'{name} does not compile:\n{done.stderr[:4000]}')
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

        (Path(temp) / 'layout.h').write_text('')
        done = run('checks', source)
        if done.returncode:
            raise SystemExit(done.stdout or f'the checks end with {done.returncode}')

        def fault(item):
            n, (what, old, new) = item
            if source.count(old) != 1:
                return f'{what}: its text is there {source.count(old)} times'
            return None if run(f'fault{n}', source.replace(old, new)).returncode else f'{what}: not noticed'
        with ThreadPoolExecutor(6) as pool:
            missed = [m for m in pool.map(fault, enumerate(FAULTS)) if m]
    if missed:
        raise SystemExit('\n'.join(missed))
    print(f'tap sprint: checks passed, {len(FAULTS)} planted faults noticed')


if __name__ == '__main__':
    main()
