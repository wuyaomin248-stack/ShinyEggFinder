"""Execute shipped Lua against reference-shaped field/property and sync boundaries."""
from pathlib import Path
import argparse
import ast
import json
import sys
from lupa import LuaRuntime

ROOT = Path(__file__).resolve().parents[1]

def literal(path, name):
    # Reuse the existing engine fixture without executing its regression assertions.
    for node in ast.parse(path.read_text(encoding='utf-8')).body:
        if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id == name for t in node.targets):
            return ast.literal_eval(node.value)
    raise AssertionError(name)

FIXTURE = literal(ROOT / '.temp/check_scan.py', 'FIXTURE')
EXTRA = literal(ROOT / '.temp/check_single.py', 'EXTRA')

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', type=Path, default=ROOT)
    args = parser.parse_args()
    script = (args.source / 'scan.lua').read_text(encoding='utf-8').replace('-- @include check.lua', (args.source / 'check.lua').read_text(encoding='utf-8'))

    def env(mutate='', single=True):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.execute(FIXTURE + (EXTRA if single else '') + mutate)
        return lua

    def run(lua, op='check', prefix=''):
        header = f'local operation={json.dumps(op)}\nlocal cache_epoch=555\nlocal expected_map=100\nlocal candidate_ids={{201,202,203,205}}\nlocal check_x=12\nlocal check_y=30\nlocal check_z=-5\n'
        return json.loads(lua.execute(header + prefix + '\n' + script))

    def properties():
        lua = env("worldSync=typed({eggAffixs={Length=1,[0]=6}},'PropertyEgg',{}, {eggAffixs='System.UInt32[]'})")
        assert run(lua)['before'] == 3, 'UInt32[] property affixes were not decoded'
        lua = env("worldSync=typed({eggAffixs={Length=1,[0]=6}},'PropertyEgg',{}, {eggAffixs='System.UInt32[]'});worldInstance=typed({affixList=list2({5})},'FieldEgg',{affixList='System.Collections.Generic.List`1[System.UInt32]'});for _,u in pairs(U)do u.WorldInstance=worldInstance end")
        assert run(lua)['before'] == 0, 'Conflicting property/field evidence was confirmed'

    def pickup_order():
        lua = env(); assert run(lua)['state'] == 'watch'
        lua.execute('B[#B+1]={guid=4000000001,configId=11,affixList=list2({6})}')
        pending = run(lua, 'poll')
        assert pending['state'] == 'watch' and pending['guid'] == 0, pending
        lua.execute('SD[201].complete=true')
        after = run(lua, 'poll')
        assert (after['state'], after['guid'], after['after']) == ('after', 4000000001, 3), after
        lua = env(); run(lua); lua.execute('SD[201].complete=true')
        assert run(lua, 'poll')['state'] == 'watch'
        lua.execute('B[#B+1]={guid=305,configId=11,affixList=list2({5})}')
        assert run(lua, 'poll')['state'] == 'after'

    def cancel_without_world():
        lua = env(); run(lua)
        lua.execute('CS=nil')
        cancelled = run(lua, 'cancel')
        assert cancelled['state'] == 'cancelled' and cancelled['map'] == 0, cancelled
        assert lua.eval('rawget(_G,"__cabbird_shiny_egg_check")==nil')

    def born_position():
        lua = env('''
local s=SD[201]
s.hasBornPositionSet=true;s.bornPosition={x=112,y=130,z=-105}
SD[201]=typed(s,'ObjectServerData',{hasBornPositionSet='System.Boolean',bornPosition='UnityEngine.Vector3'})
''', single=False)
        result = run(lua, 'scan')
        row = next(r for r in result['rows'] if r['id'] == 201)
        assert (row['x'], row['y'], row['z']) == (112, 130, -105), row
        lua.execute('SD[201].bornPosition.x=0/0')
        assert 'error' in run(lua, 'scan'), 'Invalid authoritative position fell back silently'

    def baseline_mutation():
        lua = env(); run(lua)
        lua.execute('B[1].configId=12;SD[201].complete=true;B[#B+1]={guid=305,configId=11,affixList=list2({6})}')
        assert run(lua, 'poll')['state'] == 'ambiguous', 'Changed baseline inventory was accepted'

    def instance_generation():
        lua = env("worldInstance=typed({objIndex=77,version=1},'PooledEgg',{}, {objIndex='System.UInt32',version='System.Int32'});for _,u in pairs(U)do u.WorldInstance=worldInstance end")
        run(lua); lua.execute('worldInstance.version=2')
        assert run(lua, 'poll')['state'] == 'changed', 'Pooled instance generation was not checked'

    def pool_integrity():
        lua = env('C[1].affixweight[0][0]=999', single=False)
        assert 'error' in run(lua, 'scan'), 'Unknown positive-weight affix was treated as a valid pool'
        lua = env('C[1].affixquantityweight[1][1]=-1', single=False)
        assert 'error' in run(lua, 'scan'), 'Negative pool weight was accepted'

    cases = [properties, pickup_order, cancel_without_world, born_position, baseline_mutation, instance_generation, pool_integrity]
    failures = []
    for case in cases:
        try:
            case()
            print('PASS reference Lua:', case.__name__)
        except Exception as error:
            failures.append(case.__name__)
            print('FAIL reference Lua:', case.__name__, str(error), file=sys.stderr)
    assert not failures, failures

if __name__ == '__main__':
    main()
