from pathlib import Path
import struct,capstone,json
b=Path('analysis/object-discovery/reference-libTool-arm64.so').read_bytes();md=capstone.Cs(capstone.CS_ARCH_ARM64,0)
targets={0xa1f580:'allocate',0xa1f5a0:'statics'};hits=[]
for pos in range(0,0x9c7230-100,4):
 w=struct.unpack_from('<I',b,pos)[0]
 if w&0x9f000000!=0x90000000:continue
 n=((w>>5)&0x7ffff)<<2|((w>>29)&3)
 if n&0x100000:n-=0x200000
 page=(pos&~4095)+(n<<12);reg=w&31
 if page!=0xa1f000:continue
 for d in range(4,100,4):
  ins=struct.unpack_from('<I',b,pos+d)[0]
  if ins&0xffc00000==0xf9400000 and (ins>>5)&31==reg:
   addr=page+((ins>>10)&4095)*8
   if addr in targets:
    start=max(0,pos-48);code=[f'{i.address:x}: {i.mnemonic} {i.op_str}' for i in md.disasm(b[start:pos+d+120],start)]
    hits.append({'name':targets[addr],'address':hex(pos),'code':code})
Path('analysis/object-discovery/reference-api-xrefs.json').write_text(json.dumps(hits,indent=2))
for h in hits[:12]:print(h['name'],h['address']);print('\n'.join(h['code']))
print('hits',len(hits))
