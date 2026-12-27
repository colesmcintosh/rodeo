#!/usr/bin/env python3
"""Render the median wall-time and RSS scoreboard from raw benchmark JSON."""
import json, pathlib, statistics, sys

LANGS = ('Rodeo', 'Rust', 'Go', 'Python', 'Node')
LABELS = {'startup':'Hello startup', 'json_small':'JSON (50 KB)', 'json_large':'JSON (51.6 MB)', 'csv':'CSV (1M rows)', 'wordfreq':'Word frequency (100 MB)', 'dirwalk':'Directory walk (100k files)', 'strbuild':'String build (500k appends)', 'mapheavy':'Map (1M insert + lookup)', 'subproc':'Subprocess (200)', 'http':'HTTP (500, 8 workers)', 'cpu_conc':'Parallel primes (8 workers)'}


def rows(data, metric, scale=1):
    print('| Workload | ' + ' | '.join(LANGS) + ' |')
    print('| --- | ' + ' | '.join(['---:']*len(LANGS)) + ' |')
    for workload, samples in data['runs'].items():
        medians = [statistics.median(x[metric] for x in samples[lang])/scale for lang in LANGS]
        print('| '+ LABELS.get(workload,workload) +' | '+' | '.join(f'**{v:,.2f}**' if v==min(medians) else f'{v:,.2f}' for v in medians)+' |')


def main():
    source=pathlib.Path(sys.argv[1]);data=json.loads(source.read_text())
    if 'compiler' in data:
        print(f"Prebuilt Rodeo SHA-256 `{data['compiler']['sha256']}`. Measured {data['timestamp_utc']}.")
    else:
        print(f"Rodeo commit: `{data['rodeo_commit']}`. Measured {data['timestamp_utc']}.")
    print(f"\nHost: {data['cpu']}, {data['affinity_cpus']} available CPUs. {data['platform']}.")
    print('\nToolchains: '+ '; '.join(f'{k}: {v.splitlines()[0]}' for k,v in data['versions'].items())+'.')
    print('\n### Median wall time, milliseconds\n');rows(data,'ms')
    print('\n### Median peak RSS, MiB\n');rows(data,'rss_kib',1024)
    print('\n### Hello executable size, KiB\n\n| Language | As built | Stripped |\n| --- | ---: | ---: |')
    for lang, sizes in data['binary_bytes'].items():
        s=sizes['hello'];print(f"| {lang} | {s['as_built']/1024:,.1f} | {s['stripped']/1024:,.1f} |")
    if len(sys.argv)>2:
        c=json.loads(pathlib.Path(sys.argv[2]).read_text());print('\n### Hello build and ride latency, milliseconds\n\n| Measurement | Median | Min–max |\n| --- | ---: | ---: |')
        for key, values in c['samples'].items(): print(f'| `{key}` | {statistics.median(values):,.2f} | {min(values):,.2f}–{max(values):,.2f} |')
    print('\nBold marks the lowest observed median, not a statistically significant win. See raw trials for ranges. RSS does not sum concurrent worker-process memory.')


if __name__=='__main__':main()
