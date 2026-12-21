#!/usr/bin/env python3
# Fixes the Adreno 825 entry of an INSTALLED Mesa (no rebuild): patches/mesa/0001-freedreno-a825-64-pixel-bin-alignment
# applied to the binaries. The rootfs's Mesa (lfdevs/mesa-for-android-container ef25369b9c) gives the a825 the 3-slice
# a830's bin alignment (tile_align_w 96, tile_max_w 16416); this 2-slice GPU needs 64 / 16384 (upstream Mesa, a829).
# Symptom: vertical columns of dashed blocks every 480 px over the whole desktop (GMEM bin edges, depth/stencil on).
#
# struct fd_dev_info (src/freedreno/common/freedreno_dev_info.h) starts with: uint8_t chip; uint32_t tile_align_w,
# tile_align_h, gmem_align_w, gmem_align_h, tile_max_w, tile_max_h, num_vsc_pipes, ...; num_ccu at +68, num_slices at
# +72. The a825 entry is the only A8XX one with tile_align_w 96 and 4 CCUs / 2 slices.
#
# Usage (as the app, inside or outside the rootfs): mesa-a825-binfix.py [--check] LIB...
#   e.g. mesa-a825-binfix.py $R/usr/lib/libgallium-26.3.0-devel.so $R/usr/lib/libvulkan_freedreno.so
# Writes LIB.orig once, then replaces LIB by rename (running processes keep the old file). Already fixed: no change.
import os
import shutil
import struct
import sys

CHIP_A8XX = 8


def find(b, align_w, max_w):
    hits, needle = [], struct.pack('<II', align_w, 32)
    i = b.find(needle)
    while i != -1:
        base = i - 4
        if base >= 0 and base + 76 <= len(b):
            f = struct.unpack_from('<19I', b, base)
            if b[base] == CHIP_A8XX and f[5] == max_w and f[6] == 16384 and f[7] == 32 and f[17] == 4 and f[18] == 2:
                hits.append(base)
        i = b.find(needle, i + 1)
    return hits


def main(argv):
    check = '--check' in argv
    libs = [a for a in argv if a != '--check']
    if not libs:
        sys.exit(__doc__ or 'usage: mesa-a825-binfix.py [--check] LIB...')
    status = 0
    for lib in libs:
        b = bytearray(open(lib, 'rb').read())
        old, new = find(b, 96, 16416), find(b, 64, 16384)
        if not old:
            print(f'{lib}: ok (a825 entry already {"fixed" if new else "absent"})')
            continue
        if len(old) != 1:
            print(f'{lib}: {len(old)} candidate entries, not patching', file=sys.stderr)
            status = 1
            continue
        if check:
            print(f'{lib}: NEEDS FIX (a825 entry at {old[0]:#x})')
            status = 1
            continue
        base = old[0]
        struct.pack_into('<I', b, base + 4, 64)
        struct.pack_into('<I', b, base + 20, 16384)
        if not os.path.exists(lib + '.orig'):
            shutil.copy2(lib, lib + '.orig')
        tmp = os.path.join(os.path.dirname(lib), '.' + os.path.basename(lib) + '.new')
        with open(tmp, 'wb') as f:
            f.write(b)
        shutil.copymode(lib, tmp)
        os.replace(tmp, lib)
        print(f'{lib}: fixed (a825 entry at {base:#x}), original in {lib}.orig')
    return status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
