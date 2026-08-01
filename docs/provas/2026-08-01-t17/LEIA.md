# T17 — criterio de aceitacao cumprido, 2026-08-01

O que estes arquivos sao: um dia selado pelo LACO DE PRODUCAO da placa
`COL-ESP32-01`, com o N4AIB16 no barramento RS-485, **baixado pelo servidor
FTP do proprio coletor** e aceito pelo `ingestao/validador.py` real do hub.

```
--- leituras ---  status: valido  motivo: None  linhas: 122
--- alarmes  ---  status: valido  motivo: None  linhas: 0
```

As 122 linhas tem estado `ok` — sao leituras de transdutor, nao
`sensor_offline`:

```
1|2026-08-01T03:11:50-03:00|SNR-ESP32-01|temperatura|73.095|C|modbus_rtu|ok
2|2026-08-01T03:11:50-03:00|SNR-ESP32-02|pressao_diferencial|5.505|Pa|modbus_rtu|ok
```

O arquivo de alarmes com ZERO linhas tambem valida, e e de proposito: e a prova
positiva de monitorizacao que o contrato exige todos os dias — alguem estava
olhando e nao teve nada a relatar.

`col01.pem` e a chave publica desta placa, extraida pela serial no mesmo
arranque. Esta registrada no `registro.json` do hub e no Odoo
(`sensor_monitor.coletor` id 884, base `sentinela`), fingerprint
`C0:6C:D0:85:2E:C9:ED:BE:...`.

Para reconferir:

```
python3 -c "
import sys; sys.path.insert(0,'.')
from ingestao.validador import validar_arquivo
print(validar_arquivo('<arquivo>.txt', '<registro>.json').status_validacao)"
```

**Ressalva honesta:** sao 5 minutos de coleta, selados a forca pelo andaime de
bancada (`COLETA_SELAGEM_FORCADA_S`), nao um dia de 24 h. Um dia inteiro e
melhor prova e esta na fila.
