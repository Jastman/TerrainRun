"""TERRAIN RUN ARCADE: does a packaged exe carry the arcade icon?

  python -I check_exe_icon.py <exe> [<ico>] [--extract out.ico]

Reads the icon groups (RT_GROUP_ICON) and their images (RT_ICON) straight out of the PE file, with no Windows API, and compares every image of <ico>
(default: ..\\..\\Build\\Windows\\Application.ico, the file UBT embeds when it links the exe) with them by SHA-256.

Exit code 0: every image of the .ico is in one icon group of the exe (the exe carries exactly that icon). 1: the exe has icons but they are different
(a relink is needed, or the stub exe was not re-stamped). 2: the exe has no icon group at all. 3: a file could not be read.
--extract writes the exe's first icon group back out as an .ico, to look at it.
"""
import hashlib
import os
import struct
import sys

RT_ICON = 3
RT_GROUP_ICON = 14


def read_pe_resources(path):
    """Returns {type_id: {name: {lang: bytes}}} for the numeric resource types of a PE file."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"MZ":
        raise ValueError("not a PE file (no MZ header)")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("not a PE file (no PE signature)")
    num_sections, = struct.unpack_from("<H", data, pe + 6)
    opt_size, = struct.unpack_from("<H", data, pe + 20)
    opt = pe + 24
    magic, = struct.unpack_from("<H", data, opt)
    dirs = opt + (112 if magic == 0x20B else 96)          # PE32+ or PE32
    res_rva, res_size = struct.unpack_from("<II", data, dirs + 2 * 8)
    if res_rva == 0:
        return {}
    sections = []
    table = opt + opt_size
    for i in range(num_sections):
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", data, table + i * 40 + 8)
        sections.append((vaddr, max(vsize, rsize), rptr))

    def offset(rva):
        for vaddr, size, rptr in sections:
            if vaddr <= rva < vaddr + size:
                return rva - vaddr + rptr
        raise ValueError("RVA 0x%x is in no section" % rva)

    base = offset(res_rva)

    def entries(dir_off):
        named, ids = struct.unpack_from("<HH", data, dir_off + 12)
        out = []
        for i in range(named + ids):
            name, ptr = struct.unpack_from("<II", data, dir_off + 16 + i * 8)
            if name & 0x80000000:                           # a string name: length-prefixed UTF-16
                s = base + (name & 0x7FFFFFFF)
                n, = struct.unpack_from("<H", data, s)
                key = data[s + 2:s + 2 + n * 2].decode("utf-16-le", "replace")
            else:
                key = name
            out.append((key, ptr))
        return out

    result = {}
    for type_key, type_ptr in entries(base):
        if not (type_ptr & 0x80000000):
            continue
        for name_key, name_ptr in entries(base + (type_ptr & 0x7FFFFFFF)):
            if not (name_ptr & 0x80000000):
                continue
            for lang_key, lang_ptr in entries(base + (name_ptr & 0x7FFFFFFF)):
                rva, size = struct.unpack_from("<II", data, base + lang_ptr)
                off = offset(rva)
                result.setdefault(type_key, {}).setdefault(name_key, {})[lang_key] = data[off:off + size]
    return result


def exe_icon_groups(path):
    """[(group name, [(width, height, bits, sha256, bytes)])] for every icon group of the exe."""
    res = read_pe_resources(path)
    icons = {name: next(iter(langs.values())) for name, langs in res.get(RT_ICON, {}).items()}
    groups = []
    for name, langs in sorted(res.get(RT_GROUP_ICON, {}).items(), key=lambda kv: str(kv[0])):
        blob = next(iter(langs.values()))
        _, kind, count = struct.unpack_from("<HHH", blob, 0)
        images = []
        for i in range(count):
            w, h, _colors, _res, _planes, bits, size, icon_id = struct.unpack_from("<BBBBHHIH", blob, 6 + i * 14)
            img = icons.get(icon_id, b"")
            images.append((w or 256, h or 256, bits, hashlib.sha256(img).hexdigest(), img))
        groups.append((name, images))
    return groups


def ico_images(path):
    with open(path, "rb") as f:
        data = f.read()
    _, kind, count = struct.unpack_from("<HHH", data, 0)
    if kind != 1:
        raise ValueError("not an .ico file")
    images = []
    for i in range(count):
        w, h, _colors, _res, _planes, bits, size, off = struct.unpack_from("<BBBBHHII", data, 6 + i * 16)
        img = data[off:off + size]
        images.append((w or 256, h or 256, bits, hashlib.sha256(img).hexdigest(), img))
    return images


def write_ico(path, images):
    header = struct.pack("<HHH", 0, 1, len(images))
    off = 6 + 16 * len(images)
    table, body = b"", b""
    for w, h, bits, _sha, img in images:
        table += struct.pack("<BBBBHHII", w % 256, h % 256, 0, 0, 1, bits, len(img), off)
        body += img
        off += len(img)
    with open(path, "wb") as f:
        f.write(header + table + body)


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    extract = None
    if "--extract" in argv:
        extract = argv[argv.index("--extract") + 1]
        args = [a for a in args if a != extract]
    if not args:
        print(__doc__)
        return 3
    exe = args[0]
    ico = args[1] if len(args) > 1 else os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "Build", "Windows", "Application.ico"))
    try:
        groups = exe_icon_groups(exe)
        want = ico_images(ico)
    except (OSError, ValueError, struct.error) as e:
        print("cannot read: %s" % e)
        return 3
    print("exe: %s (%d bytes)" % (exe, os.path.getsize(exe)))
    print("ico: %s (%d images: %s)" % (ico, len(want), ", ".join("%dx%d" % (w, h) for w, h, _b, _s, _i in want)))
    if not groups:
        print("RESULT: NO ICON (the exe has no icon group)")
        return 2
    want_hashes = {sha for _w, _h, _b, sha, _i in want}
    best = None
    for name, images in groups:
        have = {sha for _w, _h, _b, sha, _i in images}
        hit = len(want_hashes & have)
        print("  icon group %s: %d images (%s), %d of %d .ico images found byte for byte" % (name, len(images), ", ".join("%dx%d" % (w, h) for w, h, _b, _s, _i in images), hit, len(want_hashes)))
        if best is None or hit > best[0]:
            best = (hit, name)
    if extract:
        write_ico(extract, groups[0][1])
        print("extracted icon group %s to %s" % (groups[0][0], extract))
    if best[0] == len(want_hashes):
        print("RESULT: MATCH (icon group %s is the .ico, every image identical)" % best[1])
        return 0
    print("RESULT: DIFFERENT (the exe's icon is not this .ico: %d of %d images match)" % (best[0], len(want_hashes)))
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
