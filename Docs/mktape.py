#!/usr/bin/env python3
"""Write files to a tape image in the SIMH .tap format (standard format).

Usage: mktape.py [-b BLOCK_SIZE] tape.tap file1 [file2 ...]

Each file is written as records of BLOCK_SIZE bytes (512 by default, like a fixed-block
QIC drive); the last record is padded with zeros.
A tape mark is written after each file, then one more after the last one: two
consecutive marks = logical end of tape.
A record = length (4 bytes little endian), data, a pad byte if the length is odd,
length (4 bytes little endian). Tape mark = 00000000.
The tape file is created or overwritten.
NetBSD/mvme68k install tape: use -b 8192 (see the wiki page on the NetBSD installation).
"""
import argparse, struct, sys

TAPE_MARK = struct.pack('<I', 0)

def write_record(out, data):
    n = len(data)
    if n == 0 or n > 0x00FFFFFF:
        raise ValueError("invalid record length: %d" % n)
    w = struct.pack('<I', n)
    out.write(w + data + (b'\0' if n & 1 else b'') + w)

def main():
    ap = argparse.ArgumentParser(description="Write files to a SIMH .tap tape image")
    ap.add_argument('-b', '--block-size', type=int, default=512, help="record size (default 512)")
    ap.add_argument('tape', help="name of the tape file (.tap) to create")
    ap.add_argument('files', nargs='+', help="files to write to the tape, in order")
    a = ap.parse_args()
    if a.block_size <= 0 or a.block_size > 0x00FFFFFF:
        ap.error("invalid block size")
    with open(a.tape, 'wb') as out:
        for name in a.files:
            with open(name, 'rb') as f:
                size = nrec = 0
                while True:
                    block = f.read(a.block_size)
                    if not block:
                        break
                    size += len(block)
                    if len(block) < a.block_size:
                        block += bytes(a.block_size - len(block))     # last block padded with zeros
                    write_record(out, block)
                    nrec += 1
            out.write(TAPE_MARK)                                      # end of file
            print("%s: %d bytes, %d records of %d bytes" % (name, size, nrec, a.block_size))
        out.write(TAPE_MARK)                                          # second mark: logical end of tape
    print("tape %s written: %d file(s)" % (a.tape, len(a.files)))

if __name__ == '__main__':
    main()
