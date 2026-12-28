"""The Benchmarks page's API: discover totk-bench-*.txt runs, compare runs, and build privacy-checked submissions."""
from __future__ import annotations

from . import benchmarks, report
from .server import route


@route('GET', '/api/benchmarks')
def _list(app, query, body):
    valid, invalid = benchmarks.discover(app.install)
    return 200, {'install': bool(app.install), 'runs': valid, 'invalid': invalid}


@route('POST', '/api/benchmarks/preview')
def _preview(app, query, body):
    if not isinstance(body, dict) or not benchmarks.valid_filename(body.get('id')):
        return 400, {'error': 'Invalid benchmark filename'}
    scene = body.get('scene')
    if scene not in (None, 'lookout_landing', 'other'):
        return 400, {'error': 'Invalid benchmark location'}
    runs, _ = benchmarks.discover(app.install)
    by_id = {r['id']: r for r in runs}
    run = by_id.get(body['id'])
    if not run:
        return 404, {'error': 'Benchmark unavailable. Refresh the list.'}

    choice = body.get('baseline', 'auto')
    baseline, reason = None, ''
    if choice == 'auto':
        baseline, reason = benchmarks.choose_baseline(run, runs)
    elif choice != 'none':
        if not benchmarks.valid_filename(choice) or choice == run['id']:
            return 400, {'error': 'Invalid comparison run'}
        baseline = by_id.get(choice)
        if not baseline:
            return 404, {'error': 'Comparison unavailable. Refresh the list.'}

    return 200, {
        'run': run,
        'comparison': benchmarks.compare_runs(run, baseline, reason),
        'share': benchmarks.build_share_payload(run, report.default_redactor(app.install), scene),
    }
