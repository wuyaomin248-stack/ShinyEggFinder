"""Run shipped Lua against the existing engine boundary and large world inputs."""
from pathlib import Path
import argparse
import json
import statistics
import time
from lupa import LuaRuntime

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = (ROOT / 'tests/fixture.lua').read_text(encoding='utf-8')
COLORS = '''
Q={[2]={id=2,colorCircle='#d9e1e8'},[3]={id=3,colorCircle='459bffff'},[4]={id=4,colorCircle='#b784ff'}}
T.TDRarityTable={GetData=function(id)return Q[id]end}
C[1].rare=2;C[2].rare=3;C[3].rare=3;C[4].rare=4
'''


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--source', type=Path, default=ROOT)
    args = p.parse_args()
    script = (args.source / 'scan.lua').read_text(encoding='utf-8')
    if '-- @include check.lua' in script:
        script = script.replace('-- @include check.lua', (args.source / 'check.lua').read_text(encoding='utf-8'))

    def env(mutate=''):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.execute(FIXTURE + COLORS + mutate)
        return lua

    def run(lua, operation='scan', epoch=555):
        return json.loads(lua.execute(f'local cache_epoch={epoch}\nlocal operation={json.dumps(operation)}\n' + script))

    def finish(lua):
        result = run(lua)
        for _ in range(100):
            if not result.get('scanning'):
                return result
            result = run(lua, 'step')
        raise AssertionError('scan did not finish within the world capacity')

    def locations():
        result = finish(env())
        assert result.get('schema') == 2, result
        world = {r['id']: r for r in result['rows']}
        assert set(world) == {201, 202, 203, 205}, world
        assert (result['considered'], result['excluded']) == (5, 1)
        assert world[201]['name'] == 'candidate "quoted"\\name\nnew'
        assert all(set(r) == {'id', 'map', 'name', 'x', 'y', 'z', 'color'} for r in world.values())
        assert not {'bag', 'inventory', 'unknown'} & result.keys()

    def no_research_dependencies():
        lua = env('''
T.TDEggAffixTable=nil;pm=nil;store=nil;CS.Lens.Gameplay.Modules.Azur.AzurWorld.petMgr=nil
C[1].affixweight=nil;C[1].affixquantityweight=nil
''')
        result = finish(lua)
        assert 'error' not in result, result
        assert {r['id'] for r in result['rows']} == {201, 202, 203, 205}
        assert lua.eval('rawget(_G,"__cabbird_shiny_egg_check")==nil')
        assert lua.eval('rawget(_G,"__cabbird_shiny_egg_definitions")==nil')

    def colors():
        rows = {r['id']: r for r in finish(env())['rows']}
        assert (rows[201]['color'], rows[202]['color'], rows[203]['color']) == (0xd9e1e8, 0x459bff, 0xbebebe)
        for mutation in ('C[1].rare=nil', 'Q[2].colorCircle="invalid"', 'T.TDPetEggTable=nil', 'T.TDRarityTable=nil'):
            result = finish(env(mutation))
            assert 'error' not in result, (mutation, result)
            assert next(r for r in result['rows'] if r['id'] == 201)['color'] == 0xbebebe
        # Quality display names and localized affix names are not compatibility requirements.
        assert next(r for r in finish(env('A[1].name.value="different language"'))['rows'] if r['id'] == 201)['color'] == 0xd9e1e8

    def born_position_and_fresh_state():
        lua = env('''
local s=SD[201];s.hasBornPositionSet=true;s.bornPosition={x=112,y=130,z=-105}
SD[201]=typed(s,'ObjectServerData',{hasBornPositionSet='System.Boolean',bornPosition='UnityEngine.Vector3'})
''')
        row = next(r for r in finish(lua)['rows'] if r['id'] == 201)
        assert (row['x'], row['y'], row['z']) == (112, 130, -105)
        lua.execute('SD[201].complete=true')
        assert 201 not in {r['id'] for r in finish(lua)['rows']}
        lua.execute('SD[201].complete=false;SD[201].bornPosition.x=0/0')
        assert 'error' in finish(lua)

    def invalid_and_map_boundaries():
        for mutation in ('map.IsScenePrepared=false', 'D[201].pos.x=0/0', 'localMap.m_CacheMapId=0', 'D[201].mapId=101',
                         'D[201].pos.z=10000001', 'map.GetDynamicObjects=function()return{Count=8193}end'):
            assert 'error' in finish(env(mutation)), mutation
        assert run(env(), 'map') == {'schema': 2, 'map': 100}
        lua = env('''localMap.GetType=function()return{GetField=function()return{FieldType={FullName='System.String'}}end}end''')
        assert 'error' in finish(lua)

    def bounded_large_scan():
        lua = env('''
local ids={201,202,203,204,205,206}
for i=1000,1999 do D[i]={worldMapId=i,mapId=100,spawnerId=4,pos={x=0,y=0,z=0}};ids[#ids+1]=i end
function map:GetDynamicObjects()local a={Count=#ids};for i,id in ipairs(ids)do a[i-1]=id end;return a end
reads=0;spawners=0
local get=map.GetDynamicData;function map:GetDynamicData(id)reads=reads+1;return get(self,id)end
local spawn=T.TDWorldSpawnerTable.GetData;T.TDWorldSpawnerTable.GetData=function(id)spawners=spawners+1;return spawn(id)end
''')
        result = run(lua)
        assert result.get('scanning') and result['done'] == 128 and result['total'] == 1006, result
        assert lua.globals().reads == 128
        steps = 1
        while result.get('scanning'):
            before = lua.globals().reads
            result = run(lua, 'step')
            assert 0 < lua.globals().reads - before <= 128
            steps += 1
        assert steps == 8 and lua.globals().reads == 1006 and lua.globals().spawners == 4
        assert {r['id'] for r in result['rows']} == {201, 202, 203, 205}
        # Large static lists exceed the former 4096 bound; batching remains capped.
        lua = env('''
static_ids={};for i=10000,14999 do static_ids[#static_ids+1]=i;S[5]={id=5,resourceId=101,ObjectType=33,name=lang('not an egg')} end
T.TDWorldmapTable={GetData=function(id,mapid)return{id=id,cityId=mapid,spawnerId=5,Position={x=1,y=2,z=3}}end}
function map:GetObjectsIdByType(mapid,kind)assert(mapid==100 and kind==31);return list(static_ids)end
''')
        result=run(lua)
        assert result.get('scanning') and result['done']==128 and result['total']==5006,result
        steps=1
        while result.get('scanning'):
            previous=result['done'];result=run(lua,'step');steps+=1
            assert 'error' not in result,result
            if result.get('scanning'):assert 0<result['done']-previous<=128
        assert steps==40 and {r['id'] for r in result['rows']}=={201,202,203,205},result
        assert 'error' in run(env('map.GetObjectsIdByType=function()return{Count=8193}end'))
        # A new scan starts cleanly; map loss discards the incomplete result.
        assert run(lua)['scanning']
        lua.execute('map.IsScenePrepared=false')
        assert 'error' in run(lua, 'step')
        assert lua.eval('rawget(_G,"__cabbird_egg_markers").pending==nil')

    def cached_requests():
        lua = env('''
counts={eggs=0,inventory=0,affixes=0}
for key,name in pairs({eggs='TDPetEggTable',affixes='TDEggAffixTable'})do
 local fn=T[name].GetInstance;T[name].GetInstance=function()counts[key]=counts[key]+1;return fn()end
end
local fn=store.GetAllEgg;store.GetAllEgg=function()counts.inventory=counts.inventory+1;return fn()end
''')
        finish(lua)
        times = {}
        for op in ('scan', 'map'):
            # This is the same short call emitted by inspect after installation.
            request = "local c=rawget(_G,'__cabbird_egg_markers');if type(c)=='table' and c.epoch==555 and type(c.scan)=='function' then return c.scan('%s') end return 'cache-miss'" % op
            samples = []
            for _ in range(7):
                begin = time.perf_counter()
                for _ in range(100):
                    result = json.loads(lua.execute(request))
                    assert result.get('schema') == 2, result
                samples.append((time.perf_counter() - begin) * 1000 / 100)
            times[op] = dict(median_ms_per_call=statistics.median(samples), input_bytes_per_call=len(request.encode()), samples_ms_per_call=samples)
        assert dict(lua.globals().counts.items()) == {'eggs': 1, 'inventory': 0, 'affixes': 0}
        lua.execute('rawset(_G,"__cabbird_egg_markers",nil)')
        assert run(lua)['schema'] == 2
        assert lua.globals().counts.eggs == 2
        out = ROOT / 'out/lean';out.mkdir(exist_ok=True)
        (out / 'scanner-performance.json').write_text(json.dumps({'timings': times, 'metadata_reads_before_reset': {'eggs': 1, 'inventory': 0, 'affixes': 0}, 'scope': 'Lua engine-boundary fixture; not game FPS'}, indent=2), encoding='utf-8')

    for case in (no_research_dependencies, locations, colors, born_position_and_fresh_state,
                 invalid_and_map_boundaries, bounded_large_scan, cached_requests):
        case()
        print('PASS production Lua:', case.__name__)


if __name__ == '__main__':
    main()
