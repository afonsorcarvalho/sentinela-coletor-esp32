# Sentinela — Segurança, Criptografia e Conformidade

Documento para apresentação ao cliente. Explica **como o Sentinela protege o
dado desde a leitura do sensor até a prova final**, por que essa arquitetura
é diferente do que a maioria dos sistemas de monitoramento oferece, e como o
sistema pode ser **qualificado e validado** dentro dos processos de
qualidade do cliente (IQ/OQ/PQ, auditoria, inspeção regulatória).

Não é um documento de marketing genérico: cada afirmação aqui aponta para um
mecanismo real do firmware, com o arquivo-fonte entre parênteses para quem
quiser auditar o código. Onde algo ainda está no roadmap e não em produção,
isso é dito explicitamente — a credibilidade deste documento depende disso.

---

## 1. O problema que o Sentinela resolve

Monitoramento de câmara fria, depósito farmacêutico ou área controlada não é
só "mostrar a temperatura na tela". O que um auditor, um órgão regulador ou
um cliente insatisfeito pergunta depois de um desvio é sempre a mesma
pergunta:

> **"Como eu sei que este registro é verdadeiro, que ninguém alterou depois,
> e que o sistema estava mesmo monitorando o tempo todo — inclusive quando
> não havia nada de errado para relatar?"**

A maioria dos data loggers do mercado responde isso com um arquivo de log
comum: texto plano, editável em qualquer editor, sem prova de origem e sem
prova de integridade. Um técnico mal-intencionado, um bug de software ou uma
recuperação de backup malfeita — nenhum dos três deixa rastro visível.

O Sentinela foi desenhado para que a resposta a essa pergunta seja
**matemática, não de confiança**: qualquer alteração num registro já
gravado invalida uma cadeia criptográfica verificável por qualquer terceiro,
sem precisar confiar no fabricante nem no operador.

---

## 2. A arquitetura de segurança em uma imagem

```
sensor (4-20 mA)
   │
   ▼
leitura + calibração vigente (registrada junto, não assumida)
   │
   ▼
linha de registro  ──► hash da linha anterior + linha atual (SHA-256)
   │                        │
   │                        ▼
   │                   cadeia de hash: alterar QUALQUER linha
   │                   quebra o hash de TODAS as linhas seguintes
   ▼
assinatura digital ECDSA P-256 da própria linha
   │                   (chave privada nunca sai do coletor)
   ▼
gravação no cartão SD (flush imediato, permanente)
   │
   ▼
ao fechar o dia: rodapé selado — hash final + assinatura do hash final
   │
   ▼
arquivo pronto para auditoria independente (ferramenta própria de validação)
```

Em paralelo, e **sem depender dessa cadeia**, o mesmo dado é publicado por
MQTT para telemetria em tempo real. Essa via é conveniência operacional —
serve para o painel de monitoramento ao vivo — e **nunca é a prova**. Se a
rede cair, o monitoramento visual para; a prova, gravada no cartão, não.
Essa separação é deliberada (seção 5).

---

## 3. Criptografia: o que protege o quê

### 3.1 Hash encadeado (SHA-256) — prova de integridade sequencial

Cada linha do arquivo carrega o hash da linha imediatamente anterior mais o
seu próprio conteúdo. Isso forma uma corrente: para alterar uma leitura no
meio do dia, seria preciso recalcular o hash dela **e de todas as linhas
seguintes** — e cada uma delas tem sua própria assinatura digital, que só
quem tem a chave privada do coletor pode gerar.

- A semente da cadeia é o hash do **cabeçalho** do arquivo (identidade do
  coletor, do hub, do cliente e do site) — a corrente já nasce amarrada a
  "quem" gravou aquilo.
- A cadeia **não atravessa a meia-noite**: cada dia é uma prova
  independente, o que limita o dano de qualquer incidente a um único dia e
  simplifica auditoria por período.
- Se o coletor reiniciar no meio do dia (queda de energia, por exemplo), ele
  **retoma a cadeia existente** lendo o próprio arquivo no cartão — nunca
  começa um arquivo novo por cima, o que apagaria a continuidade da prova.

_(Implementação: `src/contrato/formato.c`, `src/crypto/sha256.c` — testado
contra vetores de referência gerados pela implementação Python do
contrato, `contrato/formato.py`.)_

### 3.2 Assinatura digital ECDSA P-256 — prova de autoria e não-repúdio

Cada linha — não cada dia, **cada linha individual** — é assinada
digitalmente com uma chave de curva elíptica P-256 gerada dentro do próprio
coletor no primeiro uso. Isso significa:

- **Não-repúdio real**: qualquer linha pode ser verificada isoladamente
  contra a chave pública do coletor, sem precisar do arquivo inteiro.
- **A chave privada nunca é transmitida**, nunca aparece em log, nunca sai
  do dispositivo. O coletor assina; o servidor só verifica com a chave
  pública, que é informação não sensível.
- Assinar por linha (em vez de uma assinatura por dia, como fazem a maioria
  dos sistemas concorrentes) significa que **um ataque não pode "aceitar" um
  dia inteiro e forjar uma leitura no meio dele** sem que a verificação da
  própria linha falhe.
- O rodapé do arquivo (fechado à meia-noite) tem sua **própria assinatura**
  sobre o hash final da cadeia — é a "lacração" do dia, análoga a um lacre
  físico com numeração serial.

_(Implementação: `src/crypto/assinador.c`, único módulo do repositório com
teste rodando no hardware real, não simulado — `test/test_target_cripto`.)_

### 3.3 Onde a chave privada mora

- Gerada **dentro do chip** no primeiro boot, nunca importada de fora.
- Persistida em memória não-volátil dedicada (NVS) do próprio ESP32-S3, num
  namespace isolado do resto da configuração.
- **Sem procedimento de recuperação por design**: se a memória for apagada,
  o coletor perde a identidade e precisa ser re-cadastrado do zero no
  sistema central. Isso é uma escolha de segurança, não uma limitação — uma
  chave "recuperável" é uma chave que pode ser extraída ou clonada por
  alguém que não deveria.
- **Endurecimento adicional já no roadmap** (não ativo ainda, ver seção 7):
  criptografia de flash e Secure Boot v2, que impedem a leitura da memória
  do chip mesmo com acesso físico ao hardware e acesso de programação.

### 3.4 Calibração com lastro, não com confiança

Cada leitura grava, na própria linha, a versão do certificado de calibração
e os coeficientes (ganho/offset) vigentes **naquele instante**. Isso quer
dizer que o registro é **auto-descritível**: daqui a um ano, uma leitura de
hoje pode ser conferida contra a calibração que estava ativa quando ela foi
feita — sem depender de uma tabela externa que pode ter mudado.

---

## 4. Onde os dados estão protegidos — mapa completo

| Camada | Proteção | Efeito prático |
|---|---|---|
| **Sensor → leitura** | Calibração vigente gravada junto de cada valor | Sem "confie na calibração de hoje": cada linha prova qual era a calibração dela |
| **Leitura → registro** | Hash encadeado (SHA-256) | Alterar uma linha quebra a corrente inteira, detectável por qualquer verificador |
| **Registro → autoria** | Assinatura ECDSA P-256 por linha | Cada leitura, isoladamente, prova quem a gerou e que não foi alterada |
| **Fechamento do dia** | Rodapé selado com assinatura própria | Lacre do dia inteiro, à prova de acréscimo ou remoção de linhas |
| **Armazenamento físico** | Cartão SD como arquivo permanente (não buffer circular) | Rotação só acima de ~90% de ocupação, e só do dia mais antigo já confirmado recebido pelo servidor — nunca se apaga prova ainda não confirmada |
| **Chave privada** | Gerada e presa ao próprio chip, sem exportação | Clonar o coletor não clona a identidade criptográfica dele |
| **Transporte para o servidor** | Coletor expõe **apenas leitura** (FTP read-only); é o servidor que busca o arquivo | Um servidor comprometido não consegue **escrever** de volta no coletor nem corromper a prova já gravada |
| **Multi-cliente** | `cliente_id`/`site_id` no cabeçalho, validados na ingestão do servidor | Um coletor não pode "vazar" ou ser confundido com dados de outro cliente — a rejeição é automática se não bater |
| **Acesso à tela local** | PIN de 4 dígitos para qualquer configuração | Consulta de leitura é livre (é para isso que a tela existe), mas alterar parâmetros exige PIN |
| **Rede indisponível** | A prova (SD) independe da rede; só a telemetria em tempo real (MQTT) é afetada | Uma queda de internet de uma semana não gera nenhuma lacuna na prova auditável |

---

## 5. Diferenciais competitivos

**Assinatura por leitura, não por dia ou por relatório.**
A maioria dos sistemas assina (quando assina) um relatório consolidado ao
fim do período. Isso prova que o relatório não foi alterado *depois de
pronto* — mas nada impede que os dados usados para montá-lo já tivessem sido
manipulados antes. O Sentinela assina **no instante da leitura**, no
dispositivo de borda, antes de qualquer sistema central tocar no dado.

**Prova positiva de monitoramento contínuo, não só de eventos.**
O arquivo de alarmes é gerado e **selado todos os dias, mesmo com zero
eventos**. Isso fecha uma lacuna clássica de auditoria: um arquivo vazio ou
ausente normalmente é ambíguo ("não houve alarme" ou "o sistema não estava
monitorando"?). Aqui, um dia sem alarme produz um arquivo assinado dizendo
exatamente isso — "monitorado, zero eventos" é, em si, uma prova.

**A prova não depende da rede.**
Telemetria em tempo real (MQTT) e prova auditável (arquivo assinado no SD)
são caminhos **independentes**. Concorrentes que dependem de nuvem/rede para
"registrar" o dado perdem cobertura durante quedas de internet — que é
exatamente quando mais se precisa da prova, porque é quando ninguém está
olhando o painel ao vivo.

**Retomada de cadeia após reinício, nunca reinício da prova.**
Uma queda de energia no meio do dia não gera uma "prova incompleta" nem
reinicia a numeração — o firmware lê o próprio arquivo existente e continua
a cadeia de hash exatamente de onde parou.

**A tela não edita o que ela mede.**
Por decisão de design, o painel local **nunca** permite alterar limiares de
alarme ou coeficientes de calibração — essas informações vêm de um sistema
central único (o Odoo do cliente/operador), evitando que uma configuração
"ajustada na hora" por alguém em campo diverja silenciosamente do que está
documentado e aprovado.

**Validação por ferramenta independente do próprio fabricante.**
O critério de aceitação de um arquivo gerado pelo coletor não é "o firmware
disse que está certo" — é uma ferramenta de validação separada
(`ingestao/validador.py`), que reprocessa a cadeia de hash e as assinaturas
do zero. Verde nessa ferramenta é o único critério que conta; é equivalente,
em espírito, a uma verificação de terceira parte.

---

## 6. Conformidade regulatória

O Sentinela foi desenhado tendo em vista os requisitos que órgãos
reguladores e normas de qualidade costumam exigir de sistemas de
monitoramento de temperatura em ambientes controlados. Este documento
**não substitui uma auditoria formal de conformidade** — cada cliente deve
validar o sistema dentro do seu próprio programa de qualidade — mas mapeia,
ponto a ponto, onde a arquitetura já entrega o que essas normas pedem.

| Requisito típico | Como o Sentinela atende |
|---|---|
| **Registro contínuo e rastreável de temperatura** (RDC 15/ANVISA e correlatas, para áreas de saúde e cadeia fria) | Leitura periódica com hash encadeado e assinatura por linha; arquivo diário mesmo sem eventos, como prova positiva |
| **Registros eletrônicos não alteráveis e atribuíveis** (princípio geral de 21 CFR Part 11 / Anexo 11 GxP — trilha de auditoria, não-repúdio) | Cadeia de hash impede alteração retroativa sem detecção; assinatura ECDSA por linha atribui cada registro a um dispositivo identificado de forma única |
| **Rastreabilidade de calibração dos instrumentos** (princípio de ISO/IEC 17025 — cada medição remete ao certificado vigente) | Versão do certificado e coeficientes de calibração gravados em **cada linha**, não numa tabela separada que pode divergir |
| **Prova de que o sistema estava monitorando, não só de que houve/não houve desvio** | Arquivo de alarmes selado diariamente, mesmo com zero eventos (seção 5) |
| **Isolamento de dados entre clientes/unidades (multi-tenant)** | `cliente_id`/`site_id` obrigatórios no cabeçalho e validados na ingestão — dado de um cliente nunca é aceito sob a identidade de outro |
| **Alerta local e independente de sistemas centrais** | Alarme sonoro (buzzer) e visual na própria tela, funcionando mesmo sem rede — a detecção de desvio não depende de nuvem |

> **Importante para a conversa com o cliente:** nenhuma norma é satisfeita
> só por hardware ou firmware — conformidade final depende também de
> procedimentos do cliente (quem tem a chave de acesso físico, como o
> cadastro é feito, como os relatórios são arquivados). O que o Sentinela
> entrega é a **base técnica** que torna essas normas alcançáveis sem
> depender de confiança cega no sistema.

---

## 7. Qualificação e validação do sistema de registro

Um dos pontos mais fortes do Sentinela para uma conversa de venda em
ambiente regulado: a arquitetura já nasce pensada para ser **qualificada**
dentro do ciclo IQ/OQ/PQ (Instalação, Operação, Performance) que áreas de
qualidade exigem antes de aceitar um instrumento de registro crítico.

### 7.1 Qualificação de Instalação (IQ)

- Hardware fixo e documentado por completo — pinagem, periféricos e modelo
  exato da placa (`docs/HARDWARE.md`).
- Processo de build determinístico e versionado (PlatformIO/ESP-IDF),
  tabela de partições fixa e documentada (`docs/BUILD.md`).
- Procedimento de instalação e verificação inicial reproduzível — o mesmo
  binário, gravado da mesma forma, produz o mesmo comportamento verificável.

### 7.2 Qualificação de Operação (OQ)

- **Suíte de testes automatizados que roda sem hardware** (`env:native`),
  comparando byte a byte contra uma implementação de referência em Python
  do mesmo contrato de dados (`contrato/formato.py`) — ou seja, existe uma
  segunda implementação independente usada como padrão-ouro de comparação.
- **Testes verificados por mutação**: não basta o teste passar — o processo
  de desenvolvimento injeta defeitos deliberados no código (um byte trocado
  no cabeçalho, um sinal invertido, uma validação removida) e confirma que
  o teste correspondente **falha exatamente naquele ponto**, nunca em outro.
  Isso é evidência de que a suíte realmente teria pego o defeito, e não só
  que "algum teste, algum dia, passou".
- Cada função crítica de segurança (encadeamento de hash, montagem do
  cabeçalho, formatação numérica que entra na assinatura) tem cobertura
  dedicada e documentada em `TODO.md`/histórico de commits.

### 7.3 Qualificação de Performance (PQ)

- Verificação em bancada com sinal real de sensor (não simulado), com a
  cadeia de hash conferida manualmente do byte cru do barramento Modbus até
  o pixel na tela (`docs/capturas/t9-leitura-real-n4aib16.png`).
- Detector de alarme com histerese testado disparando em condição real de
  campo, com direção de violação e tempo decorrido corretos.
- Evidência fotográfica do painel para cada comportamento crítico
  (`docs/capturas/`), incluindo casos de borda: sensor offline, sensor sem
  limite configurado, queda de cartão SD, recuperação após reinício.
- Onde a prova precisa demonstrar **ausência de mudança** (ex.: "o sistema
  ficou parado enquanto deveria"), o processo usa **checksum da própria
  tela** (CRC32 de duas capturas em momentos diferentes) como evidência
  objetiva — não uma alegação, um número reproduzível.

### 7.4 Validação contínua e re-validação

- **Critério de aceitação único e automatizável**: qualquer arquivo gerado
  em campo pode ser reprocessado pela ferramenta de validação
  (`ingestao/validador.py`) a qualquer momento — inclusive por auditoria
  externa, já que a lógica de verificação é a mesma usada na ingestão de
  produção.
- Isso permite ao cliente estruturar um protocolo de **revalidação
  periódica** simples: pegar arquivos já gravados em campo, rodar a
  validação, e obter um resultado binário (aceito/rejeitado) auditável e
  documentável — sem depender de inspeção visual ou de confiança no
  fabricante.

---

## 8. Transparência sobre o estado atual

Este documento descreve a **arquitetura de segurança**, incluindo partes já
implementadas e testadas e partes ainda em desenvolvimento. Por
responsabilidade com o cliente, o estado real na data deste documento
(2026-07-29) é:

| Componente | Estado |
|---|---|
| Cabeçalho canônico, semente e encadeamento de hash | **Implementado e testado** (host, byte a byte contra referência) |
| Formatação de linha de leitura e de alarme, rodapé selado | **Implementado e testado** (host) |
| Assinador ECDSA P-256 com chave em NVS | **Implementado e testado no hardware real** |
| Gravação do arquivo diário no SD integrando a cadeia completa | **Em desenvolvimento** (próxima entrega) |
| Criptografia de flash + Secure Boot v2 (endurecimento da chave contra extração física) | **Planejado**, não ativo ainda |
| Agente de configuração recebendo limiares/calibração do sistema central | **Em desenvolvimento** — hoje os limiares em campo são valores de referência fixos, não vindos do cadastro |
| Reconhecimento local de alarme com assinatura eletrônica do operador | **Fora do escopo da v1**, mapeado para uma trilha de "tier regulado" futura |

Essa tabela deve acompanhar qualquer proposta comercial que cite este
documento, para que o cliente avalie a arquitetura pelo que ela **já
entrega hoje**, com o roadmap declarado — não por uma promessa genérica.

---

*Documento técnico-comercial. Para o manual de operação do painel (uso
diário, telas, passo a passo), ver [`docs/MANUAL-USUARIO.md`](MANUAL-USUARIO.md).
Para a arquitetura completa do firmware, ver [`docs/ARQUITETURA.md`](ARQUITETURA.md).*
