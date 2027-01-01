"""The FP operations of runtime/simd_fp.h against Arm's rules in whole numbers (tests/fp_ops_check.c).

Usage: fp_ops_check.py [--cc CLANG] [--rounds N]
Four builds: with every result exact, and as the game is built (RT_FPNATIVE), each for x86-64-v3 and for v2 with the
software fma of runtime/fma.c. On an Arm host two, at -O2 and -O1.
"""
import sys

from c_programs import ROOT, arguments, build_and_run, for_arm


def main():
    parser = arguments(__doc__)
    parser.add_argument('--rounds', type=int, default=20000, help='of six or eight results, per operation, FPCR and precision')
    a = parser.parse_args()
    hosts = [('arm64', [], '-O2')] if for_arm(a.cc) else [(v, [f'-march=x86-64-{v}'], opt) for v, opt in (('v3', '-O2'), ('v2', '-O1'))]
    ways = {f'{level} {form}': [*march, opt, *flags]
            for level, march, opt in hosts
            for form, flags in (('exact', []), ('native', ['-O1', '-DRT_FPNATIVE', '-DNATIVE']))}
    return build_and_run(a.cc, ways, [ROOT / 'tests/fp_ops_check.c', ROOT / 'runtime/fma.c'], [a.rounds])


if __name__ == '__main__':
    sys.exit(main())
