import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
function primes(n) { let count=0; for(let k=2;k<n;k++){let d=2;while(d*d<=k&&k%d)d++;if(d*d>k)count++;}return count; }
function walk(root) {let count=0,bytes=0;for(const d of fs.readdirSync(root,{withFileTypes:true})){const p=path.join(root,d.name);if(d.isDirectory()){const [n,b]=walk(p);count+=n;bytes+=b;}else if(d.isFile()){count++;bytes+=fs.statSync(p).size;}}return [count,bytes];}
if(!isMainThread) parentPort.postMessage(primes(workerData));
else { const mode=process.argv[2], arg=process.argv[3];switch(mode){
case 'json_small':case 'json_large':{const rows=JSON.parse(fs.readFileSync(arg,'utf8'));console.log(rows.length,rows.reduce((s,r)=>s+r.id+r.amount+r.category.length,0));break;}
case 'csv':{let count=0,total=0;for(const line of fs.readFileSync(arg,'utf8').split('\n')){if(!line)continue;const [i,a,c]=line.split(',');count++;total+=Number(i)+Number(a)+c.length;}console.log(count,total);break;}
case 'wordfreq':{const counts=new Map();const data=fs.readFileSync(arg,'utf8');for(const line of data.split('\n'))for(const word of line.split(' '))if(word)counts.set(word,(counts.get(word)??0)+1);for(const [w,c] of [...counts].sort((a,b)=>b[1]-a[1]||(a[0]<b[0]?-1:a[0]>b[0]?1:0)).slice(0,20))console.log(w,c);break;}
case 'dirwalk':console.log(...walk(arg));break;
case 'strbuild':{let s='';for(let i=0;i<500000;i++)s+=`line-${i}-abcdefghijklmnopqrstuvwxyz0123456789\n`;console.log(s.length,s.slice(0,6),s.slice(-5,-1));break;}
case 'mapheavy':{const values=new Map();for(let i=0;i<1000000;i++)values.set(`key-${i}`,i*3+1);let sum=0;for(let i=0;i<1000000;i++)sum+=values.get(`key-${i}`);console.log(values.size,sum);break;}
case 'subproc':{let total=0;for(let i=0;i<200;i++)total+=Number(execFileSync('/bin/echo',[String(i)],{encoding:'utf8'}));console.log(total);break;}
case 'http':{const totals=await Promise.all(Array.from({length:8},(_,worker)=>(async()=>{let sum=0;for(let i=worker;i<500;i+=8){const res=await fetch(`${arg}/${i}`, { redirect: 'manual' });if(res.status!==200)throw Error(`GET /${i} returned HTTP ${res.status}`);sum+=Number(await res.text());}return sum;})()));console.log(totals.reduce((s,x)=>s+x,0));break;}
case 'cpu_conc':{const results=await Promise.all(Array.from({length:8},(_,i)=>new Promise((resolve,reject)=>{const w=new Worker(new URL(import.meta.url),{workerData:150000+i*1000});w.on('message',resolve).on('error',reject); })));console.log(results.reduce((s,x)=>s+x,0));break;}
default:throw Error(mode);}}
