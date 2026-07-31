#!/usr/bin/env python3
"""Prova de bancada do servidor FTP read-only do coletor (T12).

Corre contra um coletor a serio, na rede. Nao inventa dados: le o que o
cartao tem e confere o que o servidor promete.

    python3 tools/ftp_prova.py 192.168.0.X --senha SENHA
    python3 tools/ftp_prova.py 192.168.0.X --senha SENHA --guardar ./baixados

O que verifica, por esta ordem:

  1. Autenticacao com a credencial certa, e recusa com a errada.
  2. LIST e NLST devolvem o cartao, com os `.parcial` VISIVEIS -- e assim
     que o Hub distingue dia aberto de dia selado (D5 do design), porque o
     FTP nao carrega metadado nenhum.
  3. RETR de cada ficheiro, com o tamanho servido a bater com o que o SIZE
     anunciou. Um selado que chegue truncado e prova perdida em silencio.
  4. Os SETE comandos de escrita respondem 550, ja autenticado. E a
     garantia de que um Hub comprometido nao corrompe o que esta no cartao.
  5. Uma segunda sessao com a primeira aberta leva 421.

Sai com 0 se tudo passou, 1 se alguma coisa falhou. O que falhar aparece
com o motivo; o que passou aparece com o numero que o provou.
"""

import argparse
import ftplib
import hashlib
import pathlib
import socket
import sys

ESCRITA = [
    ("STOR", "STOR intruso.txt"),
    ("DELE", "DELE qualquer.txt"),
    ("RNFR", "RNFR qualquer.txt"),
    ("RNTO", "RNTO outro.txt"),
    ("MKD", "MKD pasta"),
    ("RMD", "RMD pasta"),
    ("APPE", "APPE intruso.txt"),
]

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


def prova_credencial_errada(host, porta, user, tempo):
    try:
        ligar(host, porta, user, "senha-que-nao-e-a-tua", tempo).quit()
        falhou("senha errada foi ACEITE -- o servidor nao esta a autenticar")
    except ftplib.error_perm as e:
        ok(f"senha errada recusada ({str(e).split(chr(10))[0][:40]})")


def prova_listagem(f):
    linhas = []
    f.retrlines("LIST", linhas.append)
    nomes = f.nlst()
    if not nomes:
        falhou("NLST vazio -- sem ficheiros no cartao, nada mais se prova")
        return []

    # Os directorios levam 'd' na primeira coluna, como no ls -l. Mandar-lhes
    # SIZE ou RETR da 550, e o 550 esta CERTO -- quem estava errado era esta
    # ferramenta, que os tratava como ficheiros. O nome vem depois da data, e a
    # data tem tres campos.
    dirs = set()
    for l in linhas:
        if l.startswith("d"):
            partes = l.split(None, 8)
            if len(partes) >= 9:
                dirs.add(partes[8])
    if dirs:
        ok("%d directorio(s) ignorado(s): %s" % (len(dirs), ", ".join(sorted(dirs))))
    nomes = [n for n in nomes if n not in dirs]
    ok(f"NLST devolveu {len(nomes)} nomes, LIST devolveu {len(linhas)} linhas")

    # O `.parcial` TEM de aparecer: e o unico sinal de "dia ainda aberto".
    parciais = [n for n in nomes if n.endswith(".parcial")]
    selados = [n for n in nomes if n.endswith(".txt")]
    if parciais:
        ok(f"{len(parciais)} .parcial visivel(eis) na listagem: {parciais[0]}")
    else:
        print("  nota  nenhum .parcial no cartao (nada a provar sobre D5 hoje)")
    if selados:
        ok(f"{len(selados)} selado(s) .txt")
    return nomes


def prova_descarga(f, nomes, destino):
    for nome in nomes:
        try:
            anunciado = f.size(nome)
        except ftplib.all_errors as e:
            falhou(f"SIZE de {nome} falhou: {e}")
            continue

        pedacos = []
        try:
            f.retrbinary(f"RETR {nome}", pedacos.append)
        except ftplib.all_errors as e:
            falhou(f"RETR de {nome} falhou: {e}")
            continue

        dados = b"".join(pedacos)
        if anunciado is not None and len(dados) != anunciado:
            falhou(f"{nome}: SIZE disse {anunciado}, RETR serviu {len(dados)}")
            continue

        sha = hashlib.sha256(dados).hexdigest()[:16]
        ok(f"{nome}: {len(dados)} bytes, sha256 {sha}...")
        if destino:
            destino.mkdir(parents=True, exist_ok=True)
            (destino / nome).write_bytes(dados)


def prova_read_only(f):
    for verbo, comando in ESCRITA:
        try:
            resposta = f.sendcmd(comando)
            falhou(f"{verbo} ACEITE ({resposta!r}) -- o cartao esta a escrita")
        except ftplib.error_perm as e:
            if str(e).startswith("550"):
                ok(f"{verbo} recusado com 550")
            else:
                falhou(f"{verbo} recusado, mas com {str(e)[:20]!r} e nao 550")
        except ftplib.all_errors as e:
            falhou(f"{verbo} nao deu resposta de protocolo: {e}")


def prova_sessao_unica(host, porta, tempo):
    """Com a primeira sessao aberta, a segunda tem de levar 421."""
    s = socket.create_connection((host, porta), timeout=tempo)
    try:
        s.settimeout(tempo)
        banner = s.recv(256).decode("latin-1", "replace").strip()
        if banner.startswith("421"):
            ok(f"segunda ligacao recusada: {banner}")
        else:
            falhou(f"segunda ligacao foi servida em vez de 421: {banner!r}")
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
    p.add_argument("--guardar", type=pathlib.Path,
                   help="directorio onde deixar o que baixou (para o validador)")
    a = p.parse_args()

    print(f"\n== coletor {a.host}:{a.porta} como {a.user} ==\n")

    print("1. autenticacao")
    prova_credencial_errada(a.host, a.porta, a.user, a.tempo)
    try:
        f = ligar(a.host, a.porta, a.user, a.senha, a.tempo)
    except ftplib.all_errors as e:
        print(f"  FALHA nao consegui autenticar com a credencial dada: {e}")
        return 1
    ok("autenticado")

    print("\n2. listagem")
    nomes = prova_listagem(f)

    print("\n3. descarga")
    prova_descarga(f, nomes, a.guardar)

    print("\n4. read-only (os sete comandos de escrita, ja autenticado)")
    prova_read_only(f)

    print("\n5. sessao unica")
    prova_sessao_unica(a.host, a.porta, a.tempo)

    f.quit()

    print()
    if falhas:
        print(f"== {len(falhas)} FALHA(S) ==")
        for m in falhas:
            print(f"  - {m}")
        return 1
    print("== tudo passou ==")
    if a.guardar:
        print(f"\nO que baixou esta em {a.guardar}. Passa-o pelo")
        print("ingestao/validador.py do hub: os bytes tem de continuar validos")
        print("depois da viagem, senao o transporte nao serve para nada.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
