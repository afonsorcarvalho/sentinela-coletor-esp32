"""
Poe -DUNIT_TEST no src/ do projecto durante `pio test`.

SINTOMA: `pio test -e coletor -f test_target_cripto` falha no link com
`multiple definition of 'app_main'` — o do teste e o do src/app/main.c — apesar
de o main.c ter o app_main atras de um `#if !defined(UNIT_TEST)`.

CAUSA: o PlatformIO SO define UNIT_TEST em `ConfigureTestTarget`
(platformio/builder/tools/piotest.py), que corre a partir do
`ConfigureProjectLibBuilder` — ou seja DEPOIS do script do framework. E o
builder do espidf faz `project_env = env.Clone()` (espidf.py, no fim) e compila
o src/ do projecto com essa copia, tirada antes de o UNIT_TEST la estar. O
define existe, chega tarde, e o guard do main.c nunca dispara.

O QUE ISTO FAZ: acrescenta o define ao `env` num script `pre:`, que o
builder/main.py corre na linha 167, antes do `$BUILD_SCRIPT` da linha 173.
Assim o clone do espidf ja o apanha.

So dispara no alvo `__test`, portanto um `pio run` normal continua a compilar o
app_main de producao. Quando o PlatformIO passar a definir UNIT_TEST cedo, isto
deixa de ser preciso e deve ser apagado.
"""

from SCons.Script import COMMAND_LINE_TARGETS

Import("env")

if "__test" in COMMAND_LINE_TARGETS:
    env.Append(CPPDEFINES=["UNIT_TEST"])
    print("[teste] -DUNIT_TEST posto cedo: o app_main de src/app/main.c sai do link")
