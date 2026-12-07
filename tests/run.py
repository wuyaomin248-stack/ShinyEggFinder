"""Build the location-only plugin and run its production Lua/C ABI checks."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out'


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--sdk', type=Path, default=ROOT.parent / 'Cabbird-1.2.1/include')
    p.add_argument('--dll', type=Path, help='Also exercise the installed DLL lifecycle')
    args = p.parse_args()
    if not (args.sdk / 'cabbird/sdk/cabbird_sdk.h').is_file():
        args.sdk = ROOT / 'sdk/include'
    assert (args.sdk / 'cabbird/sdk/cabbird_sdk.h').is_file()
    OUT.mkdir(exist_ok=True)
    commands = []
    report = OUT / 'lean-regressions.json'

    def run(command):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, capture_output=True, encoding='utf-8', errors='replace')
        commands.append(dict(command=command, exit_code=result.returncode, stdout=result.stdout, stderr=result.stderr,
                             pass_groups=sum(line.startswith('PASS ') for line in result.stdout.splitlines())))
        report.write_text(json.dumps({'commands': commands}, ensure_ascii=False, indent=2), encoding='utf-8')
        print(result.stdout, end='')
        if result.stderr:
            print(result.stderr, file=sys.stderr, end='')
        assert result.returncode == 0, command

    run([sys.executable, ROOT / 'build.py', '--sdk', args.sdk])
    paths = [p for p in ROOT.iterdir() if p.is_file()] + list((ROOT / 'locales').glob('*.json'))
    paths += [p for p in (ROOT / 'tests').iterdir() if p.is_file()]
    sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
    inputs = {str(p): sha(p) for p in paths}
    run([sys.executable, ROOT / 'tests/test_reference.py'])
    gcc = shutil.which('gcc');assert gcc, 'Installed MinGW GCC required'
    exe = OUT / 'lean-native.exe'
    run([gcc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', args.sdk, ROOT / 'tests/reference_native.c', '-o', exe, '-lm'])
    run([exe])
    run([exe, OUT / 'ShinyEggFinder/plugin.dll'])
    if args.dll:
        run([exe, args.dll.resolve()])
    assert all(sha(Path(path)) == expected for path, expected in inputs.items()), 'Source changed during verification'
    result = dict(version=json.loads((ROOT / 'manifest.json').read_text())['version'],
                  functional_pass_groups=sum(c['pass_groups'] for c in commands), source_sha256=inputs, commands=commands)
    report.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')
    print('ALL_CHECKS_PASSED functional_groups=' + str(result['functional_pass_groups']))


if __name__ == '__main__':
    main()
