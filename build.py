"""Build the independent public C ABI plugin with the installed MinGW toolchain."""
from pathlib import Path
import argparse
import ctypes
import hashlib
import json
import re
import shutil
import subprocess
import pefile

ROOT=Path(__file__).resolve().parent

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--sdk',type=Path,default=ROOT.parent/'Cabbird-1.2.1/include')
    a=p.parse_args()
    if not (a.sdk/'cabbird/sdk/cabbird_sdk.h').is_file():
        a.sdk=ROOT/'sdk/include'
    assert (a.sdk/'cabbird/sdk/cabbird_sdk.h').is_file(), 'Provide --sdk with the public SDK include directory'
    gcc=shutil.which('gcc');assert gcc,'Installed MinGW gcc not found'
    script=(ROOT/'scan.lua').read_text(encoding='utf-8')
    assert script.count('-- @include check.lua')==1
    script=script.replace('-- @include check.lua',(ROOT/'check.lua').read_text(encoding='utf-8'))
    (ROOT/'scan_script.h').write_text('/* Generated from scan.lua. */\nstatic const char egg_scan_script[]=\n'+'\n'.join(json.dumps(s) for s in script.splitlines(keepends=True))+';\n',encoding='utf-8',newline='\n')
    inputs={str(x):hashlib.sha256(x.read_bytes()).hexdigest() for x in list(ROOT.glob('*'))+list((ROOT/'locales').glob('*.json')) if x.is_file()}
    out=ROOT/'out/ShinyEggFinder';out.mkdir(parents=True,exist_ok=True)
    subprocess.run([gcc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-shared','-nostartfiles','-Wl,--entry,0,--no-insert-timestamp,--image-base,0x1d0000000','-static-libgcc','-I',str(a.sdk),str(ROOT/'plugin.c'),'-o',str(out/'plugin.dll'),'-lkernel32','-lmsvcrt','-lm'],check=True)
    source=(ROOT/'plugin.c').read_text(encoding='utf-8')
    locale=json.loads((ROOT/'locales/zh-CN.json').read_text(encoding='utf-8'))
    assert locale['schemaVersion']==1 and locale['locale']=='zh-CN'
    messages=locale['messages']
    for key,value in messages.items():
        assert re.fullmatch(r'[a-z0-9_.-]+',key) and value and '。' not in value,key
        assert not re.search(r'(?<!\{)\{(?![0-7]\}|\{)|(?<![0-7{])\}(?!\})',value),key
    keyline=re.search(r'keys\[WORDS\]=\{(.*?)\};',source,re.S)[1]
    fallbackline=re.search(r'fallbacks\[WORDS\]=\{(.*?)\};',source,re.S)[1]
    keys=re.findall(r'"([^"]+)"',keyline);fallbacks=re.findall(r'"([^"]+)"',fallbackline)
    assert len(keys)==len(fallbacks)
    for key,english in zip(keys,fallbacks):
        assert key in messages,key
        assert set(re.findall(r'\{[0-7]\}',english))==set(re.findall(r'\{[0-7]\}',messages[key])),key
    assert set(re.findall(r'\{[0-7]\}',messages['result.summary']))=={'{0}','{1}','{2}'}
    assert not re.search(r'[\u4e00-\u9fff]',source+(ROOT/'check.h').read_text(encoding='utf-8'))
    manifest=json.loads((ROOT/'manifest.json').read_text(encoding='utf-8'))
    assert manifest['id']=='local.shiny-egg-finder' and manifest['version']=='0.2.3+local.clean-labels.1'
    with pefile.PE(str(out/'plugin.dll')) as pe:
        assert pe.FILE_HEADER.Machine==0x8664
        assert pe.OPTIONAL_HEADER.AddressOfEntryPoint==0
        assert pe.OPTIONAL_HEADER.DATA_DIRECTORY[9].VirtualAddress==0
        assert [s.name for s in pe.DIRECTORY_ENTRY_EXPORT.symbols]==[b'CabbirdPluginEntryV1']
        for imp in pe.DIRECTORY_ENTRY_IMPORT:
            name=imp.dll.decode();assert name.lower() in {'kernel32.dll','msvcrt.dll'} or name.lower().startswith('api-ms-win-crt-'),name
            dll=ctypes.WinDLL(name,winmode=0x800)
            for item in imp.imports:
                assert item.name;getattr(dll,item.name.decode())
    shutil.copyfile(ROOT/'manifest.json',out/'manifest.json')
    shutil.copytree(ROOT/'locales',out/'locales',dirs_exist_ok=True)
    for name,digest in inputs.items():assert hashlib.sha256(Path(name).read_bytes()).hexdigest()==digest,name
    result={'version':manifest['version'],'package':str(out),'dll_bytes':(out/'plugin.dll').stat().st_size,'dll_sha256':hashlib.sha256((out/'plugin.dll').read_bytes()).hexdigest(),'strict_compile':'passed','pe_imports':'passed','localization':'passed','inputs':inputs}
    (ROOT/'out/build-result.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
    print(json.dumps({k:v for k,v in result.items() if k!='inputs'},indent=2))

if __name__=='__main__':main()
