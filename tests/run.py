"""Build the plugin and run the focused native/Lua regression checks."""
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
    parser = argparse.ArgumentParser()
    parser.add_argument('--sdk', type=Path, default=ROOT.parent / 'Cabbird-1.2.1/include')
    parser.add_argument('--dll', type=Path, help='Also check the installed DLL public descriptor')
    args = parser.parse_args()
    if not (args.sdk / 'cabbird/sdk/cabbird_sdk.h').is_file():
        args.sdk = ROOT / 'sdk/include'
    assert (args.sdk / 'cabbird/sdk/cabbird_sdk.h').is_file()
    OUT.mkdir(exist_ok=True)
    commands = []
    report = OUT / 'reference-regressions.json'

    def run(command):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, capture_output=True, encoding='utf-8', errors='replace')
        row = dict(command=command, exit_code=result.returncode, stdout=result.stdout, stderr=result.stderr,
                   pass_groups=sum(line.startswith('PASS ') for line in result.stdout.splitlines()))
        commands.append(row)
        report.write_text(json.dumps({'commands': commands}, ensure_ascii=False, indent=2), encoding='utf-8')
        print(result.stdout, end='')
        if result.stderr:
            print(result.stderr, file=sys.stderr, end='')
        assert result.returncode == 0, command

    run([sys.executable, ROOT / 'build.py', '--sdk', args.sdk])
    paths = [p for p in ROOT.iterdir() if p.is_file()]
    paths += list((ROOT / 'locales').glob('*.json'))
    paths += list((ROOT / 'tests').glob('*'))
    paths += [p for p in (ROOT / '.temp').glob('check*') if p.suffix in ('.py', '.c')]
    sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
    source = {str(p): sha(p) for p in paths if p.is_file()}
    for name in ('check_scan.py', 'check_single.py', 'check_quality.py'):
        run([sys.executable, ROOT / '.temp' / name])
    run([sys.executable, ROOT / 'tests/test_reference.py'])
    run([sys.executable, ROOT / '.temp/check_scan_perf.py', '--verify'])
    gcc = shutil.which('gcc')
    assert gcc, 'Installed MinGW GCC required'
    native = {}
    for name in ('check_native', 'check_control', 'check_quality', 'check_perf', 'reference_native'):
        path = ROOT / ('tests' if name == 'reference_native' else '.temp') / (name + '.c')
        exe = OUT / (name + '-reference.exe')
        run([gcc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', args.sdk, path, '-o', exe, '-lm'])
        native[name] = exe
        if name == 'reference_native':
            for case in ('guid', 'player', 'cancel'):
                run([exe, case])
            run([exe, 'dll', 'out/ShinyEggFinder/plugin.dll'])
            if args.dll:
                run([exe, 'dll', args.dll.resolve()])
        else:
            run([exe] + (['--verify'] if name == 'check_perf' else []))
    assert all(sha(Path(path)) == expected for path, expected in source.items()), 'Source changed during verification'
    groups = sum(c['pass_groups'] for c in commands)
    # The archived live capture is optional and adds one local-only check.
    assert groups >= 26, groups
    result = dict(version=json.loads((ROOT / 'manifest.json').read_text())['version'],
                  functional_pass_groups=groups, performance_checks=2, source_sha256=source, commands=commands)
    report.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')
    print(f'ALL_CHECKS_PASSED functional_groups={groups} performance_checks=2')

if __name__ == '__main__':
    main()
