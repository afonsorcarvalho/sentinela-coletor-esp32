"""Injecta toque sintetico no coletor e espera pelo OK.

Uso: python tools/tap.py COM9 TAP 8 300
     python tools/tap.py COM9 DRAG 700 300 200 300
     python tools/tap.py COM9 "DRAG 700 300 200 300 800"
     python tools/tap.py COM9 RESET

O firmware so responde OK depois de a fila de amostras esvaziar, portanto
encadear com o snap.py e seguro:

    python tools/snap.py COM9 docs/capturas/antes.png
    python tools/tap.py  COM9 DRAG 700 300 200 300
    python tools/snap.py COM9 docs/capturas/depois.png

ISTO NAO TESTA O DIGITALIZADOR. Ver o cabecalho do touch_inject.h.
"""
import sys

import serial

if len(sys.argv) < 3:
    raise SystemExit(__doc__)

porta = sys.argv[1]
comando = " ".join(sys.argv[2:])

s = serial.Serial()
s.port = porta
s.baudrate = 115200  # ignorado: o USB Serial/JTAG nativo nao tem UART
s.timeout = 20
# Armadilha 13: DTR e RTS estao ligados a EN e GPIO0 e a pyserial activa-os ao
# abrir, o que REINICIA a placa. Duplicado do snap.py de proposito — sao tres
# linhas, e um modulo partilhado so para elas custava mais a ler do que a
# repeticao. Mudar aqui obriga a mudar la.
s.dtr = False
s.rts = False
s.open()

with s:
    s.reset_input_buffer()
    s.write(comando.encode("ascii") + b"\n")

    # Saltar linhas ate ao OK: com a porta fechada o driver guarda logs e
    # despeja-os todos na abertura seguinte (armadilha 13), portanto a primeira
    # linha quase nunca e a resposta.
    while True:
        cru = s.readline()
        if not cru:
            raise SystemExit(f"sem OK para {comando!r} — comando desconhecido?")
        if cru.decode("ascii", "replace").strip() == "OK":
            break

print(f"{comando}: OK")
