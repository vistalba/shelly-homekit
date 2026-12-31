#!/usr/bin/env python3
"""Test of the garage door opener with two contact sensors, in HomeKit.

Needs the simulated device (ShellyU) since it controls inputs via RPC.
Usage: test_garage_door.py http://address[:port]
"""
import asyncio, json, time, requests, sys, logging
from zeroconf.asyncio import AsyncZeroconf, AsyncServiceBrowser
import srp_fix  # noqa: F401
from aiohomekit import Controller
from aiohomekit.controller.ip.controller import IpController
B=sys.argv[1].rstrip('/')
def rpc(m,a=None):
    r=requests.post(f'{B}/rpc/{m}',json=a or {},timeout=5); assert r.ok,(m,r.status_code,r.text); return r.json()
ok=True
def ck(n,c,x=''):
    global ok; ok&=bool(c); print('PASS' if c else 'FAIL',n,'' if c else x)
gpio=lambda p,l=None: rpc('Shelly.Mock.GPIO',{'pin':p}|({} if l is None else {'level':l}))
def gdo(): return next(c for c in rpc('Shelly.GetInfoExt')['components'] if c['type']==rpc.t)
CUR,TGT,OBST='0000000E-0000-1000-8000-0026BB765291','00000032-0000-1000-8000-0026BB765291','00000024-0000-1000-8000-0026BB765291'
async def main():
    # Both contacts "normally open" i.e. active when closed (level True for in1; in2 is inverted).
    rpc('Shelly.SetConfig',{'id':-1,'type':-1,'config':{'sys_mode':2}}); await asyncio.sleep(2)
    i=rpc('Shelly.GetInfoExt'); print(json.dumps(i['components'])); g=i['components'][0]
    rpc.t=g['type']
    ck('GDO mode',i['sys_mode']==2 and 'cur_state_str' in g)
    rpc('Shelly.SetConfig',{'id':g['id'],'type':g['type'],'config':{'name':'Tor','move_time':3,'pulse_time_ms':300,'close_sensor_mode':0,'open_sensor_mode':0}}); await asyncio.sleep(2)
    OPEN_ACT,OPEN_IN=False,True     # in2 on_value 0
    gpio(12,True); gpio(3,OPEN_IN); await asyncio.sleep(4)   # closed contact active, open contact inactive
    ck('closed at start',gdo()['cur_state_str']=='closed',gdo())
    print(rpc('HAP.Setup',{'code':'111-22-333','id':'ABCD'}))
    await asyncio.sleep(1)
    az=AsyncZeroconf(); br=AsyncServiceBrowser(az.zeroconf,['_hap._tcp.local.','_hap._udp.local.','_http._tcp.local.'],handlers=[lambda **k:None])
    c=Controller(async_zeroconf_instance=az); await c.async_start()
    disc=None
    for _ in range(20):
        async for d in c.async_discover():
            if 'Shelly' in d.description.name: disc=d
        if disc: break
        await asyncio.sleep(.5)
    ck('mDNS discovery',disc is not None); print(disc.description)
    t=time.time(); fin=await disc.async_start_pairing('x')
    p=await fin('111-22-333'); ck('pair-setup',True); print('pair %.2fs'%(time.time()-t))
    acc=await p.list_accessories_and_characteristics()
    ids={}
    for a in acc:
        for s in a['services']:
            for ch in s['characteristics']:
                ids.setdefault(ch['type'].upper(),(a['aid'],ch['iid']))
    print('services',[s['type'][:8] for a in acc for s in a['services']])
    cur,tgt,ob=ids[CUR],ids[TGT],ids[OBST]
    ev=[]; p.dispatcher_connect(lambda d: ev.append((round(time.time()-t0,1),{k:v.get('value') for k,v in d.items()}))); t0=time.time()
    await p.subscribe([cur,tgt,ob])
    rd=lambda: p.get_characteristics([cur,tgt,ob])
    v=await rd(); ck('HAP closed',v[cur]['value']==1 and v[tgt]['value']==1,v)
    # open
    await p.put_characteristics([(*tgt,0)]); await asyncio.sleep(.1)
    ck('relay pulse on',gpio(34)['out']); await asyncio.sleep(.6); ck('relay pulse off',not gpio(34)['out'])
    gpio(12,False); await asyncio.sleep(.5); v=await rd(); ck('opening',v[cur]['value']==2 and v[tgt]['value']==0,v)
    gpio(3,OPEN_ACT); await asyncio.sleep(1.5); v=await rd(); ck('open via contact',v[cur]['value']==0,v)
    # close
    await p.put_characteristics([(*tgt,1)]); await asyncio.sleep(.5); gpio(3,OPEN_IN); await asyncio.sleep(.5); v=await rd(); ck('closing',v[cur]['value']==3,v)
    gpio(12,True); await asyncio.sleep(1.5); v=await rd(); ck('closed via contact',v[cur]['value']==1,v); g=gdo(); ck('inputs',(g['in_close'],g['in_open'])==(1,0),g)
    # manual opening
    gpio(12,False); await asyncio.sleep(1); v=await rd(); ck('manual opening detected',v[cur]['value']==2 and v[tgt]['value']==0,v)
    # obstruction: open contact never reached
    await asyncio.sleep(5); v=await rd(); print('no open contact ->',v,gdo())
    ck('stopped/obstruction',v[cur]['value']==4 and v[ob]['value'] in (1,True),v)
    gpio(12,True); await asyncio.sleep(1.5); v=await rd(); print('after closing by hand',v)
    print('events',ev); ck('events',len(ev)>=6)
    # openers with one input, that differ in what they do when triggered while closing
    st=lambda: gdo()['cur_state_str']
    async def tog(exp,name):
        rpc('Shelly.SetState',{'id':g['id'],'type':g['type'],'state':{'toggle':True}}); await asyncio.sleep(.5)
        v=await rd(); ck(name,st()==exp and v[ob]['value'] in (0,False),(st(),v))
    async def contacts(closed,opened,exp=None):
        gpio(12,closed); gpio(3,OPEN_ACT if opened else OPEN_IN); await asyncio.sleep(.5)
        if exp: ck('contacts: '+exp,st()==exp,gdo())
    async def conf(on,op=True):
        rpc('Shelly.SetConfig',{'id':g['id'],'type':g['type'],'config':{'move_time':10,'close_stop':on,'open_stop':op}}); await asyncio.sleep(.5)
    ck('defaults: stops while opening only',gdo()['open_stop'] is True and gdo()['close_stop'] is False,gdo())
    await conf(False); await contacts(False,True,'open')
    await tog('closing','close'); await contacts(False,False)
    await tog('opening','default: opens again'); await contacts(False,True,'open')
    await conf(True)
    await tog('closing','close'); await contacts(False,False)
    await tog('stopped','close_stop: stops'); await asyncio.sleep(1); ck('stays stopped',st()=='stopped')
    await tog('opening','then opens'); await contacts(False,True,'open')
    await tog('closing','close again'); await contacts(True,False,'closed')
    await tog('opening','open'); await contacts(False,False)
    await tog('stopped','stop while opening'); await tog('closing','then closes'); await contacts(True,False,'closed')
    await conf(False,False)
    await tog('opening','open'); await contacts(False,False)
    await tog('closing','open_stop off: closes again'); await tog('opening','close_stop off: opens again')
    await tog('closing','and closes'); await contacts(True,False,'closed')
    await conf(True)
    # the same with HomeKit
    await p.put_characteristics([(*tgt,0)]); await asyncio.sleep(.3); await contacts(False,True,'open')
    await p.put_characteristics([(*tgt,1)]); await asyncio.sleep(.3); await contacts(False,False,'closing')
    await p.put_characteristics([(*tgt,0)]); await asyncio.sleep(.5); v=await rd(); ck('HomeKit: stopped',v[cur]['value']==4 and v[tgt]['value']==0,v)
    await p.put_characteristics([(*tgt,1)]); await asyncio.sleep(.5); v=await rd(); ck('HomeKit: opening',v[cur]['value']==2 and v[tgt]['value']==0,v)
    await contacts(True,False)
    # pairing survives a restart
    rpc('Sys.Reboot'); await asyncio.sleep(6)
    v=await rd(); ck('reconnect after reboot',v[cur]['value'] in (0,1),v)
    i=rpc('Shelly.GetInfoExt'); ck('still paired + GDO',i['components'][0]['close_stop'] and i['components'][0]['open_stop'] and i['hap_paired'] and i['sys_mode']==2 and i['components'][0]['name']=='Tor',i)
    print({k:i[k] for k in i if k.startswith('hap')})
    await p.close(); await c.async_stop(); await br.async_cancel(); await az.async_close()
    print('ALL OK' if ok else 'FAILED')
asyncio.run(main())
sys.exit(0 if ok else 1)
