# Como compilar

```powershell
# Sempre no PowerShell ou cmd — NUNCA no Git Bash / MSYS. Ver armadilha abaixo.
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor              # build
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor -t upload    # grava
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" device monitor              # console
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" test -e native              # testes de host
```

`pio test -e native` pode correr no Git Bash — não usa a toolchain do IDF.

## Estado conhecido do ambiente (2026-07-27)

| | |
|---|---|
| PlatformIO Core | 6.1.19 (`~/.platformio/penv`) |
| Plataforma | pioarduino 54.3.21 → ESP-IDF 5.4.2 |
| `click` no penv | **fixado em 8.1.8** — ver abaixo |
| Placa | COM9 (USB Serial/JTAG nativo) |

Build verificado no hardware: `[coletor] vivo` a cada segundo e
`esp_psram: SPI SRAM memory test OK`.

## Armadilha: `click` >= 8.2 quebra o esptool

O `tool-esptoolpy` traz esptool 5.0.0, que chama `self.type.get_metavar(None)`.
O Click 8.2 acrescentou o parâmetro `ctx` a esse método. Com click 8.3.3 o build
compila e linka tudo e só morre no fim, ao gerar o `.bin`:

```
TypeError: ParamType.get_metavar() missing 1 required positional argument: 'ctx'
  esptool/cli_util.py:295
*** [.pio\build\coletor\bootloader.bin] Error 1
```

Correção (PlatformIO 6.1.19 aceita `click>=8.0.4,<9`, então não quebra o pio):

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" -m pip install "click==8.1.8"
```

Se um dia o PlatformIO se atualizar e voltar a puxar click >= 8.2, o sintoma
volta. A alternativa definitiva é subir o `tool-esptoolpy` para uma versão
compatível com o click novo.

## Armadilha: nunca rodar o build no Git Bash

`pio run -e coletor` chamado de dentro do Git Bash **falha, e falha mentindo**.

O que acontece: o Git Bash exporta `MSYSTEM=MINGW64`. O `idf_tools.py` (que a
plataforma pioarduino usa para baixar cmake, ninja e a toolchain xtensa) recusa-se
a rodar nesse ambiente:

```
ERROR: MSys/Mingw is not supported. Please follow the getting started guide...
```

A plataforma chama o `idf_tools.py` com `stderr=DEVNULL` (`platform.py::_run_idf_tools_install`),
então essa mensagem **nunca aparece**. O que se vê é só `idf_tools.py installation failed`,
e logo a seguir o Tool Manager "instalando" os pacotes do registry pioarduino — que são
**stubs de 1284 bytes contendo só `package.json` e `tools.json`**, porque o conteúdo real
viria do `idf_tools.py`. O PlatformIO grava o `.piopm` marcando tudo como instalado.

O sintoma só aparece ~11 minutos depois, e não se parece nada com a causa:

```
FileNotFoundError: [WinError 2] O sistema não pode encontrar o arquivo especificado
  ... espidf.py:552 run_cmake(...)
```

Ou seja: cmake não existe no disco, mas o gestor de pacotes jura que instalou.

**Se já caiu nisto**, os pacotes ficam envenenados (marcados como instalados, vazios).
Limpar e refazer **no PowerShell**:

```powershell
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
foreach ($p in "tool-cmake","tool-ninja","toolchain-xtensa-esp-elf","toolchain-riscv32-esp") {
    & $pio pkg uninstall -g -t $p
}
& $pio run -e coletor
```

Como confirmar que um pacote está são: tem de ter binário, não 3 ficheiros.

```powershell
Get-ChildItem "$env:USERPROFILE\.platformio\packages\tool-cmake" -Recurse -File | Measure-Object
# são: centenas de ficheiros.  envenenado: 3 (.piopm, package.json, tools.json)
```
