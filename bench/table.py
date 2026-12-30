#!/usr/bin/env python3
"""Print the Markdown results table from a completed medians.csv."""
import csv
import sys
from pathlib import Path

source = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name('medians.csv')
with source.open(newline='') as f:
    rows = {(r['workload'], r['tool'], r['phase']): r for r in csv.DictReader(f)}

labels = {'cox': 'Cox', 'previous': 'Earlier Cox', 'rustc': 'Rust', 'rust-script': 'rust-script',
          'crisp': 'Crisp', 'blood': 'Blood'}
print('| Program | Tool | Build ms | Build KiB | File bytes | Run ms | Run KiB |')
print('| --- | --- | ---: | ---: | ---: | ---: | ---: |')
for work in ('hello', 'loop', 'array', 'shift'):
    for name, label in labels.items():
        if (work, name, 'build') not in rows:
            continue
        build = rows[work, name, 'build']
        native = rows[work, name, 'native']
        memory = rows[work, name, 'snapshot']
        print(f"| {work} | {label} | {float(build['wall_ms']):,.3f} | "
              f"{float(build['maxrss_kib']):,.0f} | {float(build['binary_bytes']):,.0f} | "
              f"{float(native['wall_ms']):,.3f} | {float(memory['rss_kib']):,.0f} |")
