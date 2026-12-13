#!/usr/bin/env python3
"""Rebuilds a valid .ipa from a truncated one.

An upload that was cut off inside the zip's central directory (at the very end of the file) leaves
every file's data intact but makes `unzip` fail with "cannot find zipfile directory". This walks the
local file headers from the start, verifies each CRC and writes a complete archive.

    python3 tools/recover_ipa.py broken.ipa fixed.ipa

The central directory (which stored the unix permissions) is gone, so the executable bit is set on
the main binary, app extension binaries and framework binaries (the file named like its bundle).
"""
import os, plistlib, struct, sys, zipfile, zlib


def walk(path):
    size = os.path.getsize(path)
    with open(path, 'rb') as f:
        pos = 0
        while pos + 30 <= size:
            f.seek(pos)
            h = f.read(30)
            if h[:4] != b'PK\x03\x04':
                return
            ver, flags, method, mtime, mdate, crc, csize, usize, nlen, elen = struct.unpack('<HHHHHIIIHH', h[4:30])
            name = f.read(nlen).decode('utf-8', 'replace')
            f.seek(elen, 1)
            start = f.tell()
            if flags & 0x08 and csize == 0 and not name.endswith('/'):
                sys.exit('entry %s uses a data descriptor; cannot be walked without the central directory' % name)
            if start + csize > size:
                print('stopped: %s is cut off (%d of %d bytes)' % (name, size - start, csize), file=sys.stderr)
                return
            raw = f.read(csize)
            data = raw if method == 0 else zlib.decompress(raw, -15)
            if name.endswith('/'):
                data = b''
            elif zlib.crc32(data) & 0xffffffff != crc:
                sys.exit('CRC mismatch in %s' % name)
            yield name, data, mtime, mdate
            pos = start + csize


def is_executable(name, main_exec):
    parts = name.split('/')
    if len(parts) >= 3 and parts[0] == 'Payload' and name == 'Payload/%s/%s' % (parts[1], main_exec):
        return True
    for i, p in enumerate(parts[:-1]):
        if p.endswith(('.framework', '.appex', '.app')) and i == len(parts) - 2:
            return parts[-1] == p.rsplit('.', 1)[0] or (p.endswith('.appex') and not os.path.splitext(parts[-1])[1] and '.' not in parts[-1])
    return False


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    entries = list(walk(src))
    if not entries:
        sys.exit('no readable entries')
    main_exec = None
    for name, data, _, _ in entries:
        if name.count('/') == 2 and name.endswith('.app/Info.plist'):
            main_exec = plistlib.loads(data).get('CFBundleExecutable')
    with zipfile.ZipFile(dst, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for name, data, mtime, mdate in entries:
            zi = zipfile.ZipInfo(name)
            zi.date_time = ((mdate >> 9) + 1980, (mdate >> 5) & 15 or 1, mdate & 31 or 1,
                            mtime >> 11, (mtime >> 5) & 63, (mtime & 31) * 2)
            if name.endswith('/'):
                zi.external_attr = (0o40755 << 16) | 0x10
            else:
                zi.external_attr = (0o100755 if is_executable(name, main_exec) else 0o100644) << 16
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, data)
    print('wrote %s: %d entries' % (dst, len(entries)))


if __name__ == '__main__':
    main()
