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
    env.pop('OPENBUS_TRACE_EVERY_N_FRAMES', None)
    env.pop('OPENBUS_TRACE_SPANS_PER_FRAME', None)
    subprocess.run([executable], cwd=directory, env=env, check=True)
    events = json.loads(output.read_text(encoding='utf-8'))['traceEvents']
    require(events, 'Missing trace events')
    require(all(event['ph'] == 'X' and event['dur'] >= 1 and event['ts'] >= 0
                for event in events), 'Invalid complete event or sub-microsecond duration')
    def calls(name, arguments=''):
        signatures = {f'{name}({arguments})',
                      f'void __cdecl {name}({arguments or "void"})'}
        return [event for event in events if event['name'] == name
                and event['args']['signature'] in signatures]

    leaves = calls('trace_leaf')
    workers = calls('trace_worker')
    recursive = calls('trace_recursive', 'unsigned int')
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
    require(any(event['name'] == 'Concurrency::trace_utility' for event in events) == detailed,
            'Outlined utility timing does not match the build detail level')
    if not detailed:
        require(not any(event['name'].startswith(('std::', 'Concurrency::', 'Diligent::'))
                        for event in events), 'Library implementation leaked into focused trace')
    parent = [
        event for event in events if event['name'] == 'trace_utility_parent']
    child = calls('trace_utility_child')
    require(len(parent) == len(child) == 1 and
            parent[0]['ts'] <= child[0]['ts'] and
            child[0]['ts'] + child[0]['dur'] <= parent[0]['ts'] + parent[0]['dur'] + 0.001,
            'Excluding a library frame lost its recorded project child')
    require(any(event['name'] == 'trace_labels::trace_decltype<...>' for event in events),
            'Deduced return type obscured the function name')
    require(any(event['name'] == 'trace_labels::operator<<<...>' for event in events),
            'Templated shift operator lost its qualified name')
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

    for interval, expected in [('1', 6), ('3', 2), ('100', 1)]:
        output.unlink(missing_ok=True)
        sampled_env = dict(env, OPENBUS_TRACE_EVERY_N_FRAMES=interval)
        subprocess.run([executable, 'sampling'], cwd=directory, env=sampled_env, check=True)
        sampled = json.loads(output.read_text(encoding='utf-8'))['traceEvents']
        for name in ('trace_sample_main', 'trace_sample_worker'):
            require(sum(event['name'] == name for event in sampled) == expected,
                    f'{name}: incorrect sampling at interval {interval}')
        crossed = sum(event['name'] == 'trace_cross_boundary' for event in sampled)
        require(crossed == (1 if interval == '1' else 0), 'Boundary-crossing call was recorded')
        outside = sum(event['name'] == 'trace_outside_frame' for event in sampled)
        require(outside == (2 if interval == '1' else 0), 'Outside-frame capture mismatch')
    output.unlink(missing_ok=True)
    bad_env = dict(env, OPENBUS_TRACE_EVERY_N_FRAMES='0')
    result = subprocess.run([executable, 'sampling'], cwd=directory, env=bad_env,
                            capture_output=True, text=True, check=True)
    require('invalid OPENBUS_TRACE_EVERY_N_FRAMES' in result.stderr, 'Missing invalid interval diagnostic')
    sampled = json.loads(output.read_text(encoding='utf-8'))['traceEvents']
    require(sum(event['name'] == 'trace_sample_main' for event in sampled) == 6,
            'Invalid interval must preserve continuous capture')

    for limit, expected_max in [('8', 32), ('2', 8), ('0', 128), ('default', 128 if detailed else 32)]:
        output.unlink(missing_ok=True)
        repeat_env = dict(env)
        if limit != 'default':
            repeat_env['OPENBUS_TRACE_SPANS_PER_FRAME'] = limit
        subprocess.run([executable, 'repeat'], cwd=directory, env=repeat_env, check=True)
        capture = json.loads(output.read_text(encoding='utf-8'))
        repeats = [event for event in capture['traceEvents'] if event['name'] == 'trace_repeated']
        short = [event for event in repeats if event['dur'] < 100]
        require(len(short) <= expected_max and len(short) >= expected_max - 8,
                f'Wrong number of short repeated spans for limit {limit}: {len(short)}')
        slow = [event for event in capture['traceEvents'] if event['name'] == 'trace_slow_repeated']
        require(len(slow) == 24 and all(event['dur'] >= 100 for event in slow),
                'Long repeated spans must be preserved')
        suppressed = capture['openbusSuppressedRepeatedSpans']
        require((suppressed > 0) == (expected_max < 128), 'Incorrect suppressed span count')
