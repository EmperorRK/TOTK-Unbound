"""The exclusive loads and stores of runtime/cpu_atomic.h (tests/excl_mt.c): their rules, then many threads at once and the order of a pair after a store.

Usage: excl_mt.py [--cc CLANG] [--threads N] [--rounds N]
Needs no game files. Store-exclusive is a compare-and-swap here, so it misses a value that another processor changed and
changed back, where Arm's fails. The program says so and does not count it: the game's locks do not depend on it.
"""
import sys

from c_programs import ROOT, arguments, build_and_run, for_arm


def main():
    parser = arguments(__doc__)
    parser.add_argument('--threads', type=int, default=8)
    parser.add_argument('--rounds', type=int, default=100003, help='of each thread and size')
    a = parser.parse_args()
    march = [] if for_arm(a.cc) else ['-march=x86-64-v3']
    ways = {opt: [*march, opt, '-pthread'] for opt in ('-O1', '-O2')}
    return build_and_run(a.cc, ways, [ROOT / 'tests/excl_mt.c'], [a.threads, a.rounds], limit=60)


if __name__ == '__main__':
    sys.exit(main())
