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


def prebuilt_ride(args, work, env, expected):
    rodeo = args.rodeo_bin.resolve(strict=True)
    source = HERE / 'rodeo/hello.rodeo'
    ride = [rodeo, 'ride', source]
    cc = env.get('CC', 'cc')
    versions = {name: checked([tool, '--version'], env).decode().strip()
                for name, tool in [('rodeo', rodeo), ('cc', cc)]}
    compiler = {
        'path': str(rodeo),
        'sha256': hashlib.sha256(rodeo.read_bytes()).hexdigest(),
        'bytes': rodeo.stat().st_size,
        'source_label': args.rodeo_source,
    }
    samples = {'rodeo_ride_cold': [], 'rodeo_ride_runtime_only': [], 'rodeo_ride_warm': []}
    rng = random.Random(5111)
    with tempfile.TemporaryDirectory(prefix='compile-', dir=work) as temp:
        root = pathlib.Path(temp)
        warm = root / 'primed'
        primed = env | {'RODEO_CACHE': str(warm)}
        checked(ride, primed, expected)
        obj = cache_file(warm, 'rt-*/rodeo_rt.o')
        exe = cache_file(warm, '*/a.out')
        sizes = {'runtime_object': obj.stat().st_size, 'executable': exe.stat().st_size}

        for i in range(args.trials):
            order = ['rodeo_ride_cold', 'rodeo_ride_runtime_only']
            rng.shuffle(order)
            for kind in order:
                cache = root / f'{kind}-{i}'
                trial = env | {'RODEO_CACHE': str(cache)}
                if kind == 'rodeo_ride_runtime_only':
                    # Copy only the matching object, never an executable or lock.
                    seed = cache / obj.relative_to(warm)
                    seed.parent.mkdir(parents=True)
                    shutil.copyfile(obj, seed)
                    before = file_stamp(seed)
                samples[kind].append(timed(ride, trial, expected))
                runtime = cache_file(cache, 'rt-*/rodeo_rt.o')
                cache_file(cache, '*/a.out')
                if kind == 'rodeo_ride_runtime_only' and file_stamp(runtime) != before:
                    raise RuntimeError('Runtime object changed during runtime-only trial')

        before = file_stamp(exe)
        for _ in range(args.ride_trials):
            samples['rodeo_ride_warm'].append(timed(ride, primed, expected))
            if file_stamp(exe) != before:
                raise RuntimeError('Cached executable changed during warm trial')

    return {
        'timestamp_utc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
        'mode': 'prebuilt', 'compiler': compiler, 'versions': versions, 'cc': cc,
        'platform': platform.platform(), 'cache_bytes': sizes,
        'workload': 'standalone hello world',
        'source_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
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
    a = p.parse_args()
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
