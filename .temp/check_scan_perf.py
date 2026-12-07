"""Count actual production metadata reads on the same engine-boundary fixture."""
from pathlib import Path
import contextlib
import hashlib
import io
import json
import runpy
import sys
import time
from lupa import LuaRuntime

root = Path(__file__).resolve().parent.parent
with contextlib.redirect_stdout(io.StringIO()):
    existing = runpy.run_path(str(root / '.temp/check_scan.py'))
script = (root / 'scan.lua').read_text(encoding='utf-8')
lua = LuaRuntime(unpack_returned_tuples=True)
lua.execute(existing['FIXTURE'])
lua.execute('''
reads={affix=0,egg=0}
for key,name in pairs({affix='TDEggAffixTable',egg='TDPetEggTable'})do
 local original=T[name].GetInstance
 T[name].GetInstance=function()reads[key]=reads[key]+1;return original()end
end
''')
chunk = lua.compile('local cache_epoch=123\nlocal operation="scan"\n' + script)
samples = []
for batch in range(-2, 7):
    start = time.perf_counter()
    for _ in range(25):
        output = json.loads(chunk())
        assert output['rows'][0]['evidence'] == 'pool'
        assert [(r['id'], r['evidence']) for r in output['bag']] == [(301, 'boost'), (302, 'guaranteed')]
    if batch >= 0:
        samples.append((time.perf_counter() - start) * 1000)
counts = dict(lua.globals().reads.items())
# Instance state must be fresh on a warm scan, even when static definitions are reused.
lua.execute('SD[201].complete=true;B[1].affixList[0]=7')
changed = json.loads(chunk())
assert 201 not in {r['id'] for r in changed['rows']}
assert [(r['id'], r['evidence']) for r in changed['bag']] == [(302, 'guaranteed')]
if '--verify' in sys.argv:
    assert counts == {'affix': 1, 'egg': 1}, counts
    # A new loaded generation must validate its table definitions again.
    lua.execute('A[1].name.value="changed meaning"')
    fresh = lua.compile('local cache_epoch=124\nlocal operation="scan"\n' + script)
    assert 'error' in json.loads(fresh())
result = {
    'source_sha256': hashlib.sha256(script.encode()).hexdigest(),
    'warmup_batches': 2,
    'measured_batches': 7,
    'scans_per_batch': 25,
    'total_scans': 225,
    'batch_ms': samples,
    'table_enumerations': counts,
    'world_state_and_inventory_remain_fresh': True,
}
print(json.dumps(result, indent=2))
