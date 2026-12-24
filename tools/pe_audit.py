"""Read PE32/PE32+ import tables without loading or executing the binary."""
import argparse
import json
import struct
from pathlib import Path


def inspect(path):
    data = Path(path).read_bytes()
    def u16(i): return struct.unpack_from("<H", data, i)[0]
    def u32(i): return struct.unpack_from("<I", data, i)[0]
    def u64(i): return struct.unpack_from("<Q", data, i)[0]
    pe = u32(0x3c)
    if data[:2] != b"MZ" or data[pe:pe+4] != b"PE\0\0":
        raise ValueError(f"Not a PE: {path}")
    opt = pe + 24
    wide = u16(opt) == 0x20b
    hdr = opt + u16(pe+20)
    sections = [(u32(i+12), u32(i+16), u32(i+20)) for i in range(hdr, hdr + 40*u16(pe+6), 40)]
    def offset(rva):
        for start, length, physical in sections:
            if start <= rva < start + length:
                return physical + rva - start
        raise ValueError(f"Unmapped RVA {rva:#x}: {path}")
    def cstring(pos):
        end = data.index(b"\0", pos)
        return data[pos:end].decode("ascii")
    imports = {}; normal = {}; delayed = {}
    for directory, step, name_offset, thunk_offset in [(1,20,12,0),(13,32,4,16)]:
        rva = u32(opt + (112 if wide else 96) + 8*directory)
        if not rva:
            continue
        d = offset(rva)
        while any(data[d:d+step]):
            def to_rva(x):
                if directory==13 and not (u32(d)&1):
                    return x - (u64(opt+24) if wide else u32(opt+28))
                return x
            name = cstring(offset(to_rva(u32(d+name_offset)))).lower()
            thunk = to_rva(u32(d+thunk_offset) or u32(d+16))
            pos = offset(thunk)
            symbols=[]
            while (value := (u64(pos) if wide else u32(pos))):
                if value & (1<<(63 if wide else 31)):
                    symbols.append("#"+str(value&0xffff))
                else:
                    symbols.append(cstring(offset(to_rva(value))+2))
                pos += 8 if wide else 4
            imports.setdefault(name,[]).extend(symbols)
            (delayed if directory==13 else normal).setdefault(name,[]).extend(symbols)
            d+=step
    # Export forwarders can hide dependencies behind app-local API-set stubs.
    # Use both names and ordinals so a consumer can follow the imports it uses.
    forwarders={}
    ds=opt+(112 if wide else 96); exp=u32(ds);size=u32(ds+4)
    if exp and size:
        e=offset(exp);base=u32(e+16);count=u32(e+20);names=u32(e+24)
        if count>100000 or names>100000:raise ValueError("Invalid PE export counts")
        tab=offset(u32(e+28)) if count else 0
        nt=offset(u32(e+32)) if names else 0;ot=offset(u32(e+36)) if names else 0
        for i in range(count):
            value=u32(tab+4*i)
            if exp<=value<exp+size:forwarders["#"+str(base+i)]=cstring(offset(value))
        for i in range(names):
            ordinal="#"+str(base+u16(ot+2*i))
            if ordinal in forwarders:forwarders[cstring(offset(u32(nt+4*i)))]=forwarders[ordinal]
    return {"machine":hex(u16(pe+4)), "subsystem_version":f"{u16(opt+48)}.{u16(opt+50)}", "imports":imports,"normal_imports":normal,"delay_imports":delayed,"forwarders":forwarders}


if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path);p.add_argument("--output",type=Path,required=True)
    a=p.parse_args();report={}
    for path in sorted(a.directory.rglob("*")):
        if path.suffix.lower() in {".dll",".exe"} and path.is_file():
            report[str(path.relative_to(a.directory))]=inspect(path)
    a.output.write_text(json.dumps(report,indent=2,ensure_ascii=False),encoding="utf-8")
