// What is shown of other players lags further behind while their lines come unevenly (coop_clocks.h).
//   clang -std=gnu2x -Wall -Wextra -O1 -Iruntime tests/coop_clocks_test.c runtime/coop_clocks.c -o t
#include <math.h>
#include <stdio.h>

#include "coop_clocks.h"

#define OFF 1000.0      // their clock is this far ahead of ours
#define LINE_S 0.033    // they say where a thing is this often
#define FRAME_S (1 / 60.0)

static int wrong;
#define CHECK(ok, ...) do { if (!(ok)) wrong++, printf("line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

static unsigned seed = 7;
static double chance(void) { return (seed = seed * 1103515245u + 12345u, (seed >> 16 & 0x7fff) / 32768.0); }

typedef struct { double behind, missed, jump; } Seen;   // at the end; frames with nothing newer to move towards, of all; the largest step in a frame
// Lines on their way for 40 ms and up to `uneven` more, in order as TCP brings them. `asks`: things shown in a frame.
static Seen play(int id, double *now, double for_s, double uneven, int asks) {
    static double next[8], came[8], sent[8];
    double end = *now + for_s, settled = *now + for_s / 2, newest = 0, was = 0;
    int frames = 0, missed = 0;
    Seen s = {0};
    next[id] = *now, came[id] = 0;
    for (; *now < end; *now += FRAME_S) {
        for (;;) {
            if (!came[id]) sent[id] = next[id], came[id] = fmax(sent[id] + 0.04 + uneven * chance(), newest), next[id] += LINE_S;
            if (came[id] > *now) break;
            coop_clock_sent(id, sent[id] + OFF, came[id]), newest = came[id], came[id] = 0;
        }
        double shown = 0;
        for (int i = 0; i < asks; i++) {
            double t = coop_clock_shown(id, *now);
            CHECK(!i || t == shown, "two things of one player are shown at different moments in one frame");
            shown = t;
        }
        double heard = (came[id] ? sent[id] : next[id]) - LINE_S + OFF;   // the newest line that is here
        s.behind = *now + OFF - shown;
        if (*now < settled) { was = shown; continue; }
        frames++, missed += shown > heard, s.jump = fmax(s.jump, fabs(shown - was - FRAME_S)), was = shown;
    }
    s.missed = (double)missed / frames;
    return s;
}

int main(void) {
    double now = 50;
    Seen even = play(1, &now, 20, 0.005, 3);
    CHECK(even.behind > 0.13 && even.behind < 0.16, "on a good connection things are shown %.3f s late", even.behind);
    CHECK(even.missed == 0, "on a good connection %.1f %% of the frames wait for a line", even.missed * 100);
    Seen rough = play(1, &now, 40, 0.25, 3);
    CHECK(rough.behind > 0.25 && rough.behind < 0.40, "on an uneven connection things are shown %.3f s late", rough.behind);
    CHECK(rough.missed < 0.02, "on an uneven connection %.1f %% of the frames wait for a line", rough.missed * 100);
    CHECK(rough.jump < 0.04, "what is shown jumps by %.3f s", rough.jump);   // some of it: the quickest line of the last seconds is another one
    Seen again = play(1, &now, 40, 0.005, 3);
    CHECK(again.behind < 0.16, "once the connection is good again, things are still shown %.3f s late", again.behind);
    // every other line comes 3 s late: that is not waited for
    double late = 0;
    for (double t = 2000; t < 2010; t += FRAME_S) coop_clock_sent(4, t, t), coop_clock_sent(4, t - 3, t), late = t - coop_clock_shown(4, t);
    CHECK(late > 0.34 && late < 0.351, "however late lines come, things are shown %.3f s late", late);
    // each player has their own, and it does not matter how many things are shown
    double one = 500, many = 500;
    seed = 9;
    Seen a = play(2, &one, 20, 0.2, 1);
    seed = 9;
    Seen b = play(3, &many, 20, 0.2, 40);
    CHECK(fabs(a.behind - b.behind) < 1e-6, "one thing is shown %.3f s late, forty %.3f s", a.behind, b.behind);
    CHECK(coop_clock_shown(-1, 5) == 5 && coop_clock_shown(1000, 5) == 5, "a player that does not exist has a clock");
    printf("even %.3f s late; uneven %.3f s, %.2f %% missed; %d wrong\n", even.behind, rough.behind, rough.missed * 100, wrong);
    return wrong != 0;
}
