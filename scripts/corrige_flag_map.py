"""
Contorno para pioarduino issue #214 — a flag -Wl,-Map= chega corrompida ao linker.

A plataforma monta a flag com os.path.join(), que em Windows produz separadores
`\`. Essa string e retokenizada com shlex em modo POSIX, onde `\` e escape e
desaparece. Sobra `C:Users...`, que no Windows e caminho RELATIVO A UNIDADE, e
o linker escreve o mapa na raiz do projecto em vez de em .pio/build/<env>/.

O estrago que interessa nao e o ficheiro largado na raiz: e o firmware.map
legitimo ficar OBSOLETO, preso a uma ligacao anterior. Um mapa desactualizado
da numeros de consumo de flash de outro binario, sem avisar.

PRIMEIRA TENTATIVA, QUE FALHOU: mexer em LINKFLAGS do SCons
(env.ProcessUnFlags + env.Append). Nao funciona com framework = espidf, porque
quem linka e o ninja, nao o SCons. A flag esta gravada no build.ninja desde o
configure do CMake, e um extra_script de SCons nunca lhe toca.

O QUE FUNCIONA: deixar o linker escrever onde quiser e mover o ficheiro para o
sitio certo depois de ligar. Nao e bonito, mas ataca o problema onde ele e
observavel, em vez de tentar corrigir uma flag que ja foi assada no build.ninja.

Quando subirmos para a linha 55.x da plataforma (ESP-IDF 5.5), que aplica
fs.to_unix_path() antes do parse, isto deixa de ser preciso e deve ser apagado.
"""

import glob
import os
import shutil

Import("env")


def recuperar_mapa(source, target, env):
    """Move o mapa do caminho achatado na raiz para .pio/build/<env>/."""
    raiz = env.subst("$PROJECT_DIR")
    destino = os.path.join(env.subst("$BUILD_DIR"), "firmware.map")

    # O nome e o caminho absoluto com os separadores comidos, portanto acaba
    # sempre em ...firmware.map e comeca pelo nome do utilizador.
    candidatos = [c for c in glob.glob(os.path.join(raiz, "*firmware.map"))
                  if os.path.basename(c) != "firmware.map"]
    if not candidatos:
        print("[mapa] nada na raiz — ou a plataforma foi corrigida, ou nao ligou")
        return

    parasita = max(candidatos, key=os.path.getmtime)
    shutil.move(parasita, destino)
    print("[mapa] %s -> %s (%.1f MB)" % (
        os.path.basename(parasita), destino, os.path.getsize(destino) / 1e6))


env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", recuperar_mapa)
