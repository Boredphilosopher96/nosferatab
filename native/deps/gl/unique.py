"""Makes the symbols that an ELF object wants to share with the whole process ordinary global ones, so that objcopy can
hide them. The C++ library in the object must not share its tables with the program's."""
import struct
import sys

data = bytearray(open(sys.argv[1], "rb").read())
assert data[:6] == b"\x7fELF\x02\x01"
(sections,), (count,) = struct.unpack_from("<Q", data, 40), struct.unpack_from("<H", data, 60)
if not count:  # more than fit into the field: the first section has the number
    (count,) = struct.unpack_from("<Q", data, sections + 32)
for i in range(count):
    _, kind, _, _, at, size = struct.unpack_from("<2I4Q", data, sections + 64 * i)
    if kind == 2:  # SHT_SYMTAB
        for info in range(at + 4, at + size, 24):
            if data[info] >> 4 == 10:  # STB_GNU_UNIQUE
                data[info] = 1 << 4 | data[info] & 15
open(sys.argv[1], "wb").write(data)
