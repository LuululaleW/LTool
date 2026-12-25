"""Render the native presentation helpers offline; no emulator or network access."""
from pathlib import Path
import json
import os
import shutil
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get('LIBTOOL_UI_BUILD', str(ROOT / 'build/ui-preview')))
SOURCES = ['tools/preview_workspace_ui.cpp', 'app/src/main/jni/Tool/WorkspaceUI.cpp'] + [
    'app/src/main/jni/imgui/' + name + '.cpp'
    for name in ('imgui', 'imgui_draw', 'imgui_widgets', 'imgui_tables')]
CASES = [(1280,720,16,0,'wide'), (480,800,18,0,'compact'),
         (1280,720,16,1,'chat'), (480,800,18,1,'chat-compact'),
         (1920,1080,40,0,'native-scale'), (2560,1440,40,1,'chat-native-scale')]

def run(args, timeout=180):
    result = subprocess.run(args,cwd=ROOT,capture_output=True,text=True,timeout=timeout)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout.strip()

def png(source):
    magic, dimensions, maximum, pixels = source.read_bytes().split(b'\n',3)
    assert magic == b'P6' and maximum == b'255'
    width, height = map(int, dimensions.split())
    assert len(pixels) == width*height*3
    def chunk(kind, data):
        return struct.pack('!I',len(data))+kind+data+struct.pack('!I',zlib.crc32(kind+data))
    rows=b''.join(b'\0'+pixels[y*width*3:(y+1)*width*3] for y in range(height))
    source.with_suffix('.png').write_bytes(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR',struct.pack('!IIBBBBB',width,height,8,2,0,0,0)) +
        chunk(b'IDAT',zlib.compress(rows)) + chunk(b'IEND',b''))

def main():
    BUILD.mkdir(parents=True,exist_ok=True)
    if os.name == 'nt':
        wsl = str(Path(os.environ['WINDIR'])/'System32/wsl.exe')
        # The source path is passed as an argv value, not interpolated into a shell.
        working=run([wsl,'-d','Ubuntu','--','wslpath','-a',ROOT.as_posix()])
        prefix=[wsl,'-d','Ubuntu','--cd',working,'--']
    else:
        prefix=[]
    compile_command=['g++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-nontrivial-memcall',
                     '-Wno-uninitialized-const-pointer','-Iapp/src/main/jni',
                     *SOURCES,'-o',str(BUILD/'renderer')]
    run(prefix+compile_command)
    results=[]
    for width,height,font,chat,name in CASES:
        path=BUILD/(name+'.ppm')
        result=run(prefix+[str(BUILD/'renderer'),str(width),str(height),str(font),str(chat),str(path)])
        png(path)
        results.append({'name':name,'width':width,'height':height,'font':font,'result':result})
        print(result)
    (BUILD/'results.json').write_text(json.dumps(results,indent=2)+'\n')
    print('Offline presentation fixtures only; MuMu runtime testing left to user.')

if __name__ == '__main__':
    main()
