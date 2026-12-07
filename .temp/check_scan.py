"""Execute production Lua with independent engine-boundary inputs and parse real JSON."""
from pathlib import Path
import json
from lupa import LuaRuntime
ROOT=Path(__file__).resolve().parent.parent
SCRIPT=(ROOT/'scan.lua').read_text(encoding='utf-8').replace('-- @include check.lua',(ROOT/'check.lua').read_text(encoding='utf-8'))
FIXTURE=r'''
local function list(items)
 local a={Count=#items};for i=1,#items do a[i-1]=items[i]end;return a
end
local function iterator(items)
 local i=0;return{MoveNext=function(self)i=i+1;self.Current={Value=items[i]};return i<=#items end,Dispose=function()end}
end
local function typed(o,name,fields,props)
 function o:GetType()return{GetField=function(_,key)
  if not fields or not fields[key]then return nil end
  return{FieldType={FullName=fields[key]},GetValue=function()return o[key]end}
 end,GetProperty=function(_,key)
  if not props or not props[key]then return nil end
  return{PropertyType={FullName=props[key]},GetValue=function()return o[key]end}
 end,FullName=name}end;return o
end
local function lang(v)return{value=v}end
local function matrix(x)local a={};for i,v in ipairs(x)do a[i]=list(v)end;return list(a)end
local flash='\233\151\170\229\133\137'
A={{id=5,affixtype=3,type=1,name=lang(flash..' rate'),affixtxt=lang(flash..' increased')},
 {id=6,affixtype=3,type=2,name=lang(flash..' guaranteed'),affixtxt=lang(flash..' hatch')},
 {id=7,affixtype=4,type=1,name=lang('stellar'),affixtxt=lang('stellar')}}
C={{id=11,worldItemId=101,name=lang('candidate'),affixweight=matrix({{5,8},{6,1},{7,9}}),affixquantityweight=matrix({{0,80},{1,20}})},
 {id=12,worldItemId=102,name=lang('no roll'),affixweight=matrix({{5,8}}),affixquantityweight=matrix({{0,100}})},
 {id=13,worldItemId=103,name=lang('shared possible'),affixweight=matrix({{5,8}}),affixquantityweight=matrix({{1,100}})},
 {id=14,worldItemId=103,name=lang('shared none'),affixweight=matrix({{7,8}}),affixquantityweight=matrix({{1,100}})}}
S={[1]={id=1,resourceId=101,ObjectType=31,name=lang('candidate "quoted"\\name\nnew')},
 [2]={id=2,resourceId=102,ObjectType=31,name=lang('no roll')},[3]={id=3,resourceId=103,ObjectType=31,name=lang('ambiguous')},
 [4]={id=4,resourceId=101,ObjectType=33,name=lang('not an egg')}}
D={[201]={worldMapId=201,mapId=100,spawnerId=1,pos={x=12,y=30,z=-5}},
 [202]={worldMapId=202,mapId=100,spawnerId=2,pos={x=22,y=30,z=-5}},
 [203]={worldMapId=203,mapId=100,spawnerId=3,pos={x=32,y=30,z=-5}},
 [204]={worldMapId=204,mapId=100,spawnerId=1,pos={x=42,y=30,z=-5}},
 [205]={worldMapId=205,mapId=100,spawnerId=1,pos={x=52,y=30,z=-5}},
 [206]={worldMapId=206,mapId=100,spawnerId=4,pos={x=62,y=30,z=-5}}}
local yes=typed({active=true,complete=false},"ObjectServerData",{})
SD={[201]=yes,[202]=yes,[203]=yes,[204]={active=false,complete=true}}
B={{guid=301,configId=11,affixList=list({5})},{guid=302,configId=11,affixList=list({6})},
 {guid=303,configId=11,affixList=list({7})},{guid=304,configId=12,affixList=list({})}}
store={GetAllEgg=function()return{GetEnumerator=function()return iterator(B)end}end}
pm=typed({m_PetStore=store},'manager',{}, {m_PetStore='Lens.Gameplay.UI.PetStore'})
localMap=typed({m_CacheMapId=100},'local',{m_CacheMapId='System.Int32'})
map=typed({m_Local=localMap,IsScenePrepared=true},'map',{m_Local='Azur.Gameplay.World.Service.Map.LocalMap'})
function map:GetDynamicObjects()return list({201,202,203,204,205,206})end
function map:GetDynamicData(id)return D[id]end
function map:GetServerData(id)return SD[id]end
function map:GetObjectsIdByType(id,kind)assert(id==100 and kind==31)return list({})end
T={TDEggAffixTable={GetInstance=function()return{GetEnumerator=function()return iterator(A)end}end},
 TDPetEggTable={GetInstance=function()return{GetEnumerator=function()return iterator(C)end}end},
 TDWorldSpawnerTable={GetData=function(id)return S[id]end}}
CS={Azur={Gameplay={Table=T}},Lens={Gameplay={Modules={Azur={AzurWorld={service={map=map},petMgr=pm},EWorldObjectType={KiboEgg=31}}}}},
 System={Reflection={BindingFlags={}},Enum={Parse=function()return 52 end}}}
typeof=function(x)return x end
'''
def run(mutate='',operation='scan'):
    lua=LuaRuntime(unpack_returned_tuples=True);lua.execute(FIXTURE);lua.execute(mutate)
    return json.loads(lua.execute('local operation='+json.dumps(operation)+'\n'+SCRIPT))

m=run();assert m['schema']==1 and m['considered']==5 and m['excluded']==1 and m['inventory']==4,m
world={r['id']:r for r in m['rows']};assert len(world)==4 and 206 not in world
assert world[201]['evidence']=='pool' and world[201]['eggId']==11
assert world[202]['evidence']=='no_affix_pool'
assert world[203]['evidence']=='unknown' and world[203]['configs']==2
assert world[205]['evidence']=='unknown' and not world[205]['available']
assert world[201]['name']=='candidate "quoted"\\name\nnew'
assert [(x['id'],x['evidence']) for x in m['bag']]==[(301,'boost'),(302,'guaranteed')]
print('PASS actual scanner: pool vs affix, absent state, shared appearance, collected/non-egg exclusion, JSON escaping')
assert 'error' in run('map.IsScenePrepared=false')
assert 'error' in run('D[201].pos.x=0/0')
assert 'error' in run('localMap.m_CacheMapId=0')
assert 'error' in run('D[201].mapId=101')
assert 'error' in run('B[1].affixList[0]=999')
assert 'error' in run('A[1].name.value="different meaning"')
assert 'error' in run('map.m_Local:GetType().FieldType=nil; map.m_Local.GetType=function() return {GetField=function()return{FieldType={FullName="System.String"}}end}end')
assert run(operation='map')=={'schema':1,'map':100}
print('PASS incompatible metadata, scene/map changes, invalid positions/affixes and map-only check')
