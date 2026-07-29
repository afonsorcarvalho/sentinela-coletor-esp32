"""
Contorno para o offset de gravacao errado do pioarduino.

SINTOMA: `pio run -t upload` diz `Hash of data verified` e a placa arranca em
ciclo com `E boot: No bootable app partitions in the partition table`. Gravou
bem — no sitio errado.

CAUSA: o builder da plataforma so reconhece a particao de aplicacao quando o
SUBTIPO e `ota_0`. Ver builder/main.py:200 e builder/frameworks/espidf.py:2327,
os dois com a mesma forma:

    if partition["subtype"] == "ota_0":
        app_offset = next_offset

A nossa tabela nao tem OTA (o design poe OTA fora da v1), portanto a particao de
app tem subtipo `factory` e nenhum dos dois ramos dispara. O `app_offset` fica no
default de 0x10000 enquanto a `factory` vive em 0x20000. Os flash args do proprio
IDF dizem 0x20000; e so o uploader do PlatformIO que discorda, e ninguem avisa
porque escrever num offset valido da flash nunca falha.

O QUE ISTO FAZ: le a tabela de particoes e poe o ESP32_APP_OFFSET no offset da
primeira particao de tipo `app`, seja `factory` ou `ota_0`. Corre como `post:`
para escrever depois de a plataforma ja ter posto o valor errado.

Quando a plataforma passar a olhar para o TIPO em vez do subtipo, isto deixa de
ser preciso e deve ser apagado. Conferir sempre a linha `Wrote ... at 0x...` do
upload: e a unica prova de que foi para a particao certa.
"""

import os

Import("env")


def _tamanho(valor):
    """0x1000 / 64K / 4M -> inteiro. Mesma gramatica da tabela do IDF."""
    valor = valor.strip()
    if valor.startswith("0x") or valor.startswith("0X"):
        return int(valor, 16)
    if valor[-1:].upper() in ("K", "M"):
        base = 1024 if valor[-1].upper() == "K" else 1024 * 1024
        return int(valor[:-1]) * base
    return int(valor)


def offset_da_app(caminho_csv):
    """Offset da primeira particao de tipo `app`, ou None se nao houver."""
    proximo = 0
    with open(caminho_csv) as fp:
        for linha in fp:
            linha = linha.strip()
            if not linha or linha.startswith("#"):
                continue
            campos = [c.strip() for c in linha.split(",")]
            if len(campos) < 5:
                continue
            tipo, offset_cru = campos[1], campos[3]
            # Offset em branco significa "a seguir ao anterior", alinhado a 64 KB
            # para app e a 4 bytes para o resto — a mesma regra do gen_esp32part.
            limite = 0x10000 if tipo in ("0", "app") else 4
            offset = (_tamanho(offset_cru) if offset_cru
                      else (proximo + limite - 1) & ~(limite - 1))
            if tipo in ("0", "app"):
                return offset
            proximo = offset + _tamanho(campos[4])
    return None


def aplicar(certo):
    """Poe o offset certo tanto na variavel como no comando de upload.

    Mexer so no ESP32_APP_OFFSET NAO CHEGA, e isto foi medido: com o
    env.Replace sozinho o upload continuou a escrever em 0x10000. O
    INTEGRATION_EXTRA_DATA guarda o valor errado (espidf.py:2337) e o main.py
    volta a ler de la (main.py:380), portanto a variavel e reposta depois de
    nos lhe tocarmos. O UPLOADCMD e o ultimo sitio antes do esptool.
    """
    env.Replace(ESP32_APP_OFFSET=hex(certo))
    env["INTEGRATION_EXTRA_DATA"]["application_offset"] = hex(certo)
    cmd = env.get("UPLOADCMD", "")
    if "$ESP32_APP_OFFSET" in cmd:
        env.Replace(UPLOADCMD=cmd.replace("$ESP32_APP_OFFSET", hex(certo)))


csv = env.subst("$PARTITIONS_TABLE_CSV")
if not csv or not os.path.isfile(csv):
    print("[offset] sem tabela de particoes — nada a corrigir")
else:
    certo = offset_da_app(csv)
    atual = env.subst("$ESP32_APP_OFFSET")
    if certo is None:
        print("[offset] %s nao tem particao de app — nao mexo" % csv)
    elif atual == hex(certo):
        print("[offset] ja em %s, a plataforma foi corrigida — apagar este script"
              % atual)
    else:
        aplicar(certo)
        print("[offset] %s -> %s (particao de app em %s)"
              % (atual, hex(certo), os.path.basename(csv)))
        print("[offset] UPLOADCMD: %s" % env.get("UPLOADCMD", "(vazio)"))
