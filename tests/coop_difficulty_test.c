// What the room's rules make of hits (runtime/coop_difficulty.c).
//   clang -std=gnu2x -Iruntime tests/coop_difficulty_test.c -o <out>, then run it
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>

#include "../runtime/coop_difficulty.c"

void rt_log(const char *fmt, ...) { (void)fmt; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

static int bad;
#define CHECK(x) ((x) ? 0 : (bad++, printf("line %d: %s\n", __LINE__, #x)))
static int near(float a, float b) { return fabsf(a - b) < 1e-4f; }
static int hits(uint64_t enemy, int hit, int n) { int sum = 0; while (n--) sum += coop_difficulty_enemy(enemy, hit); return sum; }

int main(void) {
    CHECK(coop_difficulty_health() == 1 && coop_difficulty_enemy(1, 7) == 7);
    CHECK(coop_difficulty_rules(50, 200));
    CHECK(!coop_difficulty_rules(-1, 0) && !coop_difficulty_rules(0, 201));   // refused: the others stay
    CHECK(coop_difficulty_health() == 1);                                      // no session
    coop_difficulty_players(1);
    CHECK(coop_difficulty_health() == 1 && coop_difficulty_damage() == 1);
    coop_difficulty_players(3);
    CHECK(near(coop_difficulty_health(), 2) && near(coop_difficulty_damage(), 5));
    coop_difficulty_alone(1);
    CHECK(coop_difficulty_health() == 1 && coop_difficulty_damage() == 1);
    coop_difficulty_alone(0);

    CHECK(hits(1, 10, 1) == 5 && hits(1, 1, 100) == 50);
    CHECK(coop_difficulty_enemy(1, 0) == 0 && coop_difficulty_enemy(1, -3) == -3 && coop_difficulty_enemy(1, 1000000) == 1000000);
    coop_difficulty_rules(100, 0);                                             // x3: thirds add up to whole hits
    CHECK(hits(2, 1, 300) == 100 && hits(3, 10, 30) == 100);
    int sum[40] = {0};                                                         // each enemy has its own rest
    for (int i = 0; i < 30; i++) for (int e = 0; e < 40; e++) sum[e] += coop_difficulty_enemy(100 + (uint64_t)e, 1);
    for (int e = 0; e < 40; e++) CHECK(sum[e] == 10);
    for (int players = 2; players <= 8; players++)                             // every factor: never more than a point off
        for (int percent = 5; percent <= 200; percent += 5) {
            coop_difficulty_players(players), coop_difficulty_rules(percent, 0);
            uint64_t enemy = 1000 + (uint64_t)players * 1000 + (uint64_t)percent;
            CHECK(fabsf((float)hits(enemy, 7, 200) - 1400 / coop_difficulty_health()) <= 1.01f);
        }
    printf(bad ? "%d FAILED\n" : "passed\n", bad);
    return bad != 0;
}
