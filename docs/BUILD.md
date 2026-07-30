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

## Testes que correm no alvo (`test/test_target_*`)

```powershell
pio test -e coletor -f test_target_cripto  --upload-port COM9 --test-port COM9 --no-reset -v
pio test -e coletor -f test_target_arquivo --upload-port COM9 --test-port COM9 --no-reset -v
```

Nada a acrescentar ao `platformio.ini` para um teste de alvo novo: o
`test_ignore` de `[env:coletor]` lista os testes de *host*, e `[env:native]` já
ignora `test_target_*`. Um diretório `test/test_target_<nome>/` basta.

Foram precisas **quatro** coisas para o primeiro deles (T7) correr. Nenhuma é
opcional, e cada uma falha de maneira diferente:

1. **`test_build_src = yes` em `[env:coletor]`.** Sem isto o `src/` não entra no
   link e o teste morre com `undefined reference to assinador_iniciar` — o
   builder do espidf só compila o src do projecto quando a opção está ligada.
2. **O `app_main` de `src/app/main.c` atrás de `#if !defined(UNIT_TEST)`**,
   senão colide com o do teste (`multiple definition of 'app_main'`).
3. **`scripts/define_unit_test.py` (`pre:`)**, porque o PlatformIO só define
   `UNIT_TEST` *depois* de o builder do espidf clonar o env — o guard do ponto 2
   nunca dispararia sozinho. O script põe o define cedo, e só no alvo `__test`.
4. **`--no-reset` + `monitor_rts = 0` / `monitor_dtr = 0`**, e uma espera fixa
   de 12 s no início do `app_main` do teste. É a [armadilha 13](ARMADILHAS-ESP32-LVGL.md#13-abrir-a-porta-com-pyserial-reinicia-a-placa):
   abrir a porta com DTR/RTS activos reinicia a placa, e o leitor de testes do
   PlatformIO morre com `ClearCommError failed (PermissionError(13, ...))`. Com
   `--no-reset` não há reinício — mas então o Unity já teria acabado antes de
   alguém estar a ouvir, e a saída ia para o lixo; daí a espera.
   **Não trocar por `usb_serial_jtag_is_connected()`**: começa em `true` e
   depois só reporta se há um *host USB* enumerado, não se alguma aplicação
   abriu o CDC. Foi tentado — passa de imediato e o `pio test` fica pendurado,
   que é exactamente o que a espera evita. O comentário no teste explica.

Um teste que toque no **cartão SD** precisa de mais duas, descobertas na T8:

5. **`ui_iniciar()` antes de `armazenamento_montar_sd()`.** O CS do cartão é o
   EXIO4 do CH422G, e quem cria o barramento I2C e o expansor é a UI (está dito
   em `sd.h`). Sem isso a montagem falha e a suite inteira não abre um ficheiro.
6. **Correr a suite numa tarefa própria, não no `app_main`.** A tarefa do
   `app_main` tem `CONFIG_ESP_MAIN_TASK_STACK_SIZE` = 3584 bytes e só o
   assinador pede ~3250 — a suite estoura a pilha antes de falhar um assert, e
   o sintoma é um reinício, não um teste vermelho. O `test_target_arquivo` cria
   uma tarefa `"coleta"` de 8192 e aproveita para **medir** lá o
   `uxTaskGetStackHighWaterMark` (linha `===PILHA===`), que é o número que
   justifica o tamanho da pilha da coleta de verdade.

O `-v` **é preciso para ver o que a placa imprime** (`printf`): sem ele o
`pio test` só mostra o veredicto de cada teste.

`pio test` **não mostra o offset de gravação**, nem com `-v`. Para o conferir,
gravar à parte com `pio run -e coletor -t upload` e ler a linha `Wrote ... at
0x00020000`.

### A verificação cruzada com o Python — o que os testes de alvo não apanham

O assinador tem de assinar o SHA-256 dos **64 caracteres ASCII** do hash em hex,
não dos 32 bytes que eles representam (é o que `contrato/identidade.py` faz:
`assinar(chave, hash_hex.encode())`). Assinar os bytes crus dá uma assinatura
**perfeitamente bem formada** que o servidor recusa. Isto foi medido: com essa
mutação, todos os testes de Unity ficavam verdes.

Hoje há duas redes por baixo disso, e são precisas as duas:

- `test_assinatura_verifica_contra_a_publica_exportada` re-deriva o digest
  dentro do próprio teste e verifica com a pública tirada do PEM. Apanha a
  mutação **no aparelho**.
- A verificação cruzada com o Python real, abaixo. Um mal-entendido *partilhado*
  entre o firmware e o teste (sobre a codificação DER, por exemplo) sobrevive ao
  teste de alvo e só morre aqui.

Correr o teste com `-v`, copiar o bloco entre `===XCHECK-INICIO===` e
`===XCHECK-FIM===` (traz `HASH`, `SIG`, `FP` e o `PEM`), e na Pi do hub:

```bash
ssh hub 'cd ~/odoo_sentinela && .venv/bin/python - <<PY
import base64, hashlib
from cryptography.hazmat.primitives import serialization
from cryptography.exceptions import InvalidSignature
from contrato.identidade import verificar_assinatura

HASH = "...";  SIG = "...";  PEM = b"""-----BEGIN PUBLIC KEY-----\n...\n-----END PUBLIC KEY-----\n"""
pub = serialization.load_pem_public_key(PEM)
sig = base64.b64decode(SIG)

verificar_assinatura(pub, sig, HASH.encode())          # tem de PASSAR
try:
    verificar_assinatura(pub, sig, bytes.fromhex(HASH))  # tem de FALHAR
    print("ERRO GRAVE: verificou sobre os bytes crus")
except InvalidSignature:
    print("rejeita os 32 bytes crus, como esperado")

der = pub.public_bytes(serialization.Encoding.DER,
                       serialization.PublicFormat.SubjectPublicKeyInfo)
d = hashlib.sha256(der).hexdigest().upper()
print(":".join(d[i:i+2] for i in range(0, len(d), 2)))   # == FP da placa
PY'
```

**A metade negativa não é opcional.** Um teste que só confirma que a assinatura
verifica sobre `hash_hex.encode()` passaria também num assinador que assinasse
as duas coisas; é o `InvalidSignature` sobre `bytes.fromhex(hash)` que dá
significado ao outro.

### O `arquivo.c` também corre no host — e é lá que os bugs aparecem

`pio test -e native -f test_arquivo_cauda`, 16 testes, ~4 segundos.

A T8 entregou o `arquivo.c` testado só no alvo. Duas rondas de revisão
encontraram **quatro defeitos críticos**, e a lição não foi nenhum deles em
particular: foi que **todos eram reproduzíveis no host em segundos** e nenhum
precisava de placa. A reparação de cauda é uma máquina de estados sobre
*texto*; o SPI e o FatFS estão por baixo dela, não dentro.

O quarto é o mais instrutivo, porque nasceu de uma correcção anterior: o
rejeitar-`\r` que foi acrescentado para o **corpo** (onde o `\r` se cola ao
campo `sig` e o servidor recusa a linha) corria antes do ramo do **cabeçalho**,
onde o `\r` é inofensivo — está dentro da região hasheada dos dois lados. Um
`\r` num campo de config que ninguém valida (`firmware_version`,
`timezone_offset`, o fingerprint) apagava assim um dia inteiro de leituras
assinadas, a cada reabertura, e `arquivo_abrir` devolvia `0`. Daí a regra que
o módulo passou a seguir: **nunca apagar um ficheiro que não se consegue provar
que não vale nada** — um `.parcial` ilegível vai para `<nome>.corrompido`, não
para debaixo de um `fopen(..., "wb")`.

Três coisas tornam isso possível, e estão no `[env:native]`:

- `-Itest/stubs_host` — um `esp_log.h` de mentira.
- `-DSD_PONTO_MONTAGEM=\"./sdcard_teste\"` — o `arquivo.c` monta caminhos a
  partir disto, e `/sdcard` não existe no host. O `sd.h` põe o `#define` atrás
  de um `#ifndef` só por isto.
- `test/stubs_host/host_posix.h` — o CRT da Microsoft não tem `fsync`
  (`_commit` é o equivalente exacto). Fica atrás de `#ifdef _WIN32` e **não**
  em `build_flags`, senão o `env:native` inteiro ficava preso ao Windows.

O `arquivo.c` **não** entra no `build_src_filter`: o filtro vale para todos os
testes do env, e os outros doze não têm como resolver os `assinador_*`. O
`test_arquivo_cauda` faz `#include` do `.c` directamente, o que mantém os stubs
na mesma unidade de compilação e não toca em mais nada.

### O arquivo selado contra o `ingestao/validador.py` real (T8)

Os testes de Unity da T8 **passam todos num arquivo que o servidor recusa** — foi medido com duas mutações, as duas com 6/6 verde:

| mutação | veredicto do validador |
|---|---|
| semente da cadeia tirada do cabeçalho **já com** a linha `# hdr_sig:` | `invalido — cadeia/sig quebrada na linha seq=1` |
| `arquivo_registrar_linha` assina o hash **anterior** em vez do da linha | `invalido — cadeia/sig quebrada na linha seq=1` |

Ou seja: nenhum teste local prova o formato. **O critério de aceitação é o
Python real, e só ele.**

Dois testes selam arquivos à parte (data `2026-07-28`, fora da sequência dos
cinco) e despejam-nos na serial: `test_despeja_arquivo_selado_para_o_validador`
um de **leituras com três linhas** entre `===ARQUIVO-INICIO===`/`-FIM===`, e
`test_alarmes_sem_eventos_sela_na_mesma` um de **alarmes com zero eventos**
entre `===ALARMES-INICIO===/-FIM===` — o caso que o contrato exige todo dia como
prova positiva de monitoramento, e cujo `hash_final` é a própria semente. A
pública sai entre `===PEM-INICIO===`/`===PEM-FIM===`. Reconstruir na Pi e
validar:

```bash
# O console do IDF traduz '\n' -> '\r\n': tirar os CR ao reconstruir. Se sobrar
# algum, a própria cadeia de hash acusa — não há como o erro passar despercebido.
scp arquivo.txt coletor.pem hub:~/t8_coletor/
ssh hub 'cd ~/odoo_sentinela && .venv/bin/python - <<PY
from pathlib import Path
from ingestao import registro_coletores, validador
b = Path.home() / "t8_coletor"
registro_coletores.registrar_coletor(b/"registro.json", "COL-TEST-01",
                                     (b/"coletor.pem").read_text())
r = validador.validar_arquivo(b/"arquivo.txt", b/"registro.json")
print(r.status_validacao, r.motivo_rejeicao, r.total_linhas)
PY'
```

Resultado em 2026-07-29, com a chave da placa de bancada e o mesmo registo para
os dois arquivos, fingerprint `FC:61:76:0D:…:0B:CE`:

```
--- leituras ---  status_validacao: valido   motivo: None   total_linhas: 3
--- alarmes  ---  status_validacao: valido   motivo: None   total_linhas: 0
```

O registo é o caminho **JSON local** do `registro_coletores` — não precisa de
Odoo nenhum para esta verificação.

## Dependências: componentes geridos do IDF, não `lib_deps`

LVGL e `esp_lcd_touch_gt911` estão em **`src/idf_component.yml`**, não em
`lib_deps` do `platformio.ini`. O `src/` é o componente `main` do IDF, e o
PlatformIO corre o component manager (o venv `~/.platformio/penv/.espidf-5.4.2`
já traz o `idf-component-manager`). Consequências:

- `managed_components/` é gerado — está no `.gitignore`. O `dependencies.lock`
  **é versionado**.
- `src/CMakeLists.txt` glob só `*.c`: com `*.*` o CMake tentava compilar o
  próprio `idf_component.yml`.
- O `lv_conf.h` fica na **raiz** e é apontado por `LV_CONF_PATH`, definido no
  `CMakeLists.txt` da raiz. Sem isso o componente LVGL ignora o ficheiro:
  o Kconfig dele liga `CONFIG_LV_CONF_SKIP=y` por default, e só `LV_CONF_PATH`
  tem prioridade sobre esse skip (`lvgl/src/lv_conf_internal.h`).

## Armadilha: `esp_lcd_touch_gt911` 1.2.x exige o driver I2C novo

A versão do registry (1.2.0) já é para `driver/i2c_master.h`. O macro
`ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG()` preenche `scl_speed_hz`, e o
`esp_lcd_new_panel_io_i2c` legado rejeita isso em runtime:

```
E (1176) lcd_panel.io.i2c: esp_lcd_new_panel_io_i2c_v1(60): scl_speed_hz is not need to set in legacy i2c_lcd driver
ESP_ERROR_CHECK failed: esp_err_t 0x102 (ESP_ERR_INVALID_ARG)
```

O demo da Waveshare usa `driver/i2c.h` (legado) porque traz uma cópia antiga do
componente. Não copiar essa parte — usar `i2c_new_master_bus`.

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
