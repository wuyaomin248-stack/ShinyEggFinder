"""Check quality data independently from affix evidence using the shipped Lua."""
from pathlib import Path
import contextlib
import io
import json
import runpy
from lupa import LuaRuntime

ROOT = Path(__file__).resolve().parent.parent
with contextlib.redirect_stdout(io.StringIO()):
    old = runpy.run_path(str(ROOT / '.temp/check_scan.py'))
EXTRA = '''
Q={[2]={id=2,name={value='Blue'},rarityName={value='Common'},colorAst='blue007',colorCircle='#d9e1e8'},
   [3]={id=3,name={value='Purple'},rarityName={value='Rare'},colorAst='purple007',colorCircle='459bffff'},
   [4]={id=4,name={value='Gold'},rarityName={value='Epic'},colorAst='gold007',colorCircle='#b784ff'}}
T.TDRarityTable={GetData=function(id)return Q[id]end}
C[1].rare=2;C[2].rare=3;C[3].rare=3;C[4].rare=4
'''

def run(mutate=''):
    lua = LuaRuntime(unpack_returned_tuples=True)
    lua.execute(old['FIXTURE'] + EXTRA + mutate)
    return json.loads(lua.execute('local operation="scan"\n' + old['SCRIPT']))

m = run()
world = {r['id']: r for r in m['rows']}
assert (world[201]['quality'], world[201]['qualityName'], world[201]['qualityColor']) == (2, 'Common', 0xd9e1e8)
assert (world[202]['quality'], world[202]['qualityName'], world[202]['qualityColor']) == (3, 'Rare', 0x459bff)
assert world[203]['quality'] == 0 and world[203]['qualityName'] == ''
assert world[201]['evidence'] == 'pool' and world[202]['evidence'] == 'no_affix_pool'
assert [(r['quality'], r['evidence']) for r in m['bag']] == [(2, 'boost'), (2, 'guaranteed')]
for mutation in ('C[1].rare=nil', 'C[1].rare=99', 'Q[2].id=3', 'Q[2].colorCircle="not a color"', 'Q[2].rarityName.value="";Q[2].name.value=""'):
    r = {x['id']: x for x in run(mutation)['rows']}[201]
    assert r['quality'] == 0 and r['qualityName'] == '' and r['evidence'] == 'pool', mutation
m = run('C[4].rare=3')
assert {r['id']: r for r in m['rows']}[203]['quality'] == 3
print('PASS quality data: real rare/table label/RGB, mixed or missing data unknown, world/bag payload and affix independence')
