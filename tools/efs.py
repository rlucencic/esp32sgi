#!/usr/bin/env python3
"""Files on an IRIX disk image's EFS (the root partition by default).

    tools/efs.py <image> ls [path]          the directory's entries
    tools/efs.py <image> cat <path> [out]   a file's bytes (to stdout or out)
    tools/efs.py <image> find <name>        paths whose last part contains name

  --part N   another partition than the volume header's root one

Formats as irix_kernel.c reads them: SGI's volume header (NetBSD's
sys/bootblock.h), EFS (NetBSD's fs/efs: the superblock in basic block 1,
cylinder groups of 128-byte inodes, twelve direct extents or indirect ones,
0xBEEF directory blocks). Symbolic links are followed for the path's
directories, not for its last part (ls shows their target).
"""
import struct
import sys

BB = 512


class Efs:
    def __init__(self, path, part=None):
        self.f = open(path, 'rb')
        vh = self.rd_abs(0, BB)
        if struct.unpack('>I', vh[:4])[0] != 0x0BE5A941:
            raise SystemExit('no SGI volume header')
        root = struct.unpack('>h', vh[4:6])[0] if part is None else part
        nblks, first, ptype = struct.unpack('>III', vh[312 + 12 * root:324 + 12 * root])
        if ptype not in (5, 7):                 # (CDs mark their EFS as SysV, 5)
            raise SystemExit('partition %d is type %d, not EFS (7)' % (root, ptype))
        self.base = first * BB
        sb = self.rd(1, BB)
        magic = struct.unpack('>I', sb[28:32])[0]
        if magic not in (0x072959, 0x07295A):
            raise SystemExit('no EFS superblock')
        self.firstcg, self.cgfsize = struct.unpack('>II', sb[4:12])
        self.cgisize = struct.unpack('>H', sb[12:14])[0]

    def rd_abs(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def rd(self, bb, n, at=0):
        return self.rd_abs(self.base + bb * BB + at, n)

    def inode(self, n):
        per = self.cgisize * 4
        cg, w = divmod(n, per)
        di = self.rd(self.firstcg + cg * self.cgfsize + w // 4, 128, (w % 4) * 128)
        mode, nlink, uid, gid, size = struct.unpack('>HhHHi', di[:12])
        count = struct.unpack('>h', di[28:30])[0]

        def ext(p):
            w0, w1 = struct.unpack('>II', p[:8])
            return (w0 & 0xFFFFFF, w1 >> 24, w1 & 0xFFFFFF)     # bn, len, offset (BBs)
        direct = [ext(di[32 + 8 * i:40 + 8 * i]) for i in range(12)]
        if count <= 12:
            exts = direct[:count]
        else:
            exts = []
            for i in range(min(direct[0][2], 12)):
                bn, ln, _ = direct[i]
                blk = self.rd(bn, ln * BB)
                for k in range(0, len(blk), 8):
                    if len(exts) < count:
                        exts.append(ext(blk[k:k + 8]))
        return mode, size, exts, di

    def data(self, n):
        mode, size, exts, di = self.inode(n)
        if (mode & 0xF000) in (0x2000, 0x6000):      # devices: no data
            return b''
        out = bytearray(size)
        for bn, ln, off in exts:
            s = off * BB
            if s >= size:
                continue
            chunk = self.rd(bn, ln * BB)
            out[s:s + len(chunk)] = chunk[:size - s]
        return bytes(out)

    def entries(self, n):
        d = self.data(n)
        for at in range(0, len(d), BB):
            blk = d[at:at + BB]
            if struct.unpack('>H', blk[:2])[0] != 0xBEEF:
                continue
            for s in range(blk[3]):
                o = blk[4 + s] << 1
                if o:
                    ino = struct.unpack('>I', blk[o:o + 4])[0]
                    nl = blk[o + 4]
                    yield blk[o + 5:o + 5 + nl].decode('latin-1'), ino

    def lookup(self, path, follow_last=False):
        ino = 2
        parts = [p for p in path.split('/') if p]
        for i, p in enumerate(parts):
            found = dict(self.entries(ino)).get(p)
            if found is None:
                raise SystemExit('%s: not found' % path)
            ino = found
            mode = self.inode(ino)[0]
            if (mode & 0xF000) == 0xA000 and (i < len(parts) - 1 or follow_last):
                target = self.data(ino).decode('latin-1')
                base = '/' + '/'.join(parts[:i]) if not target.startswith('/') else ''
                rest = '/'.join(parts[i + 1:])
                return self.lookup(base + '/' + target + ('/' + rest if rest else ''), follow_last)
        return ino


def main():
    args = sys.argv[1:]
    part = None
    if '--part' in args:
        i = args.index('--part')
        part = int(args[i + 1])
        del args[i:i + 2]
    if len(args) < 2:
        raise SystemExit(__doc__)
    fs = Efs(args[0], part)
    cmd = args[1]
    if cmd == 'ls':
        ino = fs.lookup(args[2] if len(args) > 2 else '/', follow_last=True)
        for name, n in sorted(fs.entries(ino)):
            mode, size, _, _ = fs.inode(n)
            kind = {0x4000: 'd', 0xA000: 'l', 0x8000: '-'}.get(mode & 0xF000, '?')
            extra = ' -> ' + fs.data(n).decode('latin-1') if kind == 'l' else ''
            print('%s %06o %10d %s%s' % (kind, mode & 0o7777, size, name, extra))
    elif cmd == 'cat':
        d = fs.data(fs.lookup(args[2], follow_last=True))
        if len(args) > 3:
            open(args[3], 'wb').write(d)
        else:
            sys.stdout.buffer.write(d)
    elif cmd == 'find':
        want = args[2]
        seen = set()

        def walk(ino, path):
            if ino in seen:
                return
            seen.add(ino)
            for name, n in fs.entries(ino):
                if name in ('.', '..'):
                    continue
                p = path + '/' + name
                if want in name:
                    print(p)
                if (fs.inode(n)[0] & 0xF000) == 0x4000:
                    walk(n, p)
        walk(2, '')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
