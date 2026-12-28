#!/usr/bin/env python3
"""Measure hello-world build latency and Rodeo ride cache behavior separately."""
import argparse, datetime, hashlib, json, os, pathlib, platform, random, shutil, statistics, subprocess, tempfile, time

HERE=pathlib.Path(__file__).resolve().parent
ROOT=HERE.parent


def checked(cmd,env,expected=None):
    p=subprocess.run([str(x) for x in cmd],env=env,check=True,capture_output=True,timeout=180)
    if expected is not None and p.stdout!=expected:raise RuntimeError(f'{cmd}: {p.stdout!r}')
    return p.stdout


def timed(cmd,env,expected=None):
    start=time.perf_counter_ns();checked(cmd,env,expected);return (time.perf_counter_ns()-start)/1e6


def cache_file(cache, pattern):
    matches = list(cache.glob(pattern))
    if len(matches) != 1 or not matches[0].is_file():
        raise RuntimeError(f'Expected one {pattern} in {cache}, found {matches}')
    return matches[0]


def file_stamp(path):
    # Reading a cached file may change its access time.
    st = path.stat()
    return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns


def artifacts(cache, backend):
    if backend == 'legacy':
        return cache_file(cache, 'rt-*/rodeo_rt.o'), cache_file(cache, '*/a.out')
    obj = cache_file(cache, 'c1/*/c1-obj-*/rodeo_rt.o')
    exe = cache_file(cache, 'c1/*/c1-bin-*/a.out')
    if obj.parent.parent != exe.parent.parent:
        raise RuntimeError('Mixed toolchain identities')
    for path in (obj, exe):
        digest = hashlib.sha256(path.parent.name.encode() + path.read_bytes()).hexdigest()
        if path.with_name('sha256').read_bytes() != digest.encode():
            raise RuntimeError(f'Invalid c1 digest for {path}')
    return obj, exe


def seed_object(warm, cache, obj, backend):
    # c1 requires private ancestors and a key-bound digest. Never seed a hint or lock.
    seed = cache / obj.relative_to(warm)
    cache.mkdir(mode=0o700)
    directory = cache
    for part in seed.parent.relative_to(cache).parts:
        directory /= part
        directory.mkdir(mode=0o700)
    shutil.copy2(obj, seed)
    if backend == 'c1':
        shutil.copy2(obj.with_name('sha256'), seed.with_name('sha256'))
    return file_stamp(seed)


def preflight(ride, root, env, expected):
    # Only wrap CC for the untimed validation. A wrapper changes compiler identity.
    log = root / 'events'
    wrapper = root / 'counter'
    wrapper.write_text("""#!/bin/sh
set -eu
event=other
for arg do
    case "$arg" in
        --version) event=version; break ;;
        -c) event=compile; break ;;
        -o) event=link ;;
    esac
done
echo "$event" >> "$EVENTS"
exec "$REAL_CC" "$@"
""")
    wrapper.chmod(0o700)
    env = env | {'CC': str(wrapper), 'REAL_CC': env.get('CC', 'cc'), 'EVENTS': str(log)}
    events = {}
    def run(name, cache, wanted):
        log.write_bytes(b'')
        checked(ride, env | {'RODEO_CACHE': str(cache)}, expected)
        events[name] = log.read_text().splitlines()
        if events[name] != wanted:
            raise RuntimeError(f'Unexpected {name} compiler calls: {events[name]}')

    cold = root / 'cold'
    run('cold', cold, ['version', 'compile', 'link'])
    backend = 'c1' if (cold / 'c1').is_dir() else 'legacy'
    obj, exe = artifacts(cold, backend)
    before = file_stamp(obj), file_stamp(exe)
    partial = root / 'partial'
    seed = seed_object(cold, partial, obj, backend)
    run('runtime_only', partial, ['version', 'link'])
    if file_stamp(artifacts(partial, backend)[0]) != seed:
        raise RuntimeError('Seeded object replaced')
    run('warm', cold, [])
    if tuple(map(file_stamp, artifacts(cold, backend))) != before:
        raise RuntimeError('Warm artifacts changed')
    return {'backend': backend, 'calls': events}


def prebuilt_ride(args, work, env, expected):
    rodeo = args.rodeo_bin.resolve(strict=True)
    source = HERE / 'rodeo/hello.rodeo'
    ride = [rodeo, 'ride', source]
    cc = env.get('CC', 'cc')
    # Pin the inputs before the version probe. Recheck outside all timed regions.
    source_sha = hashlib.sha256(source.read_bytes()).hexdigest()
    compiler = {
        'path': str(rodeo),
        'sha256': hashlib.sha256(rodeo.read_bytes()).hexdigest(),
        'bytes': rodeo.stat().st_size,
        'source_label': args.rodeo_source,
    }

    def verify_inputs():
        if hashlib.sha256(rodeo.read_bytes()).hexdigest() != compiler['sha256']:
            raise RuntimeError('Prebuilt compiler changed during benchmark')
        if hashlib.sha256(source.read_bytes()).hexdigest() != source_sha:
            raise RuntimeError('Hello fixture changed during benchmark')

    versions = {name: checked([tool, '--version'], env).decode().strip()
                for name, tool in [('rodeo', rodeo), ('cc', cc)]}
    samples = {'rodeo_ride_cold': [], 'rodeo_ride_runtime_only': [], 'rodeo_ride_warm': []}
    rng = random.Random(5111)
    with tempfile.TemporaryDirectory(prefix='compile-', dir=work) as temp:
        root = pathlib.Path(temp)
        if args.preflight_only:
            controls = preflight(ride, root, env, expected)
            verify_inputs()
            return {'mode': 'preflight', 'compiler': compiler, 'versions': versions, 'cc': cc,
                    **controls}
        warm = root / 'primed'
        primed = env | {'RODEO_CACHE': str(warm)}
        checked(ride, primed, expected)
        backend = 'c1' if (warm / 'c1').is_dir() else 'legacy'
        obj, exe = artifacts(warm, backend)
        sizes = {'runtime_object': obj.stat().st_size, 'executable': exe.stat().st_size}

        for i in range(args.trials):
            order = ['rodeo_ride_cold', 'rodeo_ride_runtime_only']
            rng.shuffle(order)
            for kind in order:
                cache = root / f'{kind}-{i}'
                trial = env | {'RODEO_CACHE': str(cache)}
                if kind == 'rodeo_ride_runtime_only':
                    before = seed_object(warm, cache, obj, backend)
                samples[kind].append(timed(ride, trial, expected))
                runtime, _ = artifacts(cache, backend)
                if kind == 'rodeo_ride_runtime_only' and file_stamp(runtime) != before:
                    raise RuntimeError('Runtime object changed during runtime-only trial')

        before = file_stamp(exe)
        for _ in range(args.ride_trials):
            samples['rodeo_ride_warm'].append(timed(ride, primed, expected))
            if file_stamp(exe) != before:
                raise RuntimeError('Cached executable changed during warm trial')

    verify_inputs()
    return {
        'timestamp_utc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
        'mode': 'prebuilt', 'backend': backend, 'compiler': compiler, 'versions': versions, 'cc': cc,
        'platform': platform.platform(), 'cache_bytes': sizes,
        'workload': 'standalone hello world',
        'source_sha256': source_sha,
        'trials': args.trials, 'ride_trials': args.ride_trials,
        'units': 'ms', 'samples': samples,
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--workdir', type=pathlib.Path, required=True)
    p.add_argument('--output', type=pathlib.Path, required=True)
    p.add_argument('--trials', type=int, default=5)
    p.add_argument('--ride-trials', type=int, default=20)
    p.add_argument('--rodeo-bin', type=pathlib.Path, help='only benchmark ride using this executable')
    p.add_argument('--rodeo-source', help='user-supplied origin of --rodeo-bin, e.g. tag or build URL')
    p.add_argument('--preflight-only', action='store_true', help='verify ride compiler calls without timing')
    a = p.parse_args()
    if a.preflight_only and a.rodeo_bin is None:
        p.error('--preflight-only requires --rodeo-bin')
    if a.trials < 1 or a.ride_trials < 1:
        p.error('trial counts must be positive')
    if a.rodeo_source is not None and a.rodeo_bin is None:
        p.error('--rodeo-source requires --rodeo-bin')
    work = a.workdir.resolve()
    work.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env.update(LC_ALL='C', CGO_ENABLED='0')
    expected = b'hello\n'
    if a.rodeo_bin is not None:
        result = prebuilt_ride(a, work, env, expected)
    else:
        result = comparative(a, work, env, expected)
    a.output.parent.mkdir(parents=True, exist_ok=True)
    a.output.write_text(json.dumps(result, indent=2) + '\n')
    if a.preflight_only:
        return
    for k, v in result['samples'].items():
        print(f'{k}: {statistics.median(v):.2f} ms ({min(v):.2f}–{max(v):.2f})')


def comparative(a, work, env, expected):
    rodeo = ROOT / 'target/release/rodeo'
    # Setup compilation is not measured. The runner uses the user's chosen toolchains.
    checked(['cargo','build','--locked','--release','--manifest-path',ROOT/'Cargo.toml'],env)
    kinds=['rodeo_brand_cold','rodeo_brand_warm','rustc_optimized','go_build_cold','go_build_warm','rodeo_ride_cold']
    samples={k:[] for k in kinds};rng=random.Random(5111)
    with tempfile.TemporaryDirectory(prefix='compile-',dir=work) as temp:
        temp=pathlib.Path(temp);warm=env|{'RODEO_CACHE':str(temp/'rodeo-cache'),'GOCACHE':str(temp/'go-cache')}
        def build_cmd(kind,out):
            if kind.startswith('rodeo'):return [rodeo,'brand',HERE/'rodeo/hello.rodeo','-o',out]
            if kind.startswith('rust'):return ['rustc','-C','opt-level=3',HERE/'rust/hello.rs','-o',out]
            return ['go','build','-trimpath','-o',out,HERE/'go/hello.go']
        for kind in ('rodeo_brand_warm','go_build_warm','rustc_optimized'):
            out=temp/'primer';checked(build_cmd(kind,out),warm);checked([out],warm,expected)
        for i in range(a.trials):
            order=kinds[:];rng.shuffle(order)
            for kind in order:
                if kind.endswith('_cold'):
                    trial=env|{'RODEO_CACHE':str(temp/f'rodeo-cold-{i}-{kind}'),'GOCACHE':str(temp/f'go-cold-{i}-{kind}')}
                else: trial=warm
                if kind=='rodeo_ride_cold':
                    elapsed=timed([rodeo,'ride',HERE/'rodeo/hello.rodeo'],trial,expected)
                else:
                    dst=temp/f'{kind}-{i}';elapsed=timed(build_cmd(kind,dst),trial);checked([dst],trial,expected)
                samples[kind].append(elapsed)
        ride=[rodeo,'ride',HERE/'rodeo/hello.rodeo'];checked(ride,warm,expected);samples['rodeo_ride_warm']=[timed(ride,warm,expected) for _ in range(a.ride_trials)]
    result={'timestamp_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'rodeo_commit':checked(['git','-C',ROOT,'rev-parse','HEAD'],env).decode().strip(),'versions':{k:checked(cmd,env).decode().strip() for k,cmd in {'rust':['rustc','--version'],'go':['go','version'],'cc':['cc','--version']}.items()},'trials':a.trials,'ride_trials':a.ride_trials,'units':'ms','workload':'standalone hello world','samples':samples}
    return result


if __name__=='__main__':main()
