#!/usr/bin/env python3
"""Ecrit des fichiers sur une bande au format .tap SIMH (standard format).

Usage : mktape.py [-b TAILLE_BLOC] bande.tap fichier1 [fichier2 ...]

Chaque fichier est ecrit en enregistrements de TAILLE_BLOC octets (512 par defaut, comme le
lecteur QIC a blocs fixes) ; le dernier enregistrement est complete par des zeros.
Une marque de bande (tape mark) est ecrite apres chaque fichier, puis une marque
supplementaire apres le dernier : deux marques consecutives = fin de bande logique.
Un enregistrement = longueur (4 octets little endian), donnees, octet de bourrage si
la longueur est impaire, longueur (4 octets little endian). Tape mark = 00000000.
Le fichier de la bande est cree ou ecrase.
"""
import argparse, struct, sys

TAPE_MARK = struct.pack('<I', 0)

def write_record(out, data):
    n = len(data)
    if n == 0 or n > 0x00FFFFFF:
        raise ValueError("longueur d'enregistrement invalide : %d" % n)
    w = struct.pack('<I', n)
    out.write(w + data + (b'\0' if n & 1 else b'') + w)

def main():
    ap = argparse.ArgumentParser(description="Ecrit des fichiers sur une bande .tap SIMH")
    ap.add_argument('-b', '--block-size', type=int, default=512, help="taille des enregistrements (defaut 512)")
    ap.add_argument('tape', help="nom du fichier bande (.tap) a creer")
    ap.add_argument('files', nargs='+', help="fichiers a ecrire sur la bande, dans l'ordre")
    a = ap.parse_args()
    if a.block_size <= 0 or a.block_size > 0x00FFFFFF:
        ap.error("taille de bloc invalide")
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
                        block += bytes(a.block_size - len(block))     # dernier bloc complete par des zeros
                    write_record(out, block)
                    nrec += 1
            out.write(TAPE_MARK)                                      # fin de fichier
            print("%s : %d octets, %d enregistrements de %d octets" % (name, size, nrec, a.block_size))
        out.write(TAPE_MARK)                                          # 2e marque : fin de bande logique
    print("bande %s ecrite : %d fichier(s)" % (a.tape, len(a.files)))

if __name__ == '__main__':
    main()
