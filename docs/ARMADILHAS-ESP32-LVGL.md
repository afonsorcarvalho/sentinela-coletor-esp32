# Armadilhas — ESP32-S3 + PlatformIO/pioarduino + ESP-IDF 5.4 + LVGL 9

Coisas que custaram horas neste projeto e que **não se parecem nada com a sua causa**.
Documento portátil: copiar para o próximo projeto ESP32.

Ambiente onde foram encontradas: Windows 10, PlatformIO Core 6.1.19, pioarduino
54.03.21 (ESP-IDF 5.4.2), LVGL 9.5, placa Waveshare ESP32-S3-Touch-LCD-4.3B.

> **A regra que apanha metade delas:** uma alteração de configuração que "correu bem"
> não é uma alteração aplicada. Verificar no artefacto gerado, não no ficheiro editado.

---

## Índice por sintoma

| O que se vê | Secção |
|---|---|
| `FileNotFoundError [WinError 2]` no cmake, 11 minutos depois de começar | [1](#1) |
| Tudo compila e linka, e morre a gerar o `.bin` | [2](#2) |
| Ficheiro de 5 MB com nome estranho na raiz; `firmware.map` desactualizado | [3](#3) |
| Mudei o `sdkconfig.defaults`, o build passou, nada mudou | [4](#4) |
| A imagem do ecrã salta ou desliza periodicamente | [5](#5) |
| A cor de um elemento "preenche" de cima para baixo | [6](#6) |
| Aparece `f` (ou nada) onde devia estar um número decimal | [7](#7) |
| ~200 erros de tipos desconhecidos no FreeRTOS | [8](#8) |
| O `lv_conf.h` é ignorado em silêncio | [9](#9) |
| `ESP_ERR_INVALID_ARG` ao criar o painel I2C do touch | [10](#10) |
| Boot loop com `interrupt wdt timeout`, intermitente | [11](#11) |
| Teste de host não linka: função "não definida" mas o `.c` existe | [12](#12) |
| Abrir a porta série reinicia a placa | [13](#13) |
| Transferência binária pelo serial chega corrompida a meio | [14](#14) |
| Novo subdiretório em `src/`; o alvo ESP-IDF deixa de compilar, mas `pio test -e native` continua verde | [15](#15) |

---

<a id="1"></a>
## 1. Build lançado do Git Bash falha, e mente

**Sintoma:** ao fim de ~11 minutos, `FileNotFoundError: [WinError 2]` no `run_cmake`.
O cmake não existe no disco, mas o gestor de pacotes jura que o instalou.

**Causa:** o Git Bash exporta `MSYSTEM=MINGW64`. O `idf_tools.py` recusa-se a correr
nesse ambiente (`ERROR: MSys/Mingw is not supported`). A plataforma chama-o com
`stderr=DEVNULL` (`platform.py::_run_idf_tools_install`), portanto a mensagem
desaparece. Vê-se só `idf_tools.py installation failed`, e a seguir o Tool Manager
"instala" os pacotes do registry — que são **stubs de 1284 bytes** contendo apenas
`package.json` e `tools.json`, porque o conteúdo real viria do `idf_tools.py`. O
`.piopm` é gravado a marcar tudo como instalado.

**Correcção:** correr o build **sempre** de PowerShell ou cmd.

**Recuperar depois de cair nisto** (os pacotes ficam envenenados):
```powershell
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
foreach ($p in "tool-cmake","tool-ninja","toolchain-xtensa-esp-elf","toolchain-riscv32-esp") {
    & $pio pkg uninstall -g -t $p
}
```

**Detectar cedo:** um pacote são tem centenas de ficheiros.
```powershell
Get-ChildItem "$env:USERPROFILE\.platformio\packages\tool-cmake" -Recurse -File | Measure-Object
# são: centenas.  envenenado: 3
```

---

<a id="2"></a>
## 2. `click` ≥ 8.2 parte o esptool no último passo

**Sintoma:** compila tudo, linka, e rebenta a criar o `.bin`:
```
TypeError: ParamType.get_metavar() missing 1 required positional argument: 'ctx'
  esptool/cli_util.py:295
*** [.pio\build\<env>\bootloader.bin] Error 1
```

**Causa:** o `tool-esptoolpy` traz esptool 5.0.0, que chama `get_metavar(None)`.
O Click 8.2 acrescentou o parâmetro `ctx` a esse método.

**Correcção:** fixar `click` no venv do PlatformIO (o Core 6.1.19 aceita `>=8.0.4,<9`):
```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" -m pip install "click==8.1.8"
```
Volta se o PlatformIO se actualizar e puxar click novo.

---

<a id="3"></a>
## 3. `-Wl,-Map` corrompida: mapa do linker obsoleto em silêncio

**Sintoma:** ficheiro de vários MB na raiz do projeto com o caminho todo achatado
(`UsersFulanoDocumentosProjeto.piobuildenvfirmware.map`), e o `firmware.map`
legítimo em `.pio/build/<env>/` com poucos KB e **timestamp mais antigo que o `.elf`**.

**Causa:** [pioarduino #214](https://github.com/pioarduino/platform-espressif32/issues/214).
A flag é montada com `os.path.join()`, que em Windows dá `\`. Essa string passa pelo
CMake e é retokenizada com `shlex` em **modo POSIX**, onde `\` é escape e desaparece:
```python
shlex.split(r'-Wl,-Map=C:\Users\...\firmware.map')
# ['-Wl,-Map=C:Users...firmware.map']
```
Sobra `C:Foo`, que no Windows é caminho **relativo à unidade**, resolvido contra o
cwd — a raiz do projeto.

**Porque não é cosmético:** o mapa bom deixa de ser reescrito e passa a dar números
de consumo de flash de **outro binário**, sem avisar. É a ferramenta com que se
investiga memória, e mente exactamente quando é precisa.

**Corrigido a montante** só a partir da linha 55.x da plataforma (ESP-IDF 5.5), que
aplica `fs.to_unix_path()` antes do parse.

**Contorno que funciona** (mexer em `LINKFLAGS` do SCons **não** funciona com
`framework = espidf`, porque quem linka é o ninja e a flag já está gravada no
`build.ninja` desde o configure do CMake):
```python
# extra_scripts = pre:scripts/corrige_flag_map.py
import glob, os, shutil
Import("env")

def recuperar_mapa(source, target, env):
    raiz = env.subst("$PROJECT_DIR")
    destino = os.path.join(env.subst("$BUILD_DIR"), "firmware.map")
    cand = [c for c in glob.glob(os.path.join(raiz, "*firmware.map"))
            if os.path.basename(c) != "firmware.map"]
    if cand:
        shutil.move(max(cand, key=os.path.getmtime), destino)

env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", recuperar_mapa)
```

---

<a id="4"></a>
## 4. `sdkconfig.defaults` é ignorado assim que existe `sdkconfig.<env>`

**Sintoma:** edita-se o `sdkconfig.defaults`, o build corre e dá SUCCESS, e a
alteração **nunca chega ao hardware**. Pior: se outra coisa tiver mudado ao mesmo
tempo, atribui-se o resultado à correcção errada.

**Causa:** os defaults só são aplicados quando o `sdkconfig.<env>` ainda não existe.
Depois disso, o gerado manda.

**Correcção:** apagar o `sdkconfig.<env>` e reconstruir.

**Verificar sempre no ficheiro gerado, nunca no editado:**
```powershell
Select-String -Path sdkconfig.<env> -Pattern "^CONFIG_A_OPCAO"
```
Um `# CONFIG_X is not set` no gerado, com `CONFIG_X=y` no defaults, é a assinatura.

**Agrava-se por:** o `sdkconfig.<env>` costuma estar no `.gitignore`, portanto o
problema reaparece a quem clonar o repositório ou mudar de máquina.

---

<a id="5"></a>
## 5. Imagem que salta ou desliza: é banda de PSRAM, não desempenho

**Sintoma:** a imagem inteira move-se periodicamente, muito depressa, sem sentido
identificável.

**Causa:** painel RGB com framebuffer na PSRAM alimenta-se por uma ISR que copia
para o bounce buffer (dezenas de MB/s). Se a ISR falhar prazos, o ponteiro de linha
escorrega e a imagem desloca-se. O default `CONFIG_SPIRAM_SPEED_40M` não deixa folga.

**Como distinguir de "está lento":** contar VSYNCs. O VSYNC vem só dos timings do
painel — nada em software o pode alterar.
```c
static volatile uint32_t cont_vsync;
static bool ao_vsync(esp_lcd_panel_handle_t p,
                     const esp_lcd_rgb_panel_event_data_t *e, void *ctx) {
    cont_vsync++; return false;
}
esp_lcd_rgb_panel_event_callbacks_t cb = {.on_vsync = ao_vsync};
esp_lcd_rgb_panel_register_event_callbacks(painel, &cb, NULL);
```
Esperado = `pclk / (htotal * vtotal)`. Para 800×480 a 16 MHz com porches de 4/8/8:
`16e6 / (820 * 500) = 39.0 Hz`. **Cair abaixo disso é perda de sincronismo, não
lentidão de desenho.**

Medido neste projeto: 36–37 Hz a 40 MHz; 39,0 Hz estável a 80 MHz.

**O VSYNC sozinho não chega, e essa leitura errada custou-me um dia.** O VSYNC é
gerado pelo periférico LCD e corre livre: continua a bater 39 Hz com o DMA a
entregar os pixéis deslocados — que é exactamente a imagem a rolar. Mede o
metrónomo, não quem toca. Contar também `on_frame_buf_complete` (quadros
COMPLETOS entregues ao DMA) e olhar para a **diferença**:

```c
static volatile uint32_t cont_vsync, cont_quadro;
/* ... incrementar cada um no seu callback ... */
esp_lcd_rgb_panel_event_callbacks_t cb = {.on_vsync = ao_vsync,
                                          .on_frame_buf_complete = ao_quadro_completo};
/* desvio = quadros - vsyncs. Tem de ser 0 ACUMULADO. */
```

Os dois relógios têm de andar 1:1. Se as entregas ficarem atrás do VSYNC há
escorregamento, e é aí que a imagem começa a andar. Amostrar por janelas: ±1
isolado é um quadro a cair do lado errado da fronteira e cancela-se; o que
condena é o **acumulado**.

**Correcção, e é esta a que resolveu:** `CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y`.
O conselho anda invertido na net porque depende do modo — **sem** bounce buffer
32B é melhor ([esp-idf#11675](https://github.com/espressif/esp-idf/issues/11675)),
**com** bounce buffer a Espressif manda 64B: *"reduce the Data Cache Line Size to
32 Bytes (set to 64 Bytes when using the RGB Bounce Buffer mode)"*
([ESP-FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/peripherals/lcd.html)).
Faz sentido: a ISR de EOF copia PSRAM→bounce em blocos grandes e sequenciais, e
uma linha mais longa traz mais bytes por falha de cache. Medido neste projeto:
`desvio=-4` por janela com 32B → **0 acumulado em 83 janelas** com 64B, já sem
`RESTART_IN_VSYNC`. Uma linha de `sdkconfig.defaults`.

Pré-requisito: `CONFIG_SPIRAM_SPEED_80M=y` (o default de 40M dava 36–37 Hz).

Se persistir, pela ordem: `CONFIG_SPIRAM_XIP_FROM_PSRAM=y` (antigamente
`SPIRAM_FETCH_INSTRUCTIONS` + `SPIRAM_RODATA`) — recomendação explícita da doc
para o modo bounce, e também imuniza contra o drift durante escritas à flash
(NVS/Wi-Fi/OTA); `CONFIG_COMPILER_OPTIMIZATION_PERF`; bounce buffer maior, **mas
não além de `LARGURA * 20`** — 64 KB de SRAM é o tecto praticável com Wi-Fi
ligado (num projecto irmão, `* 40` esfomeou a heap interna e o `xTaskCreate` do
MQTT/AsyncTCP passou a devolver `pdFAIL`); por fim baixar o `pclk_hz` de 16 para
12 MHz (~39 → ~29 fps).

**`CONFIG_LCD_RGB_RESTART_IN_VSYNC` é rede de segurança, não correcção.** A
própria Espressif marca-o *"not recommended"* e avisa que baixa o frame rate.
Pior: reinicia o GDMA a cada VBlank, portanto **mascara a métrica do desvio** —
desligar antes de dar um problema destes por resolvido.

**`CONFIG_LCD_RGB_ISR_IRAM_SAFE` não serve para isto.** Não dá largura de banda
nenhuma: serve para o LCD sobreviver com a cache desligada, e no modo bounce a
ISR tem de ler a PSRAM pela cache de qualquer maneira. Em troca obriga TODOS os
callbacks a estar em IRAM, e o driver recusa-se a registá-los com
`ESP_ERR_INVALID_ARG` → `ESP_ERROR_CHECK` → `abort()` → **boot loop**, com um
backtrace que atravessa o LVGL só porque é de lá que o registo é chamado
([esp-bsp#515](https://github.com/espressif/esp-bsp/issues/515)).

**Normalizar a métrica pelo tempo real decorrido**, não pela janela nominal: uma
tarefa de prioridade baixa atrasa-se, e assumir 1000 ms infla a taxa e faz parecer
que o painel acelerou.

---

<a id="6"></a>
## 6. Cor que "preenche" de cima para baixo: falta um framebuffer

**Sintoma:** ao mudar a cor de um elemento, vê-se a mudança a descer pelo ecrã.

**Causa:** um só framebuffer. O LVGL escreve na mesma memória de onde o painel está
a ler. Vê-se literalmente a varredura do redesenho. É estrutural, não é carga.

**Correcção:** dois framebuffers e render directo.
```c
.num_fbs = 2,   /* na esp_lcd_rgb_panel_config_t */

void *fb0, *fb1;
esp_lcd_rgb_panel_get_frame_buffer(painel, 2, &fb0, &fb1);
lv_display_set_buffers(disp, fb0, fb1, LARGURA * ALTURA * 2,
                       LV_DISPLAY_RENDER_MODE_DIRECT);

static void descarregar(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    if (lv_display_flush_is_last(d))          /* só na última área do quadro */
        esp_lcd_panel_draw_bitmap(painel, 0, 0, LARGURA, ALTURA, px);
    lv_display_flush_ready(d);
}
```
Funciona **com** bounce buffers: o driver troca o buffer activo no limite do quadro
(`bb_fb_index = cur_fb_index`). Em modo directo o LVGL passa o **início do buffer**
em `px_map`, e o `draw_bitmap` reconhece o ponteiro como um dos framebuffers e só
troca o índice, sem copiar.

Custa 2 × largura × altura × 2 bytes de PSRAM, e devolve a SRAM interna dos buffers
parciais.

---

<a id="7"></a>
## 7. `%f` desaparece: `lv_snprintf` não é a `snprintf`

**Sintoma:** onde devia estar `-18.4` aparece só `f`.

**Causa:** `lv_label_set_text_fmt` passa por `lv_snprintf`, implementação própria do
LVGL, que compila o suporte a vírgula flutuante **fora** quando `LV_USE_FLOAT` é 0 —
o default:
```c
#define PRINTF_DISABLE_SUPPORT_FLOAT (!LV_USE_FLOAT)
```
O especificador é consumido e sobra o `f` literal.

**Correcção** (local, sem mexer em config global):
```c
char v[24];
snprintf(v, sizeof v, "%.1f", valor);   /* snprintf da libc */
lv_label_set_text(rotulo, v);
```

**A pista que denuncia:** dois rótulos lado a lado, um certo e outro errado, sendo a
única diferença qual `snprintf` usam. Se um `%d` funciona e um `%f` não, é isto.

---

<a id="8"></a>
## 8. Ordem dos includes do FreeRTOS

**Sintoma:** ~200 erros de tipos desconhecidos, nenhum a apontar para a causa.

**Causa:** `#include "freertos/semphr.h"` **antes** de `"freertos/FreeRTOS.h"`.
O IDF tem um `#error` explícito contra isso, mas o resto cascateia e enterra-o.

**Correcção:** `FreeRTOS.h` primeiro, sempre. Formatadores que ordenam includes
alfabeticamente reintroduzem isto — vigiar.

---

<a id="9"></a>
## 9. LVGL 9 como componente IDF ignora o `lv_conf.h`

**Sintoma:** edita-se o `lv_conf.h` e nada muda.

**Causa:** o componente LVGL do ESP-IDF liga `CONFIG_LV_CONF_SKIP=y` por default.

**Correcção:** definir `LV_CONF_PATH` no `CMakeLists.txt` da raiz — tem prioridade
sobre o skip. Deixar comentário, porque o sintoma é silêncio.

Relacionado: LVGL 9 **não entra por `lib_deps`** do PlatformIO. Traz integração
própria de IDF (Kconfig + `esp.cmake`) e só funciona como componente gerido, via
`idf_component.yml`. Nesse caso o glob do `src/CMakeLists.txt` tem de ser `*.c` e não
`*.*`, senão o CMake tenta compilar o próprio `idf_component.yml`.

---

<a id="10"></a>
## 10. `esp_lcd_touch_gt911` moderno exige o driver I2C novo

**Sintoma:**
```
E lcd_panel.io.i2c: esp_lcd_new_panel_io_i2c_v1(60): scl_speed_hz is not need to set in legacy i2c_lcd driver
ESP_ERROR_CHECK failed: esp_err_t 0x102 (ESP_ERR_INVALID_ARG)
```

**Causa:** a versão do registry (1.2.x) é para `driver/i2c_master.h`. O macro
`ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG()` preenche `scl_speed_hz`, e o
`esp_lcd_new_panel_io_i2c` legado rejeita-o em runtime.

**Correcção:** usar `i2c_new_master_bus`, não `driver/i2c.h`. Os demos dos
fabricantes costumam trazer uma cópia antiga do componente — não copiar essa parte.

**Bónus GT911:** o endereço I2C é escolhido pelo nível do pino **INT** durante a
subida do **RST**. INT em 0 → `0x5D`; INT em 1 → `0x14`. Logo o INT só pode virar
entrada de interrupção **depois** do reset.

---

<a id="11"></a>
## 11. Rajada de trabalho na UI dispara o interrupt watchdog

**Sintoma:** boot loop intermitente com `interrupt wdt timeout`. Sobrevive a alguns
boots por sorte de temporização, o que leva a atribuí-lo a azar.

**Causa:** o painel RGB já ocupa a CPU0 com a ISR do bounce buffer. Basta uma
operação O(N²) na UI — por exemplo reconstruir a grade uma vez por sensor registado,
criando e destruindo centenas de objectos numa rajada — para segurar a CPU além do
limite.

**Correcção:** coalescer. Marcar sujo e reconstruir **uma vez** no ciclo do LVGL,
em vez de reconstruir por item.

**Diagnosticar:** decodificar o backtrace e ver o que está em cada core. Se a Core 0
estiver no `lcd_rgb_panel_fill_bounce_buffer` e a Core 1 a criar objectos, é isto.

---

<a id="12"></a>
## 12. `env:native` não compila `src/` nos testes

**Sintoma:** teste de host não linka, dizendo que a função não existe, apesar de o
`.c` estar em `src/`.

**Causa:** `test_build_src` é `false` por default. (É também por isso que um teste
de bootstrap passa apesar de o `main.c` incluir cabeçalhos do FreeRTOS.)

**Correcção:** ligar **e** restringir. Ligar sozinho faz o PlatformIO tentar compilar
todo o `src/`, incluindo código do IDF que não existe no host:
```ini
[env:native]
platform = native
test_build_src = yes
build_src_filter = +<caminho/modulo_puro.c>
```
Acrescentar cada novo módulo puro ao filtro. Deixar comentário, senão o próximo
liga `test_build_src` sozinho e parte tudo.

---

<a id="13"></a>
## 13. Abrir a porta com pyserial reinicia a placa

**Sintoma:** um script Python que fala com a placa lê sempre estado de arranque.
No caso da captura de ecrã, o PNG saía com o dashboard **vazio** — a barra e o
rodapé lá, a área de conteúdo sem um único tile — e nada no log a dizer porquê.

**Causa:** no USB Serial/JTAG nativo do ESP32-S3 não há UART, mas o CDC continua
a expor DTR e RTS, e o silício liga-os a **EN** e **GPIO0** (é assim que o
esptool reinicia a placa sem lhe tocar). A `pyserial` activa os dois ao abrir a
porta, portanto `serial.Serial("COM9")` é um reset.

**Correcção:** desligar antes de abrir — só funciona com o construtor vazio, o
`serial.Serial(porta, ...)` já abre.
```python
s = serial.Serial()
s.port, s.baudrate, s.timeout = "COM9", 115200, 30
s.dtr = False
s.rts = False
s.open()
```

**Confirmar:** ler o uptime dos logs (`I (12345)`) em aberturas sucessivas. Com
DTR/RTS activos fica preso em ~3 s; desligados sobe (3151 → 6151 → 10297).

**Relacionado:** com a porta fechada, o driver do USB Serial/JTAG guarda o que
os `printf` escrevem até encher o `tx_buffer_size` e descarta o resto. Ao ligar,
o host recebe primeiro esse **atraso** — linhas de há minutos, com timestamps
antigos, que parecem um reset e não são. Quem faz parsing tem de saltar linhas
até ao seu cabeçalho, nunca assumir que a primeira linha é a resposta.

---

<a id="14"></a>
## 14. Binário pelo serial: quem estraga é o log, e estraga sempre

**Sintoma:** transferência binária longa (aqui 768 000 bytes de framebuffer)
chega com o CRC errado. Não de vez em quando — quase sempre.

**Causa:** o serial não é de quem transmite. Qualquer tarefa que escreva um byte
durante a transferência entra **no meio** do binário: o driver do USB
Serial/JTAG tem um único ring buffer de TX e escritas de tarefas diferentes
intercalam-se em qualquer fronteira. Um log periódico de 1 em 1 s cai *sempre*
dentro de uma janela de ~1 s. O CRC apanha, mas então falham todas.

**Correcção:** filtro global de log durante a transferência. Cobre todo o
`ESP_LOGx` que existe e o que alguém acrescentar depois — que é o que uma flag
consultada em cada sítio de log nunca consegue, porque esquece sempre o próximo.
```c
static vprintf_like_t log_anterior;
static volatile bool a_transmitir;

static int filtro_log(const char *fmt, va_list ap) {
    if (a_transmitir) return 0;
    return log_anterior(fmt, ap);
}
/* no arranque: */ log_anterior = esp_log_set_vprintf(filtro_log);
```

**O que o filtro NÃO cobre**, e tem de ser tratado à mão:
- `printf()` directo — não passa pelo `esp_log`. Passar esses sítios a `ESP_LOGx`.
- LVGL com `LV_LOG_PRINTF 1` — também é `printf`. Fica calado a nível `WARN`
  (o default) num sistema saudável; se começar a avisar, o caminho é
  `LV_LOG_PRINTF 0` + `lv_log_register_print_cb()` a encaminhar para `ESP_LOGx`.
- `esp_log_level_set(..., NONE)` **não serve como alternativa**: só cala o
  `esp_log`, e é exactamente o que o filtro já faz, sem apanhar mais nada.

**Ligar a flag antes da cópia do buffer**, não antes da primeira escrita: dá
tempo a um log já a meio da escrita para acabar antes do cabeçalho sair.

**Medido nesta placa:** 768 000 bytes em 1,10–1,19 s (~670 KB/s) em Windows 10,
18 capturas seguidas, CRC certo nas 18.

---

<a id="15"></a>
## 15. Novo `src/` de topo tapa um header do ESP-IDF, e só o alvo vê

**Sintoma:** `pio test -e native` fica todo verde — 117/117, sem avisos — e três
rondas de revisão passam por cima disto, mas `pio run -e coletor` falha a
compilar `sae.c` do `wpa_supplicant` com `did you mean 'sha256_hex'`.

**Causa:** `-Isrc` vivia em `[env]`, a secção que o PlatformIO herda para
**todas** as environments, incluindo `[env:coletor]` (`framework = espidf`).
Isso põe `-Isrc` na linha de comando de toda unidade de compilação do
ESP-IDF, não só das nossas. `src/crypto/sha256.h` (novo neste lote) e
`wpa_supplicant`'s `crypto/sha256.h` têm o mesmo caminho relativo
(`crypto/sha256.h`) — com `-Isrc` à frente do include path do próprio
componente, o nosso ganha, e os 23 ficheiros do `wpa_supplicant` que esperam
a API deles (`sha256_prf`, `sha256_vector`, ...) recebem a nossa em vez
disso.

**Por que o host suite não vê isto:** `env:native` não usa o ESP-IDF — não
há `wpa_supplicant` no host, não há colisão para ver. O contrato que os
testes de host verificam (bytes do ficheiro assinado) é ortogonal ao
include path do alvo. Um módulo puro novo em `src/` pode ser
byte-perfeito contra o Python de referência e ainda assim partir o único
build que importa gravar na placa.

**Correcção:** `-Isrc` só em `[env:native]`, nunca em `[env]`. O alvo já
recebe `src/` pelo `INCLUDE_DIRS "."` do `src/CMakeLists.txt` — não precisa
da flag do PlatformIO.
```ini
[env]
build_flags = -std=gnu11        ; sem -Isrc aqui

[env:native]
build_flags = ${env.build_flags} -Isrc -DUNITY_INCLUDE_DOUBLE
```

**Daqui para a frente:** `pio run -e coletor` é gate de merge sempre que um
lote acrescenta um subdiretório de topo novo em `src/` — ver `TODO.md`.

---

## Específico da Waveshare ESP32-S3-Touch-LCD-4.3B

- **A wiki mistura dois modelos.** Os 21 MHz de PCLK e o benchmark de 26/41 fps são
  do painel **1024×600**. O 800×480 usa **16 MHz** — está no `#if
  ESP_PANEL_USE_1024_600_LCD` do demo oficial. Tirar timings do demo, não do
  datasheet do painel nem do texto da wiki.
- **`USB_SEL` não existe no modelo "B".** O texto da wiki que o cita é do modelo sem
  "B", cuja pinagem difere.
- **RS-485 está em GPIO43/44**, que são os pinos default da UART0 — e trocados. O
  console tem de ir para USB Serial/JTAG, senão todo `printf` de debug vira lixo no
  barramento. O Modbus fica noutra UART remapeada.
- **SD_CS não é GPIO**, é EXIO4 do expansor CH422G, por I2C. O driver SPI vai com
  `spics_io_num = -1` e o CS é batido por I2C — cada transacção carrega latência de
  I2C.
- **O CH422G põe os oito IO em saída de uma vez** (`0x24 <- 0x01`). Enquanto o LCD
  estiver ligado não se lêem as entradas digitais isoladas sem alternar o modo.
- **`monitor_speed` é decorativo** com USB Serial/JTAG nativo: não há UART, o baud é
  ignorado.
