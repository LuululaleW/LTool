from pathlib import Path
import struct,json,capstone
b=Path('analysis/object-discovery/reference-libTool-arm64.so').read_bytes()
targets={'allocate':0x77390,'statics':0x7f89f,'findObjects':0x7c3ed}
md=capstone.Cs(capstone.CS_ARCH_ARM64,capstone.CS_MODE_ARM)
hits=[]
for pos in range(0,0x9c7230-40,4):
 ins=struct.unpack_from('<I',b,pos)[0]
 if ins&0x9f000000!=0x90000000:continue
 imm=((ins>>5)&0x7ffff)<<2|((ins>>29)&3)
 if imm&0x100000:imm-=0x200000
 page=(pos&~4095)+(imm<<12);reg=ins&31
 for label,target in targets.items():
  if page!=target&~4095:continue
  for delta in range(4,40,4):
   nxt=struct.unpack_from('<I',b,pos+delta)[0]
   if nxt&0xffc00000==0x91000000 and (nxt>>5)&31==reg and ((nxt>>10)&4095)==target&4095:
    start=max(0,pos-24);code=[f'{i.address:x}: {i.mnemonic} {i.op_str}' for i in md.disasm(b[start:pos+delta+72],start)]
    hits.append({'target':label,'address':hex(pos),'code':code})
Path('analysis/object-discovery/reference-string-xrefs.json').write_text(json.dumps(hits,indent=2))
for h in hits[:12]:print(h['target'],h['address']);print('\n'.join(h['code']))
print('total',len(hits))
