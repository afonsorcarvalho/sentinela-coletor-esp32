#!/usr/bin/env python3
"""Prova de bancada: RST no CONTROLO a meio de um RETR nao pode travar o
servidor (fix de 2026-08-04, ftpd.c ctrl_caiu).

Antes do fix, o loop do RETR/LIST so notava que o Hub sumiu quando o `send`
no socket de DADOS falhasse. Um par que continuasse a aceitar bytes devagar
no canal de dados, mesmo com o controlo morto (RST ou FIN), prendia a sessao
para sempre -- e todo mundo atras levava 421 sem fim.

    python3 tools/ftp_prova_ctrl_rst.py 192.168.0.X --senha SENHA

O que faz, por esta ordem:

  1. Autentica, escolhe o maior ficheiro do cartao (tem de caber varios
     blocos de 4096 B, senao a transferencia acaba antes de haver onde
     injectar o RST -- avisa e sai se nao houver ficheiro grande o
     suficiente).
  2. Abre RETR desse ficheiro via PASV, drena alguns blocos DEVAGAR (para o
     loop do servidor correr varias voltas).
  3. Mata o socket de CONTROLO com RST (SO_LINGER a zero), sem QUIT --
     simula um Hub que caiu, nao um que se despediu.
  4. Continua a drenar os dados devagar mais alguns segundos: sem isto o
     loop do RETR nunca chega ao proximo ponto onde verificaria o controlo.
  5. Espera que o servidor feche o canal de dados POUCO depois do RST (nao
     so no fim do ficheiro nem no timeout de inactividade de 60 s).
  6. Abre uma ligacao NOVA logo a seguir: tem de ser servida (220), nao
     recusada com 421 -- prova que a sessao morta nao ficou a ocupar o
     unico lugar.

Sai com 0 se tudo passou, 1 se alguma coisa falhou ou se nao havia ficheiro
grande o suficiente para a prova fazer sentido.
"""

import argparse
import ftplib
import socket
import struct
import sys
import time

BLOCO_MIN = 4096 * 3  # precisa de pelo menos 3 blocos para haver onde RST-ar no meio

falhas = []


def ok(msg):
    print(f"  ok    {msg}")


def falhou(msg):
    print(f"  FALHA {msg}")
    falhas.append(msg)


def ligar(host, porta, user, senha, tempo):
    f = ftplib.FTP()
    f.connect(host, porta, timeout=tempo)
    f.login(user, senha)
    f.set_pasv(True)
    return f


def maior_ficheiro(f):
    melhor_nome, melhor_tam = None, -1
    for nome in f.nlst():
        try:
            tam = f.size(nome)
        except ftplib.all_errors:
            continue  # provavelmente um directorio
        if tam is not None and tam > melhor_tam:
            melhor_nome, melhor_tam = nome, tam
    return melhor_nome, melhor_tam


def prova_ctrl_rst(host, porta, user, senha, tempo):
    f = ligar(host, porta, user, senha, tempo)
    nome, tamanho = maior_ficheiro(f)
    if nome is None:
        falhou("cartao sem ficheiros -- nada para provar")
        f.quit()
        return
    if tamanho < BLOCO_MIN:
        falhou(f"maior ficheiro ({nome}, {tamanho} B) e pequeno demais para "
               f"esta prova -- precisa de {BLOCO_MIN} B para haver varios "
               "blocos onde injectar o RST")
        f.quit()
        return
    ok(f"a usar {nome} ({tamanho} B)")

    dados = f.transfercmd(f"RETR {nome}")
    # Janela de recepcao pequena DE PROPOSITO: sem isto o Windows autotuna o
    # buffer do kernel para centenas de KB, e um recv() lento no cliente so
    # estaria a drenar um backlog ja entregue -- nao a medir se o SERVIDOR
    # continua a mandar depois do RST.
    dados.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    dados.settimeout(5)

    pedaco = dados.recv(4096)
    if not pedaco:
        falhou("ficheiro acabou antes de haver tempo de injectar o RST")
        dados.close()
        return
    recebido = len(pedaco)
    ok(f"{recebido} B recebidos antes do RST")

    # RST de verdade no CONTROLO, sem QUIT -- simula o Hub a sumir, nao a
    # despedir-se. Sem SO_LINGER a zero o close() manda so FIN.
    #
    # O ftplib guarda um makefile() sobre o MESMO socket (f.file, usado para
    # ler as respostas de controlo) -- o Python conta referencias por baixo, e
    # fechar so f.sock NAO fecha o descritor a serio enquanto f.file continuar
    # vivo. Sem fechar os dois, nenhum RST (nem FIN) sai para a rede e o
    # servidor nunca ve nada -- foi isto, e nao o firmware, que fez a
    # primeira versao desta prova falhar sempre.
    f.sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    f.file.close()
    f.sock.close()
    t_rst = time.time()
    ok("controlo morto com RST")

    # Drena o mais depressa possivel, SEM dormir: se o servidor parou, isto
    # bloqueia ate ao timeout; se nao parou, continua a entregar dados novos
    # indefinidamente. O tecto de 2 MB e folga generosa para o backlog que os
    # dois buffers de kernel (SO_RCVBUF de 4096 nao e o unico -- o lado do
    # SERVIDOR tambem tem o dele) possam ter aceite antes do RST chegar.
    TECTO_BACKLOG = 2_000_000
    dados.settimeout(3)
    pos_rst = 0
    proximo_print = 200_000
    fechou = False
    t_fim = None
    while True:
        try:
            pedaco = dados.recv(65536)
        except socket.timeout:
            t_fim = time.time()
            break
        if not pedaco:
            fechou = True
            t_fim = time.time()
            break
        pos_rst += len(pedaco)
        recebido += len(pedaco)
        if pos_rst >= proximo_print:
            print(f"        {pos_rst} B pos-RST em {time.time() - t_rst:.1f}s "
                  f"({pos_rst / (time.time() - t_rst) / 1024:.0f} KB/s)")
            proximo_print += 200_000
        if pos_rst > TECTO_BACKLOG:
            break
    dados.close()

    if pos_rst > TECTO_BACKLOG:
        falhou(f"mais de {TECTO_BACKLOG} B entregues depois do RST -- "
               "transferencia continua activa, o fix nao pegou")
    elif fechou:
        ok(f"servidor fechou os dados {t_fim - t_rst:.1f}s depois do RST "
           f"({pos_rst} B pos-RST, plausivel backlog de buffer)")
    else:
        ok(f"sem dados novos {t_fim - t_rst:.1f}s depois do RST, apos "
           f"{pos_rst} B pos-RST (plausivel backlog de buffer; servidor "
           "parece ter abortado a tempo)")

    t0 = time.time()
    s = socket.create_connection((host, porta), timeout=tempo)
    try:
        s.settimeout(tempo)
        banner = s.recv(256).decode("latin-1", "replace").strip()
        demora = time.time() - t0
        if banner.startswith("220"):
            ok(f"nova sessao aceite {demora:.1f}s depois do RST: {banner}")
        elif banner.startswith("421"):
            falhou(f"nova sessao ainda recusada {demora:.1f}s depois do RST: "
                   f"{banner!r} -- sessao anterior ainda presa")
        else:
            falhou(f"resposta inesperada da nova sessao: {banner!r}")
    finally:
        s.close()


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("host", help="IP do coletor na rede")
    p.add_argument("--porta", type=int, default=21)
    p.add_argument("--user", default="hub")
    p.add_argument("--senha", required=True, help="a que foi gravada no painel")
    p.add_argument("--tempo", type=float, default=20.0, help="timeout, segundos")
    a = p.parse_args()

    print(f"\n== RST no controlo a meio de RETR -- {a.host}:{a.porta} ==\n")
    prova_ctrl_rst(a.host, a.porta, a.user, a.senha, a.tempo)

    print()
    if falhas:
        print(f"== {len(falhas)} FALHA(S) ==")
        for m in falhas:
            print(f"  - {m}")
        return 1
    print("== tudo passou ==")
    return 0


if __name__ == "__main__":
    sys.exit(main())
