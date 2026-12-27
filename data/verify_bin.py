import struct, hashlib
d = open(r'hg6/8Mb.bin','rb').read()
print("size", len(d), "md5", hashlib.md5(d).hexdigest(), "sha256", hashlib.sha256(d).hexdigest())

print("\nPARTITIONS @0x8000")
off = 0x8000
for i in range(16):
    e = d[off+i*32:off+(i+1)*32]
    if struct.unpack('<H', e[:2])[0] != 0x50AA: break
    _magic, typ, sub, addr, size = struct.unpack('<HBBII', e[:12])
    label = e[12:28].split(b'\0')[0].decode(errors='replace')
    print(f" {label:12} type={typ:#x} subtype={sub:#x} addr={addr:#x} size={size:#x} ({size})")
# 6 entries x 32B = 192; MD5 of those 192 bytes is stored at offset 192
print("pt md5 stored @+208", d[off+208:off+224].hex(), "calc(first 192B)", hashlib.md5(d[off:off+192]).hexdigest())

def app_info(name, off):
    print(f"\n{name} @ {off:#x} magic={d[off]:#x} segments={d[off+1]} flash_mode={d[off+2]} flash_size_field={d[off+3]:#x} entry={struct.unpack('<I', d[off+4:off+8])[0]:#x} wp={d[off+8]} chip={d[off+9]} min_rev={d[off+10]}")
    p = off + 24
    for s in range(d[off+1]):
        load, sz = struct.unpack('<II', d[p:p+8]); p += 8
        print(f"  seg{s} load={load:#x} size={sz:#x} ({sz}) fileoff={p-off:#x}")
        p += sz
    print(f"  end fileoff={p-off:#x} checksum_byte={d[p]:#x} sha256_appended={d[p+1:p+33].hex()}")
    # app descriptor: ESP_IMAGE_HEADER + segments, descriptor struct starts at file offset 0x100 typically in DROM segment file data
    # Search raw for 'arduino' / version strings in first 0x1000 of segment0 data
    seg0_off = off + 24 + 8
    chunk = d[seg0_off:seg0_off+0x2000]
    for needle in [b'arduino-lib-builder', b'esp-idf', b'Oct', b'2023']:
        idx = chunk.find(needle)
        if idx >= 0: print("   desc-needle", needle, hex(idx), chunk[max(0,idx-8):idx+64])
    return p

app_info("bootloader", 0x1000)
app_info("app0", 0x10000)
app_info("app1", 0x200000)

print("\nOTADATA @0xD000")
for s in range(2):
    o = 0xD000 + s*0x1000
    seq, state = struct.unpack('<II', d[o:o+8])
    crc = struct.unpack('<I', d[o+28:o+32])[0]
    print(f" sector{s}: seq={seq} state={state:#x} ({'VALID' if state == 0xffffffff else state}) label={d[o+8:o+28].hex()} crc={crc:#x}")

for name, off in [("app0", 0x10000), ("app1", 0x200000)]:
    print(f"\n{name} string probes (first 2MiB):")
    chunk = d[off:off+0x1F0000]
    for needle in [b'V1.0.9', b'V1.0.8', b'Nixie', b'HG6', b'Star Wars', b'active_hg6', b'Device Key']:
        hits = []
        start = 0
        while True:
            idx = chunk.find(needle, start)
            if idx < 0: break
            hits.append(idx); start = idx+1
            if len(hits) > 5: break
        print(f"  {needle}: {[hex(h) for h in hits]}")
    # nonzero extent
    last = max(i for i in range(len(chunk)-1, -1, -1) if chunk[i] != 0xFF)
    print(f"  last non-FF byte in slot: {hex(last)} (image ends well before slot end {hex(len(chunk))})")
