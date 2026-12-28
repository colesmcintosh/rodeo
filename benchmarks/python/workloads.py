import collections, concurrent.futures, http.client, json, os, subprocess, sys, urllib.parse

def primes(n):
    total=0
    for k in range(2,n):
        d=2
        while d*d<=k and k%d: d+=1
        if d*d>k: total+=1
    return total

def http_group(arg):
    addr,worker=arg
    conn=http.client.HTTPConnection(addr)
    total=0
    try:
        for i in range(worker,500,8):
            conn.request('GET', f'/{i}')
            res = conn.getresponse()
            if res.status != 200:
                raise RuntimeError(f'GET /{i} returned HTTP {res.status}')
            total += int(res.read())
    finally: conn.close()
    return total

def main():
    mode=sys.argv[1]
    if mode in ('json_small','json_large'):
        with open(sys.argv[2],encoding='ascii') as f: rows=json.load(f)
        print(len(rows),sum(r['id']+r['amount']+len(r['category']) for r in rows))
    elif mode=='csv':
        count=total=0
        with open(sys.argv[2],encoding='ascii') as f:
            for line in f:
                if not line.strip(): continue
                i,a,c=line.rstrip('\n').split(','); count+=1; total+=int(i)+int(a)+len(c)
        print(count,total)
    elif mode=='wordfreq':
        counts=collections.Counter()
        with open(sys.argv[2],encoding='ascii') as f:
            for line in f: counts.update(line.split())
        for word,c in sorted(counts.items(),key=lambda x:(-x[1],x[0]))[:20]: print(word,c)
    elif mode=='dirwalk':
        count=total=0
        for root,dirs,files in os.walk(sys.argv[2]):
            for name in files: count+=1; total+=os.stat(os.path.join(root,name)).st_size
        print(count,total)
    elif mode=='strbuild':
        s=''.join(f'line-{i}-abcdefghijklmnopqrstuvwxyz0123456789\n' for i in range(500000));print(len(s),s[:6],s[-5:-1])
    elif mode=='mapheavy':
        values={f'key-{i}':i*3+1 for i in range(1000000)};print(len(values),sum(values[f'key-{i}'] for i in range(1000000)))
    elif mode=='subproc': print(sum(int(subprocess.check_output(['/bin/echo',str(i)])) for i in range(200)))
    elif mode=='http':
        addr=urllib.parse.urlsplit(sys.argv[2]).netloc
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool: print(sum(pool.map(http_group,[(addr,w) for w in range(8)])))
    elif mode=='cpu_conc':
        with concurrent.futures.ProcessPoolExecutor(max_workers=8) as pool: print(sum(pool.map(primes,range(150000,158000,1000))))
    else: raise ValueError(mode)
if __name__=='__main__': main()
