#!/usr/bin/env python3
"""Tests of HTTP server, RPC, authentication and rejection of bad updates.

Usage: test_http.py http://address[:port]
"""
import asyncio, json, requests, sys, time, websockets, hashlib
from requests.auth import HTTPDigestAuth
B=sys.argv[1].rstrip('/')
def rpc(m, a=None, auth=None, **k):
    r=requests.post(f'{B}/rpc/{m}', json=a or {}, auth=auth, timeout=20, **k); 
    try: return r.status_code, r.json()
    except Exception: return r.status_code, r.text
ok=True
def ck(n,c,x=''):
    global ok; ok&=bool(c); print('PASS' if c else 'FAIL', n, '' if c else x)
s,i=rpc('Shelly.GetInfo'); ck('GetInfo',s==200 and i['version'],i)
s,i=rpc('Shelly.GetInfoExt'); ck('GetInfoExt',s==200,i); print(json.dumps(i)[:1500])
r=requests.get(f'{B}/rpc/Shelly.GetInfo'); ck('GET rpc',r.ok)
s,i=rpc('Nope'); ck('404 rpc',s in(404,500,400),(s,i)); print(s,i)
r=requests.get(f'{B}/xyz'); ck('404',r.status_code==404)
r=requests.get(f'{B}/conf9.json'); ck('config not served',r.status_code==404,r.status_code)
# keepalive
se=requests.Session()
for _ in range(20): r=se.get(B+'/'); assert r.status_code==200 and len(r.content)>50000,(r.status_code,len(r.content))
ck('keepalive x20',True)
async def ws():
    async with websockets.connect(B.replace('http','ws',1)+'/rpc') as w:
        for n in range(30):
            await w.send(json.dumps({'id':n,'method':'Shelly.GetInfoExt'})); r=json.loads(await asyncio.wait_for(w.recv(),20)); assert r['id']==n and 'result' in r,r
        big='x'*3000
        await w.send(json.dumps({'id':99,'method':'Shelly.SetConfig','params':{'id':-1,'type':-1,'config':{'name':big}}})); print((await asyncio.wait_for(w.recv(),20))[:150])
asyncio.run(ws()); ck('ws rpc',True)
realm=rpc('Shelly.GetInfo')[1]['device_id']
h=hashlib.sha256(f'admin:{realm}:pw'.encode()).hexdigest()
s,r=rpc('Shelly.SetAuth',{'user':'admin','realm':realm,'ha1':h}); ck('SetAuth',s==200,(s,r)); print(s,r)
s,r=rpc('Shelly.GetInfoExt'); ck('unauth rejected',s==401,(s,r))
r=requests.get(f'{B}/'); print('index w/ auth on:',r.status_code)
s,r=rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','pw')); ck('auth ok',s==200,(s,r))
s,r=rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','bad')); ck('auth bad',s==401,(s,r))
r=requests.post(f'{B}/update',files={'f':b'x'}); ck('update needs auth',r.status_code==401,r.status_code)
s,r=rpc('Shelly.SetAuth',{'user':'admin','realm':realm,'ha1':''},auth=HTTPDigestAuth('admin','pw')); print(s,r)
s,r=rpc('Shelly.GetInfoExt'); ck('auth off',s==200,(s,r))
r=requests.post(f'{B}/update',files={'f':('x.zip',b'not a zip'*300)}); print('bad update',r.status_code,r.text)
s,i=rpc('Shelly.GetInfo'); ck('alive',s==200)
print('ALL OK' if ok else 'FAILED')
sys.exit(0 if ok else 1)
