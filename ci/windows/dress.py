"""Gives a program the resources of a library that has nothing else, and makes it one of windows, not of a console."""
import struct, sys


def sections(d):
    pe = struct.unpack_from("<I", d, 60)[0]
    count, optional = struct.unpack_from("<H", d, pe + 6)[0], struct.unpack_from("<H", d, pe + 20)[0]
    return pe, pe + 24 + optional, [struct.unpack_from("<8s4I", d, pe + 24 + optional + i * 40) for i in range(count)]


def rebased(d, at, by):
    """Moves the addresses of the leaves under the directory `at`."""
    named, numbered = struct.unpack_from("<2H", d, at + 12)
    for i in range(named + numbered):
        to = struct.unpack_from("<I", d, at + 20 + i * 8)[0]
        if to >> 31:
            rebased(d, to & 0x7FFFFFFF, by)
        else:
            struct.pack_into("<I", d, to, struct.unpack_from("<I", d, to)[0] + by)


program, library = sys.argv[1:]
exe, dll = bytearray(open(program, "rb").read()), open(library, "rb").read()
_, size, start, raw_size, raw = next(s for s in sections(dll)[2] if s[0].startswith(b".rsrc"))
new = bytearray(dll[raw : raw + size])

pe, table, own = sections(exe)
align, file_align = struct.unpack_from("<2I", exe, pe + 56)
up = lambda n, to: (n + to - 1) // to * to
at = up(max(s[2] + max(s[1], s[3]) for s in own), align)
rebased(new, 0, at - start)
header = table + len(own) * 40
if header + 40 > min(s[4] for s in own if s[4]) or any(exe[header : header + 40]):
    sys.exit("the headers have no room for a section")
exe += bytes(up(len(exe), file_align) - len(exe))
struct.pack_into("<8s6I2HI", exe, header, b".dress", len(new), at, up(len(new), file_align), len(exe), 0, 0, 0, 0, 0x40000040)
exe += new + bytes(up(len(new), file_align) - len(new))
struct.pack_into("<H", exe, pe + 6, len(own) + 1)
struct.pack_into("<I", exe, pe + 80, at + up(len(new), align))  # How much memory it takes.
struct.pack_into("<H", exe, pe + 92, 2)  # The subsystem.
struct.pack_into("<2I", exe, pe + 24 + 112 + 16, at, len(new))
open(program, "wb").write(exe)
