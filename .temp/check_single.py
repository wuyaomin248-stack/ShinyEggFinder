"""Run shipped single-egg Lua against independent world/inventory boundaries."""
from pathlib import Path
import contextlib,io,json,runpy
from lupa import LuaRuntime
ROOT=Path(__file__).resolve().parent.parent
with contextlib.redirect_stdout(io.StringIO()):
    old=runpy.run_path(str(ROOT/'.temp/check_scan.py'))
SCRIPT=old['SCRIPT']
EXTRA=r'''
local function arr(a)local r={Length=#a};for i,v in ipairs(a)do r[i-1]=v end;return r end
function typed(o,name,fields,props)
 local ft={};for k,typ in pairs(fields or{})do
  ft[#ft+1]={Name=k,FieldType={FullName=typ},GetValue=function(_,obj)return obj[k]end}
 end
 local cls={FullName=name,GetFields=function()return arr(ft)end,
  GetField=function(_,k)for _,v in ipairs(ft)do if v.Name==k then return v end end end,
  GetProperty=function(_,k)if props and props[k]then return{PropertyType={FullName=props[k]},GetValue=function(_,obj)return obj[k]end}end end}
 o.GetType=function()return cls end;return o
end
function list2(items)local t={Count=#items};for i,v in ipairs(items)do t[i-1]=v end;return t end
worldSync=typed({},'Azur.Gameplay.World.Service.Map.SyncData',{})
worldInstance=typed({},'WorldItemEntity',{})
U={}
for _,id in ipairs({201,202,203,205})do
 local unit=typed({WorldMapId=id,SpawnerId=D[id].spawnerId,id='unit-'..id,ObjectType=31,WorldInstance=worldInstance},'WorldUnit',{},
 {WorldMapId='System.Int32',WorldInstance='Azur.Gameplay.Units.World.IWorldInstance'})
 unit.GetCurrentPos=function()return D[id].pos end;U[id]=unit
end
local originalServer=map.GetServerData
function map:GetServerData(id)
 local s=originalServer(self,id)
 if not s then return nil end
 return typed({active=s.active,complete=s.complete,_syncData=worldSync},'ObjectServerData',{_syncData='Azur.Gameplay.World.Service.Map.SyncData'})
end
CS.Lens.Gameplay.Modules.Azur.AzurWorld.WorldMapMgr={GetWorldMapUnit=function(_,id)return U[id]end}
local function enumerator()
 local i=0;return{MoveNext=function(self)i=i+1;self.Current={Value=B[i]};return i<=#B end,Dispose=function()end}
end
store.GetAllEgg=function()return setmetatable({Count=#B,GetEnumerator=enumerator},{__index=function(_,k)for _,e in ipairs(B)do if e.guid==k then return e end end end})end
'''

def env(mutate=''):
    l=LuaRuntime(unpack_returned_tuples=True);l.execute(old['FIXTURE']);l.execute(EXTRA);l.execute(mutate);return l

def run(l,op='check',extra=''):
    prefix="local operation="+json.dumps(op)+"\nlocal cache_epoch=555\nlocal expected_map=100\nlocal candidate_ids={201,202,203,205}\nlocal check_x=12\nlocal check_y=30\nlocal check_z=-5\n"
    return json.loads(l.execute(prefix+extra+'\n'+SCRIPT))

l=env();r=run(l);assert r['state']=='watch' and r['world']==201 and r['before']==0,r
l=env('U[201]=nil');r=run(l);assert r['world']==202,r
l=env('D[201].pos.x=1000;U[202]=nil;U[203]=nil');assert run(l)['state']=='no_loaded'
print('PASS single selection: closest loaded active egg, 80m range, no species-pool confirmation')
for affix,expect in ((5,2),(6,3),(7,1)):
    l=env(f"worldSync=typed({{eggAffixs=list2({{{affix}}})}},'EggSync',{{eggAffixs='System.Collections.Generic.List`1[System.UInt32]'}})")
    r=run(l);assert r['before']==expect,r
l=env("worldSync=typed({eggAffixs=list2({})},'EggSync',{eggAffixs='System.Collections.Generic.List`1[System.UInt32]'})")
assert run(l)['before']==1
l=env("worldSync=typed({eggAffixs=list2({999})},'EggSync',{eggAffixs='System.Collections.Generic.List`1[System.UInt32]'})")
assert 'error'in run(l);assert run(l,'poll')['state']=='changed'
l=env("worldSync=typed({eggAffixs=list2({6})},'EggSync',{eggAffixs='System.Collections.Generic.List`1[System.UInt32]'});worldInstance=typed({affixList=list2({5})},'EggEntity',{affixList='System.Collections.Generic.List`1[System.UInt32]'});for _,u in pairs(U)do u.WorldInstance=worldInstance end")
assert run(l)['before']==0
print('PASS real-instance evidence contract: boost/guaranteed/no bonus, unknown ID rejected, conflicting sources unknown')
l=env();run(l);l.execute('SD[201].complete=true;B[#B+1]={guid=4000000001,configId=11,affixList=list2({6})}')
r=run(l,'poll');assert r['state']=='after' and r['after']==3 and r['guid']==4000000001,r
assert run(l,'poll')['state']=='changed'
l=env();run(l);l.execute('SD[201].complete=true;B[#B+1]={guid=305,configId=11,affixList=list2({7})}')
r=run(l,'poll');assert r['state']=='after'and r['after']==1,r
l=env();run(l);l.execute('B[#B+1]={guid=305,configId=11,affixList=list2({5})}')
assert run(l,'poll')['state']=='watch'  # Await the independently synchronized world completion
l=env();run(l);l.execute('SD[201].complete=true;B[#B+1]={guid=305,configId=12,affixList=list2({6})}')
assert run(l,'poll')['state']=='unrelated'
l=env();run(l);l.execute('B[#B+1]={guid=305,configId=11,affixList=list2({6})};B[#B+1]={guid=306,configId=11,affixList=list2({5})}')
assert run(l,'poll')['state']=='ambiguous'
l=env();run(l);l.execute('B[1]=B[2];table.remove(B,2)');assert run(l,'poll')['state']=='ambiguous'
print('PASS pickup comparison: unique new GUID, uint32 identity, actual affixes, mismatch/multiple/removal never assigned as source')
l=env();run(l);l.execute("U[201].id='replacement'");assert run(l,'poll')['state']=='changed'
l=env();run(l);l.execute('localMap.m_CacheMapId=101');assert run(l,'poll')['state']=='changed'
l=env();run(l);assert run(l,'cancel')['state']=='cancelled';assert run(l,'poll')['state']=='changed'
l=env();run(l)
for i in range(59):assert run(l,'poll')['state']=='watch'
assert run(l,'poll')['state']=='timeout';assert run(l,'poll')['state']=='changed'
print('PASS watch lifecycle: instance identity/map/cancel/60-poll limit and no retained world object')
