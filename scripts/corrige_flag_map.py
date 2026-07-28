"""
Contorno para pioarduino issue #214 — a flag -Wl,-Map= chega corrompida ao linker.

A plataforma monta a flag com os.path.join(), que em Windows produz separadores
`\`. Essa string passa pelo CMake e e depois retokenizada com
click.parser.split_arg_string, que usa shlex em modo POSIX — onde `\` e
caractere de escape e desaparece. Sobra `C:Users...`, que no Windows e caminho
RELATIVO A UNIDADE, e o linker acaba a escrever o mapa na raiz do projecto.

O estrago que interessa nao e o ficheiro de 5 MB largado na raiz: e o
.pio/build/<env>/firmware.map legitimo ficar OBSOLETO, preso a uma ligacao
anterior. Um mapa desactualizado da numeros de consumo de flash de outro
binario, sem avisar — e e precisamente para isso que o vamos usar quando a
fonte de 96 px e o mbedTLS comecarem a disputar memoria.

Corrigido a partir da linha 55.x da plataforma (ESP-IDF 5.5), que aplica
fs.to_unix_path() antes do parse. Estamos fixados em 54.03.21 / IDF 5.4.2 de
proposito, entao contornamos aqui.

Quando subirmos para 55.x ou mais, este script deixa de ser preciso e deve ser
apagado — confirmar primeiro que o firmware.map tem o mesmo timestamp do
firmware.elf depois de um build limpo.
"""

Import("env")

# Barras para a frente sobrevivem ao shlex; barras para tras nao.
env.ProcessUnFlags(["-Wl,-Map"])
env.Append(LINKFLAGS=["-Wl,-Map=.pio/build/%s/firmware.map" % env["PIOENV"]])
