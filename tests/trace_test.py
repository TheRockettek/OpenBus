"""Validate compiler instrumentation, duration filtering and JSON output."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


executable = Path(sys.argv[1]).resolve()
detailed = sys.argv[2] == "1"
with tempfile.TemporaryDirectory() as directory:
    output = Path(directory) / 'capture.json'
    env = dict(os.environ, OPENBUS_TRACE_FILE=str(output))
    subprocess.run([executable], cwd=directory, env=env, check=True)
    events = json.loads(output.read_text(encoding='utf-8'))['traceEvents']
    require(events, 'Missing trace events')
    require(all(event['ph'] == 'X' and event['dur'] >= 1 and event['ts'] >= 0
                for event in events), 'Invalid complete event or sub-microsecond duration')
    leaves = [event for event in events if event['name'] == 'trace_leaf' and event['args']['signature'] == 'trace_leaf()']
    workers = [event for event in events if event['name'] == 'trace_worker' and event['args']['signature'] == 'trace_worker()']
    recursive = [event for event in events if event['name'] == 'trace_recursive' and event['args']['signature'] == 'trace_recursive(unsigned int)']
    require(len(leaves) == 3 * (1100 + 4 + 2 * 2100), 'Missing events from a full or partial thread batch')
    require(len(workers) == 3 and len({event['tid'] for event in workers}) == 3,
            'Expected three independent thread timelines')
    require(len(recursive) == 12, 'Missing recursive calls')
    require(all(any(leaf['tid'] == worker['tid'] and worker['ts'] <= leaf['ts']
                    and leaf['ts'] + leaf['dur'] <= worker['ts'] + worker['dur'] + 0.001
                    for worker in workers) for leaf in leaves), 'Incorrect nested timing')
    require(len({event['pid'] for event in events}) == 1, 'Incorrect process IDs')
    require(any(event['name'] == 'trace_excluded_leaf' for event in events) == detailed,
            'Leaf instrumentation does not match the build detail level')
    require(any(event['name'] == 'trace_label_scope::Local::operator()'
                for event in events), 'Local call operator lost its enclosing scope')
    for event in events:
        signature = event['args']['signature']
        if 'trace_label_scope' in signature and ('{lambda' in signature or '$_' in signature):
            require('lambda#' in event['name'] and event['name'] != 'trace_label_scope',
                    'Lambda was attributed to its enclosing function')
            if 'operator()<int>' in signature:
                require('<...>' in event['name'], 'Lambda template label should be compact')
    output.unlink()
    subprocess.run([executable], cwd=directory, env=dict(env, OPENBUS_TRACE_FILE='off'), check=True)
    require(not list(Path(directory).iterdir()), 'Tracing disabled at runtime still generated output')
    subprocess.run([executable], cwd=directory, env={key: value for key, value in env.items()
                   if key != 'OPENBUS_TRACE_FILE'}, check=True)
    files = list(Path(directory).glob('openbus-trace-*.json'))
    require(len(files) == 1 and json.loads(files[0].read_text(encoding='utf-8'))['traceEvents'],
            'A tracing build did not generate its default capture')
