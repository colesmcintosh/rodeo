#!/usr/bin/env python3
"""Measure hello-world build latency and Rodeo ride cache behavior separately."""
import argparse, datetime, json, os, pathlib, random, shutil, statistics, subprocess, tempfile, time

HERE=pathlib.Path(__file__).resolve().parent
ROOT=HERE.parent


def checked(cmd,env,expected=None):
    p=subprocess.run([str(x) for x in cmd],env=env,check=True,capture_output=True,timeout=180)
    if expected is not None and p.stdout!=expected:raise RuntimeError(f'{cmd}: {p.stdout!r}')
    return p.stdout


def timed(cmd,env,expected=None):
    start=time.perf_counter_ns();checked(cmd,env,expected);return (time.perf_counter_ns()-start)/1e6


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--workdir',type=pathlib.Path,required=True);p.add_argument('--output',type=pathlib.Path,required=True);p.add_argument('--trials',type=int,default=5);p.add_argument('--ride-trials',type=int,default=20);a=p.parse_args();assert a.trials>0 and a.ride_trials>0
    work=a.workdir.resolve();work.mkdir(parents=True,exist_ok=True);env=os.environ.copy();env.update(LC_ALL='C',CGO_ENABLED='0');rodeo=ROOT/'target/release/rodeo';expected=b'hello\n'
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
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(result,indent=2)+'\n');print('\n'.join(f'{k}: {statistics.median(v):.2f} ms ({min(v):.2f}–{max(v):.2f})' for k,v in samples.items()))

if __name__=='__main__':main()
