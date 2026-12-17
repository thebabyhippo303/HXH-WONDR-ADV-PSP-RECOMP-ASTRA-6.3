#!/usr/bin/env python3
"""Check this port's UMD identity and ISO9660 extents before a build."""
import argparse
from pathlib import Path
import struct

def check(path):
    length = path.stat().st_size
    with path.open("rb") as disk:
        def read(pos, size):
            if not (0 <= pos <= length - size):
                raise ValueError("Incomplete ISO. Extract the entire disc before building.")
            disk.seek(pos)
            return disk.read(size)
        pvd = read(16*2048, 2048)
        if pvd[:7] != b"\x01CD001\x01" or struct.unpack_from("<H",pvd,128)[0] != 2048:
            raise ValueError("Expected an uncompressed PSP ISO with 2048-byte sectors.")
        if struct.unpack_from("<I",pvd,80)[0]*2048 > length:
            raise ValueError("Truncated disc. Its volume descriptor exceeds the file length.")
        def extent(record):
            return struct.unpack_from("<I",record,2)[0]*2048, struct.unpack_from("<I",record,10)[0]
        def find(name):
            entry = pvd[156:190]
            for part in name.split("/"):
                off, n = extent(entry)
                if not entry[25]&2 or n > 16*1024*1024:
                    raise ValueError("Invalid ISO directory")
                directory = read(off,n)
                i=0
                while i < n:
                    size=directory[i]
                    if not size:
                        i=(i//2048+1)*2048
                        continue
                    if size < 34 or i+size > n:
                        raise ValueError("Invalid directory record")
                    entry=directory[i:i+size]
                    i+=size
                    if entry[33:33+entry[32]].split(b";")[0] == part.encode():
                        break
                else:
                    raise ValueError("Missing disc member "+name)
            off, n = extent(entry)
            if n == 0 or off+n > length:
                raise ValueError("Truncated disc member "+name)
            return off, n
        pos,n=find("UMD_DATA.BIN")
        serial=read(pos,min(n,32)).split(b"|")[0]
        if serial!=b"NPJH-50624":
            raise ValueError("This build requires the Japanese NPJH-50624 UMD.")
        exe=find("PSP_GAME/SYSDIR/EBOOT.BIN")
        data=find("PSP_GAME/USRDIR/PACKFILE.BIN")
        return length,exe[1],data[1]

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("iso",type=Path)
    try:
        print("NPJH-50624 · ISO %d bytes · EBOOT %d · PACKFILE %d" % check(ap.parse_args().iso))
    except (ValueError,OSError,struct.error) as e:
        ap.error(str(e))
