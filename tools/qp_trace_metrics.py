"""Measure task residence and sensor timing from a TiltTrainer logic capture."""
import argparse
import hashlib
import heapq
import itertools
import json
import statistics
from pathlib import Path

from vcd_trace import read

ACTORS = ('IDLE', 'Store', 'Console', 'Trainer', 'Motion')


def distribution(values):
    if not values:
        return {'count': 0}
    return {'count': len(values), 'min_ms': min(values),
            'mean_ms': statistics.mean(values), 'max_ms': max(values)}


def task_metrics(signals, start, end):
    bits = [0, 0, 0]
    previous = None
    since = 0
    elapsed = [0] * len(ACTORS)
    complete = [[] for _ in ACTORS]

    def changes(index):
        return ((t, index, v) for t, v in signals[f'TASK{index}'] if t <= end)

    series = heapq.merge(*(changes(i) for i in range(3)))
    for t, events in itertools.groupby(series, key=lambda event: event[0]):
        for _, i, value in events:
            bits[i] = value
        actor = bits[0] + 2 * bits[1] + 4 * bits[2]
        if actor >= len(ACTORS):
            raise ValueError(f'Unexpected task tag {actor} at {t} ns')
        if actor != previous:
            if previous is not None:
                elapsed[previous] += max(0, min(end, t) - max(start, since))
                if start <= since < t <= end:
                    complete[previous].append((t - since) / 1e6)
            previous, since = actor, t
    if previous is None or sum(elapsed) + end - max(start, since) != end - start:
        raise ValueError('Task codes do not cover the requested window')
    elapsed[previous] += end - max(start, since)
    return {name: {'tagged_percent': 100 * dt / (end - start),
                   'uninterrupted_residence': distribution(rows)}
            for name, dt, rows in zip(ACTORS, elapsed, complete)}


def sensor_metrics(edges, start, end, period_ms):
    starts = [t for t, value in edges if value and start <= t <= end]
    gaps = [(b - a) / 1e6 for a, b in zip(starts, starts[1:])]
    busy = [(b - a) / 1e6 for (a, high), (b, low) in zip(edges, edges[1:])
            if high and not low and start <= a < b <= end]
    return {'start_interval': distribution(gaps),
            'signed_jitter': distribution([gap - period_ms for gap in gaps]),
            'transaction_duration': distribution(busy),
            'transactions_longer_than_period': sum(ms > period_ms for ms in busy)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--start-ms', required=True, type=int)
    parser.add_argument('--end-ms', required=True, type=int)
    args = parser.parse_args()
    header, names, edges, limit = read(args.capture)
    if '$timescale 1ns $end' not in header:
        parser.error('Expected a Wokwi capture with a 1 ns timescale')
    start, end = args.start_ms * 1000000, args.end_ms * 1000000
    if not 0 <= start < end <= limit:
        parser.error('Window falls outside the capture')
    signals = {name: edges[key] for key, name in names.items()}
    result = {'window_ms': [args.start_ms, args.end_ms],
              'capture_sha256': hashlib.sha256(args.capture.read_bytes()).hexdigest()}
    if all(f'TASK{i}' in signals for i in range(3)):
        result['tasks'] = task_metrics(signals, start, end)
    for signal, period in [('MPU_MARK', 20), ('ADC_MARK', 100)]:
        if signal in signals:
            result[signal] = sensor_metrics(signals[signal], start, end, period)
    if len(result) == 2:
        parser.error('No task tags or sensor channels in this capture')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
