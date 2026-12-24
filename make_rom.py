"""Usage: python make_rom.py game.gb  -> creates src/rom.c"""
import sys

data = open(sys.argv[1], "rb").read()
with open("src/rom.c", "w") as f:
    f.write('#include <pico.h>\n')
    f.write('const unsigned char __in_flash("rom") rom[] = {\n')
    for i in range(0, len(data), 16):
        f.write("".join(f"0x{b:02x}," for b in data[i:i+16]) + "\n")
    f.write("};\n")
