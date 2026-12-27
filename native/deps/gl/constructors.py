"""Makes the list of constructors in an object for macOS an ordinary section, so that nobody runs them at the
start of the program. rest.cc finds the section by its new name."""
import struct
import sys

SECTION = "<16s16s2Q8I"
data = bytearray(open(sys.argv[1], "rb").read())
magic, _, _, _, commands = struct.unpack_from("<5I", data)
assert magic == 0xFEEDFACF
at, found = 32, 0
for _ in range(commands):
    command, size = struct.unpack_from("<2I", data, at)
    if command == 0x19:  # LC_SEGMENT_64
        for i in range(struct.unpack_from("<I", data, at + 64)[0]):
            place = at + 72 + i * struct.calcsize(SECTION)
            fields = list(struct.unpack_from(SECTION, data, place))
            assert fields[8] & 0xFF != 0x16, "a new kind of list"  # S_INIT_FUNC_OFFSETS
            if fields[8] & 0xFF == 0x9:  # S_MOD_INIT_FUNC_POINTERS
                fields[0], fields[1], fields[8] = b"__nt_gl_start", b"__DATA", 0x10000000  # S_ATTR_NO_DEAD_STRIP
                struct.pack_into(SECTION, data, place, *fields)
                found += 1
    at += size
assert found == 1
open(sys.argv[1], "wb").write(data)
