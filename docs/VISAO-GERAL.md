# Sentinela — visão geral do projeto

Nota de entrada para quem chega ao vault. Resumo do que é o projeto; para
profundidade, seguir os links.

## O que é

Sistema de monitoramento contínuo e auditável de variáveis críticas
(temperatura, pressão diferencial, etc.) em ambientes controlados — câmaras
frias hospitalares e farmacêuticas, depósitos regulados. Pensado com os
requisitos de registro contínuo e rastreável que normas como a **RDC
15/ANVISA** exigem para esse tipo de ambiente.

A diferença central em relação a um data logger comum: cada leitura é
**gravada com prova criptográfica** (hash encadeado + assinatura digital),
não só exibida ou enviada por telemetria. Ver
[`CRIPTOGRAFIA-ECDSA.md`](CRIPTOGRAFIA-ECDSA.md) para a matemática e
[`SEGURANCA-E-CONFORMIDADE.md`](SEGURANCA-E-CONFORMIDADE.md) para o porquê
disso importar comercialmente e regulatoriamente.

## Topologia

```
sensor (4-20 mA)
  → transdutor Modbus RTU
  → COLETOR ESP32-S3-Touch-LCD-4.3B
      → tela local (dashboard, alarme, diagnóstico)
      → cartão SD (arquivo diário assinado — a prova)
      → MQTT (telemetria em tempo real — conveniência, não prova)
  → Hub Raspberry Pi (puxa arquivos por FTP, publica MQTT, encaminha por SFTP)
  → servidor (ingestão, TimescaleDB, Odoo)
```

Um hub agrega vários coletores; cada coletor tem `coletor_id` e chave ECDSA
próprios. Detalhe completo de módulos, hardware e fluxo em
[`ARQUITETURA.md`](ARQUITETURA.md).

## As duas pontas do projeto

- **Firmware do coletor** (este repositório) — C/C++ sobre ESP-IDF,
  roda na placa Waveshare ESP32-S3-Touch-LCD-4.3B. Leitura do barramento,
  detecção de alarme, interface local, gravação do arquivo assinado.
- **Servidor** (repositório `odoo_sentinela`, fora deste vault) — define o
  contrato de dados (formato do arquivo, regras de assinatura), valida o
  que chega, e integra com Odoo para cadastro, config e relatórios.

O firmware **reimplementa byte a byte** o contrato definido do lado
servidor — o critério de aceitação de qualquer arquivo gerado é sempre a
ferramenta de validação do servidor, nunca uma opinião do firmware sobre si
mesmo.

## Onde a prova mora

Duas coisas juntas, nenhuma sozinha: **hash SHA-256 encadeado** (amarra o
conteúdo, detecta alteração no meio) e **assinatura ECDSA P-256 por linha**
(atribui autoria, chave privada nunca sai do coletor). O arquivo é
**selado** ao final de cada dia (rodapé assinado) para fechar a brecha que
as duas anteriores não cobrem sozinhas — truncar linhas do fim sem deixar
rastro. Perguntas e respostas sobre esses mecanismos, incluindo os limites
reais do sistema (o que a criptografia não resolve sozinha), em
[`CRIPTOGRAFIA-FAQ.md`](CRIPTOGRAFIA-FAQ.md).

## Estado do projeto

Em desenvolvimento ativo. A cadeia sensor → tela → SD → MQTT já roda com
sinal real de hardware; assinador ECDSA e gravação do arquivo diário
assinado já implementados e testados. Peças pendentes: gatilho automático
de rollover à meia-noite, agente de configuração recebendo limiares/config
do Odoo, endurecimento da chave privada (flash encryption + secure boot).
Detalhe módulo a módulo em [`ARQUITETURA.md`](ARQUITETURA.md).
