#!/usr/bin/env python3
"""Tests of HTTP server, RPC, authentication and rejection of bad updates.

Usage: test_http.py http://address[:port]
"""
import asyncio, json, os, requests, sys, time, websockets, hashlib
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
# Log: there has to be something at once, and browsers must not wait for more.
with requests.get(f'{B}/debug/log?follow=1', stream=True, timeout=20) as r:
    ck('log is not delayed by browsers',r.headers.get('X-Content-Type-Options')=='nosniff',r.headers)
    t=time.time(); log=''; data=r.iter_content(1)
    while 'Uptime:' not in log and time.time()-t<20: log+=next(data).decode('latin1')
    ck('log starts at once',log.startswith('App: ') and time.time()-t<5,(time.time()-t,log))
    if '127.0.0.1' not in B:  # Linux version only writes its log to the terminal.
        while 'shelly_main.cpp' not in log and time.time()-t<20: log+=next(data).decode('latin1')
        ck('log continues','shelly_main.cpp' in log,log)
async def ws():
    async with websockets.connect(B.replace('http','ws',1)+'/rpc') as w:
        for n in range(30):
            await w.send(json.dumps({'id':n,'method':'Shelly.GetInfoExt'})); r=json.loads(await asyncio.wait_for(w.recv(),20)); assert r['id']==n and 'result' in r,r
        big='x'*3000
        await w.send(json.dumps({'id':99,'method':'Shelly.SetConfig','params':{'id':-1,'type':-1,'config':{'name':big}}})); print((await asyncio.wait_for(w.recv(),20))[:150])
asyncio.run(ws()); ck('ws rpc',True)
# Requests from web sites.
HOST=B.split('://')[1]; UA={'User-Agent':'Mozilla/5.0 (X11; Linux x86_64)'}; EVIL='http://evil.example'
def req(method, path, **h):
    r=requests.request(method, B+path, data=b'{}' if method=='POST' else None, headers={k.replace('_','-'):v for k,v in h.items()}, timeout=20)
    return r.status_code, r.headers.get('Access-Control-Allow-Origin'), r.text
def source(name, want, method, path, **h):
    r=req(method, path, **h); ck(f'source: {name}', r[0]==want, r); return r
def ws_source(origin, path='/rpc'):
    async def f():
        try:
            async with websockets.connect(B.replace('http','ws',1)+path, origin=origin) as w:
                await w.send('{"id":1,"method":"Shelly.GetInfo"}'); return 'result' in await asyncio.wait_for(w.recv(),20)
        except websockets.exceptions.InvalidStatus as e: return e.response.status_code
    return asyncio.run(f())
r=source('own page',200,'POST','/rpc/Shelly.GetInfoExt',Origin=f'http://{HOST}',**UA)
source('other site',403,'POST','/rpc/Shelly.GetInfoExt',Origin=EVIL)
r=source('discovery',200,'POST','/rpc/Shelly.GetInfo',Origin=EVIL); ck('discovery: CORS header',r[1]==EVIL,r)
source('discovery by a link',200,'GET','/rpc/Shelly.GetInfo',Origin='null',**UA)
source('discovery preflight',200,'OPTIONS','/rpc/Shelly.GetInfo',Origin=EVIL)
source('other method after public one',403,'POST','/rpc/Shelly.GetInfoExt?/rpc/Shelly.GetInfo',Origin=EVIL)
source('all methods',403,'POST','/rpc',Origin=EVIL)
ck('source: WebSocket at a public address',ws_source(EVIL,'/rpc/Shelly.GetInfo')==403)
source('hidden site',403,'POST','/rpc/Shelly.GetInfoExt',Origin='null')
source('other port',403,'POST','/rpc/Shelly.GetInfoExt',Origin=f'http://{HOST.split(":")[0]}:1234')
r=source('preflight',403,'OPTIONS','/rpc/Shelly.GetInfoExt',Origin=EVIL); ck('no CORS headers',r[1] is None,r)
r=source('no origin',200,'POST','/rpc/Shelly.GetInfoExt'); ck('no CORS headers w/o origin',r[1] is None,r)
r=requests.post(f'{B}/update',files={'f':('x.zip',b'not a zip'*300)},headers={'Origin':EVIL}); ck('source: update',r.status_code==403,(r.status_code,r.text))
source('link to action',403,'GET','/rpc/Sys.Reboot',**UA)
source('link to action, other site',403,'GET','/rpc/Sys.Reboot',Referer=EVIL+'/x',**UA)
r=requests.get(f'{B}/ota?url=http://x/y.zip'); ck('/ota cannot be shown in another page',r.status_code==200 and r.headers.get('X-Frame-Options')=='DENY' and 'frame-ancestors' in r.headers.get('Content-Security-Policy',''),r.headers)
r=requests.get(f'{B}/'); ck('main page can',r.status_code==200 and 'X-Frame-Options' not in r.headers,r.headers)
source('link to revert',403,'GET','/update/revert',**UA)
source('link to information',200,'GET','/rpc/Shelly.GetInfoExt',**UA)
source('action from own page',200,'GET','/rpc/RPC.Ping',Referer=B+'/',**UA)
source('action from own page 2',200,'GET','/rpc/Config.Save',Referer=B+'/',**UA)
source('action from a script',200,'GET','/rpc/Config.Save')
source('page',200,'GET','/',**UA)
ck('source: own WebSocket',ws_source(f'http://{HOST}') is True); ck('source: WebSocket',ws_source(EVIL)==403)
for h in ('shelly1','shelly1.local','Shelly1.LOCAL:80','garage.fritz.box','10.0.0.1:81','[fe80::1]:80','x.home.arpa'):
    source(f'host {h}',200,'POST','/rpc/Shelly.GetInfoExt',Host=h)
for h in ('evil.example','evil.example:80','10.0.0.1.evil.example','local.evil.example','evillocal.example.','1.2.3.4x.com'):
    source(f'host {h}',403,'POST','/rpc/Shelly.GetInfoExt',Host=h)
# Several requests in one connection.
se=requests.Session(); ck('keepalive, then other site',se.get(B+'/').ok and se.post(f'{B}/rpc/Shelly.GetInfoExt',data=b'{}',headers={'Origin':EVIL}).status_code==403)
s,r=rpc('Config.Set',{'config':{'http':{'allowed_hosts':'dash.example, *.my.example'}}}); ck('set allowed hosts',s==200,(s,r))
r=source('allowed site',200,'POST','/rpc/Shelly.GetInfoExt',Origin='https://dash.example:8123'); ck('CORS header',r[1]=='https://dash.example:8123',r)
source('allowed preflight',200,'OPTIONS','/rpc/Shelly.GetInfoExt',Origin='https://a.my.example')
source('allowed host',200,'POST','/rpc/Shelly.GetInfoExt',Host='s1.my.example')
source('allowed proxy',200,'POST','/rpc/Shelly.GetInfoExt',Host='10.1.1.1',Origin='https://s1.my.example')
source('not allowed host',403,'POST','/rpc/Shelly.GetInfoExt',Host='xmy.example')
source('not allowed site',403,'POST','/rpc/Shelly.GetInfoExt',Origin='https://notdash.example')
rpc('Config.Set',{'config':{'http':{'allowed_hosts':''}}}); source('not allowed anymore',403,'POST','/rpc/Shelly.GetInfoExt',Origin='https://dash.example')
s,r=rpc('Shelly.SetConfig',{'config':{'allowed_hosts':'a.example,*.b.example'}}); ck('set allowed hosts in UI',s==200,(s,r))
s,r=rpc('Shelly.GetInfoExt'); ck('allowed hosts in info',r['allowed_hosts']=='a.example,*.b.example',r)
source('allowed site from UI',200,'POST','/rpc/Shelly.GetInfoExt',Origin='http://x.b.example')
s,r=rpc('Shelly.SetConfig',{'config':{'allowed_hosts':'http://a/"x'}}); ck('invalid allowed hosts',s!=200,(s,r))
s,r=rpc('Shelly.SetConfig',{'config':{'debug_en':False}}); s,r=rpc('Shelly.GetInfoExt'); ck('allowed hosts not changed',r['allowed_hosts']=='a.example,*.b.example',r)
s,r=rpc('Shelly.SetConfig',{'config':{'allowed_hosts':''}}); ck('remove allowed hosts',s==200,(s,r)); source('not allowed anymore 2',403,'POST','/rpc/Shelly.GetInfoExt',Origin='http://a.example')
# Time server. The device connects again after each change, and saves the settings, which is slow in an emulator.
def settle():
    ok=0
    for _ in range(60):
        time.sleep(1); t=time.time()
        try: s,r=rpc('Shelly.GetInfoExt'); ok=ok+1 if s==200 and not r['wifi_connecting'] and time.time()-t<.5 else 0
        except requests.exceptions.RequestException: ok=0
        if ok==10: return
    ck('connected again',False)
s,r=rpc('Shelly.GetInfoExt'); ck('time server is automatic',r['wifi_ntp']=='' and r['wifi1_ntp']=='',r)
s,r=rpc('Shelly.SetWifiConfig',{'sta1':{'ntp_server':'a b'}}); ck('invalid time server',s!=200,(s,r))
s,r=rpc('Shelly.SetWifiConfig',{'sta1':{'ntp_server':'ntp.example.com'}}); ck('set time server',s==200,(s,r)); settle()
s,r=rpc('Shelly.GetInfoExt'); ck('time server in info',r['wifi1_ntp']=='ntp.example.com' and r['wifi_ntp']=='',r)
s,r=rpc('Shelly.SetWifiConfig',{'sta1':{'ntp_server':''}}); settle(); s,r=rpc('Shelly.GetInfoExt'); ck('time server is automatic again',r['wifi1_ntp']=='',r)
ck('reason of the start',r['resets']['reason'] and not r['resets']['report'],r)
r=requests.get(f'{B}/debug/crash'); ck('no crash report',r.status_code==404,r.status_code)
# Passwords and keys.
rpc('Config.Set',{'config':{'hap':{'salt':'SECRET1','verifier':'SECRET2'}}})
s,r=rpc('Config.Get'); ck('Config.Get',s==200 and 'http' in r and 'setup_id' in r['hap'],(s,r)); ck('no secrets in Config.Get',not any(x in json.dumps(r) for x in ('SECRET','"pass"')),r)
s,r=rpc('Config.Get',{'key':'hap.salt'}); ck('Config.Get of a secret',s==403,(s,r))
s,r=rpc('Config.Get',{'key':'device.id'}); ck('Config.Get of a value',s==200 and r,(s,r))
rpc('Config.Set',{'config':{'hap':{'salt':'','verifier':''}}})
files=rpc('FS.List')[1]; ck('FS.List','kvs.json' in files,files)
for f in ('kvs.json','/kvs.json','conf0.json','conf9.json','passwd256','/old/conf9.json'):
    s,r=rpc('FS.Get',{'filename':f}); ck(f'FS.Get {f}',s==403,(s,r))
s,r=rpc('FS.Rename',{'src':'kvs.json','dst':'x.txt'}); ck('FS.Rename of a secret',s==403,(s,r))
s,r=rpc('FS.Get',{'filename':'favicon.ico.gz'}); ck('FS.Get',s==200 and r['data'],(s,str(r)[:99]))
realm=rpc('Shelly.GetInfo')[1]['device_id']
h=hashlib.sha256(f'admin:{realm}:pw'.encode()).hexdigest()
s,r=rpc('Shelly.SetAuth',{'user':'admin','realm':realm,'ha1':h}); ck('SetAuth',s==200,(s,r)); print(s,r)
s,r=rpc('Shelly.GetInfoExt'); ck('unauth rejected',s==401,(s,r))
r=requests.get(f'{B}/'); print('index w/ auth on:',r.status_code)
s,r=rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','pw')); ck('auth ok',s==200,(s,r))
s,r=rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','bad')); ck('auth bad',s==401,(s,r))
# Guessing of passwords: 3 s after every wrong one, 5 minutes after 5 of them.
good=HTTPDigestAuth('admin','pw')
def rpc_auth(pw):
    """Credentials in the body, as the web interface does it."""
    f={'id':1,'method':'Shelly.GetInfoExt'}
    e=requests.post(f'{B}/rpc',json=f,timeout=20)
    n=str(int(e.headers['WWW-Authenticate'].split('nonce="')[1].split('"')[0],16)) if e.status_code==401 else str(json.loads(e.json()['error']['message'])['nonce'])
    H=lambda x: hashlib.sha256(x.encode()).hexdigest()
    f['auth']={'realm':realm,'username':'admin','nonce':int(n),'cnonce':'c','algorithm':'SHA-256','response':H(f"{H(f'admin:{realm}:{pw}')}:{n}:1:c:auth:{H('dummy_method:dummy_uri')}")}
    r=requests.post(f'{B}/rpc',json=f,timeout=20)
    try: j=r.json()
    except Exception: return r.status_code,r.text
    return (j['error']['code'],j['error']['message']) if 'error' in j else (200,j['result'])
r=requests.post(f'{B}/rpc/Shelly.GetInfoExt',auth=good,timeout=20); ck('wait after a wrong password',r.status_code==429 and 0<int(r.headers['Retry-After'])<=3,(r.status_code,r.headers))

for _ in range(5):
    # An emulator can be too slow for this: only counts if the 3 s were not over.
    rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','bad')); t=time.time()
    s,r=rpc_auth('pw'); t=time.time()-t; print(f'took {t:.2f} s')
    if s==429 or t<3: break
ck('wait after a wrong password, RPC',s==429 and 0<json.loads(r)['wait']<=3,(s,r,t))
s,r=rpc('Shelly.GetInfoExt'); ck('no password is not an attempt',s==401,(s,r))
time.sleep(3.2); s,r=rpc_auth('pw'); ck('accepted after waiting',s==200,(s,r))
for i in range(5):
    if i: time.sleep(3.2)
    s,r=rpc_auth('bad') if i%2 else rpc('Shelly.GetInfoExt',auth=HTTPDigestAuth('admin','bad')); ck(f'wrong password {i+1}',s==401,(s,r))
time.sleep(3.2)
r=requests.post(f'{B}/rpc/Shelly.GetInfoExt',auth=good,timeout=20); ck('locked',r.status_code==429 and 280<int(r.headers['Retry-After'])<=300,(r.status_code,r.headers))
s,r=rpc_auth('pw'); ck('locked, RPC',s==429 and 280<json.loads(r)['wait']<=300,(s,r))
s,r=rpc('Shelly.GetInfo'); ck('works while locked',s==200,(s,r))
# Others can still log in. The rest of the test uses this address.
class Other(requests.adapters.HTTPAdapter):
    def init_poolmanager(self,*a,**k): super().init_poolmanager(*a,source_address=(os.environ.get('OTHER_IP','127.0.0.2'),0),**k)
other=requests.Session(); other.mount('http://',Other())
r=other.post(f'{B}/rpc/Shelly.GetInfoExt',auth=good,timeout=20); ck('other address is not locked',r.status_code==200,(r.status_code,r.text))
r=requests.post(f'{B}/update',files={'f':b'x'}); ck('update needs auth',r.status_code==401,r.status_code)
source('any host name with a password',401,'POST','/rpc/Shelly.GetInfoExt',Host='shelly.example.com')
source('other site with a password',403,'POST','/rpc/Shelly.GetInfoExt',Origin=EVIL)
r=other.post(f'{B}/rpc/Shelly.SetAuth',json={'user':'admin','realm':realm,'ha1':''},auth=good,timeout=20); print(r.status_code,r.text)
s,r=rpc('Shelly.GetInfoExt'); ck('auth off',s==200,(s,r))
r=requests.post(f'{B}/update',files={'f':('x.zip',b'not a zip'*300)}); print('bad update',r.status_code,r.text)
s,i=rpc('Shelly.GetInfo'); ck('alive',s==200)
print('ALL OK' if ok else 'FAILED')
sys.exit(0 if ok else 1)
