#!/usr/bin/env python3
"""Reproducible Linux benchmark; all outputs checked against independent expected values."""
import argparse, collections, contextlib, datetime, hashlib, json, os, pathlib, platform, random, shutil, signal, statistics, subprocess, sys, tempfile, time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
LANGS = ('Rodeo', 'Rust', 'Go', 'Python', 'Node')
MODES = ('startup','json_small','json_large','csv','wordfreq','dirwalk','strbuild','mapheavy','subproc','http','cpu_conc')


def command(args, **kw):
    return subprocess.run([str(x) for x in args], check=True, **kw)


def sha_file(path):
    h=hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda:f.read(1024*1024),b''): h.update(block)
    return h.hexdigest()


def line(s): return (s+'\n').encode('ascii')


def make_fixtures(folder, modes=MODES):
    folder.mkdir(parents=True,exist_ok=True)
    expected={}; info={}
    # Deterministic ASCII data, no external downloads or random Python hash seeds.
    for name,n in [('json_small',500),('json_large',505000)]:
        if name not in modes:
            continue
        p=folder/(name+'.json'); total=0
        with p.open('w',encoding='ascii') as f:
            f.write('[')
            for i in range(n):
                a=(i*37)%20003-10001;c=f'category-{i%97:02d}-'+('x'*(42+i%13));
                if i:f.write(',')
                f.write(json.dumps({'id':i,'amount':a,'category':c},separators=(',',':')))
                total+=i+a+len(c)
            f.write(']\n')
        expected[name]=line(f'{n} {total}');info[name]={'records':n,'bytes':p.stat().st_size,'sha256':sha_file(p)}
    if 'csv' in modes:
        p=folder/'csv.txt'; total=0;n=1000000
        with p.open('w',encoding='ascii') as f:
            for i in range(n):
                a=(i*37)%20003-10001; c=f'category-{i%97:02d}'
                f.write(f'{i},{a},{c}\n');total+=i+a+len(c)
        expected['csv']=line(f'{n} {total}');info['csv']={'rows':n,'bytes':p.stat().st_size,'sha256':sha_file(p)}
    if 'wordfreq' in modes:
        p=folder/'words.txt'; counts=collections.Counter();rng=random.Random(5807);size=0
        # Produce fixed chunks of 256 words until just over 100 MB.
        with p.open('w',encoding='ascii') as f:
            while size<100_000_000:
                words=[f'word{int((rng.random()**3)*4096):04d}' for _ in range(256)]
                record=' '.join(words)+'\n';f.write(record);size+=len(record);counts.update(words)
        expected['wordfreq']=b''.join(line(f'{word} {count}') for word,count in sorted(counts.items(),key=lambda x:(-x[1],x[0]))[:20]);info['wordfreq']={'words':sum(counts.values()),'unique':len(counts),'bytes':p.stat().st_size,'sha256':sha_file(p),'seed':5807}
    if 'dirwalk' in modes:
        d=folder/'tree';d.mkdir(exist_ok=True);n=100000;size=0;tree_hash=hashlib.sha256()
        for i in range(n):
            p=d/f'{i//1000:03d}'/f'{i%1000:03d}.txt';p.parent.mkdir(exist_ok=True);data=line(f'file-{i}');p.write_bytes(data);size+=len(data);tree_hash.update(str(p.relative_to(d)).encode()+b'\0'+data)
        expected['dirwalk']=line(f'{n} {size}');info['dirwalk']={'files':n,'bytes':size,'path_content_sha256':tree_hash.hexdigest()}
    if 'startup' in modes:
        expected['startup']=b'hello\n'; info['startup']={'program':'hello'}
    if 'strbuild' in modes:
        s=''.join(f'line-{i}-abcdefghijklmnopqrstuvwxyz0123456789\n' for i in range(500000)); expected['strbuild']=line(f'{len(s)} {s[:6]} {s[-5:-1]}');info['strbuild']={'appends':500000,'bytes':len(s)}
    if 'mapheavy' in modes:
        expected['mapheavy']=line(f'1000000 {sum(i*3+1 for i in range(1000000))}');info['mapheavy']={'inserts':1000000,'lookups':1000000,'keys':'string'}
    if 'subproc' in modes:
        expected['subproc']=line(str(sum(range(200))));info['subproc']={'processes':200,'command':'/bin/echo'}
    if 'http' in modes:
        expected['http']=line(str(sum(i*3+7 for i in range(500))));info['http']={'requests':500,'concurrency':8,'transport':'loopback HTTP/1.1, keep-alive'}
    if 'cpu_conc' in modes:
        # Independent sieve oracle, not the trial-division loop used by the benchmark programs.
        sieve=bytearray(b'\x01')*158000;sieve[:2]=b'\x00\x00'
        for i in range(2,int(len(sieve)**0.5)+1):
            if sieve[i]:sieve[i*i::i]=b'\x00'*len(sieve[i*i::i])
        expected['cpu_conc']=line(str(sum(sum(sieve[:n]) for n in range(150000,158000,1000))));info['cpu_conc']={'tasks':8,'limits':list(range(150000,158000,1000)),'workers':8,'algorithm':'trial division'}
    return expected,info


def build(out,env,rodeo=None):
    out.mkdir(parents=True,exist_ok=True)
    if rodeo is None:
        command(['cargo','build','--locked','--release','--manifest-path',ROOT/'Cargo.toml'],env=env)
        rodeo=ROOT/'target/release/rodeo'
    for n,source in [('rodeo-hello','hello'),('rodeo-workloads','workloads'),('rodeo-http','http')]:
        command([rodeo,'brand',HERE/'rodeo'/f'{source}.rodeo','-o',out/n],env=env)
    command(['rustc','-C','opt-level=3',HERE/'rust/hello.rs','-o',out/'rust-hello'],env=env)
    command(['cargo','build','--locked','--release','--manifest-path',HERE/'rust/Cargo.toml','--target-dir',out/'rust-target'],env=env)
    shutil.copy2(out/'rust-target/release/rodeo-bench-reference',out/'rust-workloads')
    for n,source in [('go-hello','hello'),('go-workloads','workloads'),('server','server')]:
        command(['go','build','-trimpath','-o',out/n,HERE/'go'/f'{source}.go'],env=env)
    command(['cc','-std=c11','-O2',HERE/'bench_run.c','-o',out/'bench_run'])


def run_one(wrapper,cmd,expected,env):
    proc=subprocess.Popen([str(wrapper),*map(str,cmd)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env,start_new_session=True)
    try: stdout,stderr=proc.communicate(timeout=180)
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid,signal.SIGKILL);proc.communicate();raise RuntimeError(f'timeout: {cmd}')
    if proc.returncode or stdout!=expected:
        raise RuntimeError(f'{cmd}: status={proc.returncode}, expected={expected[:500]!r}, actual={stdout[:500]!r}, stderr={stderr[-1000:]!r}')
    timing=[x for x in stderr.decode().splitlines() if x.startswith('BENCH ')]
    if len(timing)!=1: raise RuntimeError(f'invalid timing {stderr!r}')
    _,ms,rss=timing[0].split();return {'ms':float(ms),'rss_kib':int(rss)}


def cmd_for(lang,mode,arg,out):
    if mode=='startup':
        return {'Rodeo':[out/'rodeo-hello'],'Rust':[out/'rust-hello'],'Go':[out/'go-hello'],'Python':[sys.executable,HERE/'python/hello.py'],'Node':['node',HERE/'node/hello.mjs']}[lang]
    commands={'Rodeo':[out/('rodeo-http' if mode=='http' else 'rodeo-workloads')],'Rust':[out/'rust-workloads'],'Go':[out/'go-workloads'],'Python':[sys.executable,HERE/'python/workloads.py'],'Node':['node',HERE/'node/workloads.mjs']}
    return commands[lang]+[mode]+([arg] if arg is not None else [])


def binary_sizes(out):
    sizes={}
    for lang in ('Rodeo','Rust','Go'):
        sizes[lang]={}
        for kind in ('hello','workloads'):
            src=out/f'{lang.lower()}-{kind}';dst=src.with_suffix('.stripped')
            shutil.copy2(src,dst);command(['strip','--strip-all',dst])
            sizes[lang][kind]={'as_built':src.stat().st_size,'stripped':dst.stat().st_size}
    return sizes


def ucmd(cmd): return subprocess.check_output(cmd,text=True).strip()


@contextlib.contextmanager
def workload_server(out, modes):
    if 'http' not in modes:
        yield None
        return
    server = subprocess.Popen([str(out/'server')], stdout=subprocess.PIPE, text=True)
    try:
        url = server.stdout.readline().strip()
        if not url.startswith('http://127.0.0.1:'):
            raise RuntimeError('Loopback server did not provide a local URL')
        yield url
    finally:
        server.stdout.close()
        server.terminate()
        server.wait(timeout=10)


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--workdir',type=pathlib.Path,required=True,help='new or dedicated scratch directory, outside source tree');parser.add_argument('--output',type=pathlib.Path,required=True);parser.add_argument('--trials',type=int,default=10);parser.add_argument('--startup-trials',type=int,default=20);parser.add_argument('--warmups',type=int,default=1);parser.add_argument('--modes',nargs='+',choices=MODES,default=MODES,help='prepare fixtures and run only these workloads (all binaries still built)')
    parser.add_argument('--rodeo-bin', type=pathlib.Path, help='prebuilt compiler for all three Rodeo programs')
    parser.add_argument('--rodeo-source', help='user-supplied compiler origin')
    parser.add_argument('--rodeo-tree', help='user-supplied compiler Git tree ID')
    a=parser.parse_args();assert a.trials>0 and a.startup_trials>0 and a.warmups>=0
    work=a.workdir.resolve();work.mkdir(parents=True,exist_ok=True);out=work/'bin';folder=work/'fixtures';env=os.environ.copy();env.update(RODEO_CACHE=str(work/'cache'),GOCACHE=str(work/'gocache'),CGO_ENABLED='0',LC_ALL='C',PYTHONHASHSEED='0');
    compiler = None
    if a.rodeo_bin is None:
        if a.rodeo_source is not None or a.rodeo_tree is not None:
            parser.error('--rodeo-source and --rodeo-tree require --rodeo-bin')
    else:
        if not a.rodeo_bin.is_file() or not os.access(a.rodeo_bin, os.X_OK):
            parser.error('--rodeo-bin must name an executable file')
        if a.rodeo_tree is not None and (len(a.rodeo_tree) not in (40, 64) or
                                         any(c not in '0123456789abcdef' for c in a.rodeo_tree)):
            parser.error('--rodeo-tree requires a full lowercase hexadecimal Git tree ID')
        a.rodeo_bin = a.rodeo_bin.resolve(strict=True)
        scratch = pathlib.Path(tempfile.mkdtemp(prefix='candidate-', dir=work))
        out, folder = scratch/'bin', scratch/'fixtures'
        env['RODEO_CACHE'] = str(scratch/'cache')
        compiler = {'path': str(a.rodeo_bin), 'sha256': sha_file(a.rodeo_bin),
                    'version': command([a.rodeo_bin, '--version'], env=env,
                                       capture_output=True, text=True).stdout.strip(),
                    'source_label': a.rodeo_source, 'source_tree': a.rodeo_tree}
    build(out,env,a.rodeo_bin)
    if compiler and sha_file(a.rodeo_bin) != compiler['sha256']:
        raise RuntimeError('Compiler changed during build')
    expected,info=make_fixtures(folder, a.modes)
    with workload_server(out, a.modes) as url:
        paths={'json_small':folder/'json_small.json','json_large':folder/'json_large.json','csv':folder/'csv.txt','wordfreq':folder/'words.txt','dirwalk':folder/'tree','http':url}
        cpu=next((s.split(':',1)[1].strip() for s in pathlib.Path('/proc/cpuinfo').read_text().splitlines() if s.startswith('model name')),platform.processor())
        result={'schema_version':1,'timestamp_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'rodeo_commit':ucmd(['git','-C',str(ROOT),'rev-parse','HEAD']),'platform':platform.platform(),'cpu':cpu,'logical_cpus':os.cpu_count(),'affinity_cpus':len(os.sched_getaffinity(0)), 'load_average_start':list(os.getloadavg()),'versions':{'rust':ucmd(['rustc','--version']),'go':ucmd(['go','version']),'python':sys.version,'node':ucmd(['node','--version']),'cc':ucmd(['cc','--version']).splitlines()[0]},'method':{'trials':a.trials,'startup_trials':a.startup_trials,'warmups':a.warmups,'order_seed':51301,'rss':'Linux wait4 ru_maxrss, KiB; not summed across child processes','compiler_flags':'Rodeo brand defaults; Rust release opt-level=3; Go build -trimpath CGO_ENABLED=0','byte_verified':True,'warm_fs_cache':True,'launch_included':True},'fixtures':info,'expected_output_sha256':{k:hashlib.sha256(v).hexdigest() for k,v in expected.items()},'binary_bytes':binary_sizes(out),'runs':{}}
        if compiler:
            result['harness_commit'] = result.pop('rodeo_commit')
            result['compiler'] = compiler
        rng=random.Random(51301)
        for mode in a.modes:
            print(f'Running {mode}',flush=True); trials=a.startup_trials if mode=='startup' else a.trials
            samples={lang:[] for lang in LANGS}
            for i in range(-a.warmups,trials):
                order=list(LANGS);rng.shuffle(order)
                for lang in order:
                    sample=run_one(out/'bench_run',cmd_for(lang,mode,paths.get(mode),out),expected[mode],env)
                    if i>=0:samples[lang].append(sample)
            result['runs'][mode]=samples
            for lang in LANGS:
                print(f'  {lang:7} {statistics.median(s["ms"] for s in samples[lang]):9.2f} ms, {statistics.median(s["rss_kib"] for s in samples[lang])/1024:.2f} MiB',flush=True)
            a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(result,indent=2)+'\n')

if __name__=='__main__': main()
