#!/usr/bin/env python3
"""Offline signed differential APP package. Never reads or writes a device."""
import argparse, hashlib, os, struct, subprocess, tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--base',required=True,type=Path)
p.add_argument('--target',required=True,type=Path)
p.add_argument('--key',required=True,type=Path,help='Operator-owned RSA-2048 signing key; must match device trust anchor')
p.add_argument('--sequence',required=True,type=int)
p.add_argument('--output',required=True,type=Path)
a=p.parse_args()
old=a.base.read_bytes(); new=a.target.read_bytes()
if len(old)!=5242880 or len(new)!=5242880: p.error('Both APP images must be exactly 5 MiB')
if not 0<a.sequence<=0xffffffff: p.error('Sequence must be a positive uint32')
records=b''.join(struct.pack('<I',i)+new[i*4096:(i+1)*4096] for i in range(1280) if old[i*4096:(i+1)*4096]!=new[i*4096:(i+1)*4096])
if not records: p.error('Identical APP images')
sha=lambda b:hashlib.sha256(b).digest()
header=b'ALXDLT1\0'+b'LSC3206233-APP'.ljust(16,b'\0')+struct.pack('<IIII',4096,len(records)//4100,a.sequence,len(old))+sha(old)+sha(new)+sha(records)
sig=subprocess.check_output(['openssl','dgst','-sha256','-sign',str(a.key)],input=header)
if len(sig)!=256: p.error('Expected RSA-2048 signature')
with tempfile.TemporaryDirectory() as td:
 d=Path(td); (d/'header').write_bytes(header);(d/'sig').write_bytes(sig)
 subprocess.run(['openssl','pkey','-in',str(a.key),'-pubout','-out',str(d/'pub')],check=True)
 subprocess.run(['openssl','dgst','-sha256','-verify',str(d/'pub'),'-signature',str(d/'sig'),str(d/'header')],check=True)
replay=bytearray(old)
for off in range(0,len(records),4100):
 i=struct.unpack_from('<I',records,off)[0];replay[i*4096:(i+1)*4096]=records[off+4:off+4100]
if replay!=new: raise RuntimeError('Replay mismatch')
fd=os.open(a.output,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600)
with os.fdopen(fd,'wb') as f:f.write(header+sig+records)
print('Signed and replay-verified:',sha(header+sig+records).hex())
