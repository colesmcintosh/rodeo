"""Use Cargo's build result even with a custom target directory or target triple."""
import json
import os
from pathlib import Path
import subprocess


def build_binary(manifest, name, env, *, target_dir=None, timeout=None):
    cmd = ['cargo', 'build', '--locked', '--release', '--manifest-path', manifest,
           '--message-format=json-render-diagnostics']
    if target_dir is not None:
        cmd.extend(['--target-dir', target_dir])
    result = subprocess.run(cmd, check=True, env=env, stdout=subprocess.PIPE, timeout=timeout)
    matches = []
    for raw in result.stdout.splitlines():
        msg = json.loads(raw)
        if msg['reason'] != 'compiler-artifact':
            continue
        target = msg['target']
        if target['name'] == name and 'bin' in target['kind'] and msg.get('executable'):
            matches.append(Path(msg['executable']))
    if len(matches) != 1:
        raise RuntimeError(f'Expected one Cargo executable for {name}, found {matches}')
    path = matches[0]
    if not path.is_absolute() or not path.is_file() or not os.access(path, os.X_OK):
        raise RuntimeError(f'Invalid Cargo executable for {name}: {path}')
    return path
