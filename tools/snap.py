"""Pede uma captura ao coletor e grava PNG.

Uso: python tools/snap.py [COM9] [saida.png]
"""
import pathlib
import sys
import time
import zlib

import numpy as np
import serial
from PIL import Image

porta = sys.argv[1] if len(sys.argv) > 1 else "COM9"
saida = sys.argv[2] if len(sys.argv) > 2 else "screen.png"

s = serial.Serial()
s.port = porta
s.baudrate = 115200  # ignorado: o USB Serial/JTAG nativo nao tem UART
s.timeout = 30
# No USB Serial/JTAG do ESP32-S3, DTR e RTS estao ligados a EN e GPIO0. A
# pyserial activa os dois ao abrir, o que REINICIA a placa — e a captura sai
# do ecra a meio do arranque, sem os tiles, sem aviso nenhum.
s.dtr = False
s.rts = False
s.open()

with s:
    s.reset_input_buffer()
    s.write(b"SNAP\n")
    t0 = time.perf_counter()

    # Cabecalho: pode vir precedido de linhas de log.
    while True:
        cru = s.readline()
        # Testar os BYTES, nao a string: o cabecalho e "\nSNAP ...", e esse \n
        # inicial chega como uma linha vazia. Tratar vazio como fim-de-tempo
        # aborta sempre, mesmo com o firmware a responder bem.
        if not cru:
            raise SystemExit("sem resposta — o firmware tem screen_dump_servir()?")
        linha = cru.decode("ascii", "replace").strip()
        if linha.startswith("SNAP "):
            _, larg, alt, bpp = linha.split()
            larg, alt = int(larg), int(alt)
            break

    total = larg * alt * 2
    bruto = s.read(total)
    segundos = time.perf_counter() - t0
    if len(bruto) != total:
        raise SystemExit(f"recebido {len(bruto)} de {total} bytes")

    # Idem: o "\nSNAPEND ..." chega com uma linha vazia a frente.
    fim = ""
    while not fim:
        cru = s.readline()
        if not cru:
            break
        fim = cru.decode("ascii", "replace").strip()

crc_esperado = int(fim.split()[1], 16) if fim.startswith("SNAPEND") else None
crc = zlib.crc32(bruto) & 0xFFFFFFFF
if crc_esperado is None:
    raise SystemExit(f"sem SNAPEND (veio {fim!r}) — nao da para confiar nos bytes")
if crc != crc_esperado:
    raise SystemExit(f"CRC nao bate: {crc:08x} != {crc_esperado:08x}")

# '<u2' e explicito: little-endian. Deixar o numpy adivinhar e receita para
# imagem trocada em maquina de outra arquitectura.
v = np.frombuffer(bruto, dtype="<u2").reshape(alt, larg)
r = ((v >> 11) & 0x1F).astype(np.uint8)
g = ((v >> 5) & 0x3F).astype(np.uint8)
b = (v & 0x1F).astype(np.uint8)

# Replicar os bits altos, nao multiplicar por 8/4: multiplicar nunca chega a
# 255 e o branco sairia cinzento.
r = (r << 3) | (r >> 2)
g = (g << 2) | (g >> 4)
b = (b << 3) | (b >> 2)

pathlib.Path(saida).parent.mkdir(parents=True, exist_ok=True)
Image.fromarray(np.dstack([r, g, b])).save(saida)
print(f"{saida}: {larg}x{alt}, {total} bytes, crc {crc:08x} OK, {segundos:.2f} s")
