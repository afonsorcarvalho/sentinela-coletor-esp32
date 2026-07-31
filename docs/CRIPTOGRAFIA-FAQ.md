# FAQ — Dúvidas sobre criptografia e selagem do Sentinela

Resumo em pergunta-e-resposta de uma conversa de esclarecimento técnico.
Para a explicação matemática completa (curva elíptica, geração de chave,
derivação da equação de verificação), ver
[`docs/CRIPTOGRAFIA-ECDSA.md`](CRIPTOGRAFIA-ECDSA.md). Para a visão de
segurança orientada a cliente, ver
[`docs/SEGURANCA-E-CONFORMIDADE.md`](SEGURANCA-E-CONFORMIDADE.md).

---

### "Montamos a linha, fazemos hash, e o hash é criptografado com a chave privada?"

**Quase — correção de termo importante.** O hash **não é criptografado**.
Ele fica em claro no arquivo (coluna `hash`), sempre. O que a chave privada
produz é uma **assinatura** $(r,s)$ — dois números calculados a partir do
hash e da chave, mas que não "contêm" o hash de forma recuperável. Assinar
≠ criptografar.

### "Pra verificar, pego o hash assinado, passo pela chave pública, e comparo com o hash original?"

**Não — esse é o modelo mental do RSA, não do ECDSA.** No RSA, assinar e
criptografar são a mesma operação matemática (só troca qual chave se usa),
então "decriptar a assinatura" de fato devolve o hash pra comparar. O ECDSA
**não tem essa operação de decriptar**. A verificação recalcula o hash da
linha (sem chave nenhuma, só `SHA-256`) e depois testa se $(r,s)$ satisfaz
uma **equação algébrica** envolvendo a chave pública $Q$ — não recupera
nada, só confirma consistência.

### "Se a equação bater, é porque foi o coletor que gerou a chave pública que assinou, certo?"

Quase — precisão: é **quem possui a chave privada $d$ pareada com aquele
$Q$**, não "quem gerou $Q$" (gerar $Q$ a partir de $d$ é público e
reproduzível por qualquer um; o que só o dono de $d$ consegue é produzir um
$(r,s)$ válido). E a prova vale só **para aquele hash específico**, não
"para o coletor em geral". A ligação "$Q$ pertence ao coletor X" não vem da
matemática — vem do cadastro (enrollment no Odoo), que é um passo
administrativo, não criptográfico.

### "Se eu tiver várias chaves públicas cadastradas e uma linha sem cabeçalho, dá pra descobrir quem assinou testando cada chave?"

**Sim, e é uma técnica válida e barata** (cada teste é rápido, não tem nada
a ver com quebrar a curva). Duas ressalvas: (1) só identifica dentro do
**conjunto de chaves que você já conhece** — não descobre um assinante
totalmente desconhecido; (2) chance de bater errado é desprezível
($\approx 2^{-256}$), não zero por definição, mas zero pra qualquer
propósito prático. Efeito colateral interessante: **o cabeçalho pode
mentir sobre a identidade, a assinatura não pode** — testar contra o
conjunto de chaves cadastradas é a forma de detectar um cabeçalho forjado.

### "Como funciona a selagem no fim do dia, e pra que serve?"

**Como funciona:** ao fechar o dia, o coletor (1) repara a cauda do
arquivo lendo direto do cartão (nunca confia no estado em RAM, por causa
de queda de energia no meio de uma escrita), (2) assina o hash da última
linha válida, (3) grava um rodapé com `total_linhas`/`total_eventos`,
`hash_final` e essa assinatura, (4) renomeia `.parcial` → `.txt`
(rename atômico).

**Pra que serve:** assinatura por linha prova autoria de cada linha que
**existe** — não prova que não falta linha nenhuma no fim. Um ataque de
truncar as últimas N linhas do dia não quebra nenhuma assinatura das
linhas restantes. O rodapé fecha essa brecha: `total_linhas` e
`hash_final` são uma contagem/hash **declarados e assinados**; cortar
linhas do fim faz o arquivo truncado não bater mais com o rodapé, e
forjar um rodapé novo exige a chave privada de novo. **Hash encadeado +
assinatura por linha protegem o meio; a selagem protege as pontas.**

### "Selagem acontece às 23:59:59 ou 00:00:00?"

Nenhum dos dois exatamente — é **reativa**: o loop de coleta detecta que a
data mudou e só então sela o dia anterior. Acontece em algum ponto entre
00:00:00 e 00:00:00 + duração de um ciclo de coleta (que não é
garantidamente 1 Hz). **Esse gatilho automático ainda não está
implementado** (é a task T15, "loop principal, rollover, watchdog") — hoje
só existem `arquivo_abrir`/`arquivo_selar` como peças testadas, sem quem
as acione sozinho por data.

### "Nunca existem dois `.parcial` ao mesmo tempo?"

Para o **mesmo tipo de arquivo** (leituras ou alarmes), não — desde que a
T15 respeite a ordem "selar o velho antes de abrir o novo" (`arquivo_abrir`
já recusa reabrir uma data já selada). Mas leituras e alarmes são cadeias
**independentes**: pode perfeitamente existir um `.parcial` de leituras do
dia novo enquanto o `.parcial` de alarmes do dia velho ainda está sendo
selado — inofensivo, cada cadeia é isolada. Caso de borda a tratar na T15:
se o rename falhar depois do rodapé já gravado, o rollover não pode seguir
em frente e abrir o dia novo mesmo assim — senão aí sim haveria dois
`.parcial` do mesmo tipo.

### "Como saber se apagaram o arquivo de leitura de um dia inteiro?"

**A cadeia de hash sozinha não detecta isso** — e vale entender por quê. A
semente da cadeia é o hash do cabeçalho, e ela **não atravessa a
meia-noite** por design (limita o dano de um incidente a um único dia).
Preço disso: não há elo criptográfico entre o arquivo do dia N e o do dia
N+1. Apagar o `.txt` do dia N inteiro não deixa rastro matemático nenhum.

O que mitiga isso está fora do formato do arquivo:

- O Hub Pi **puxa o arquivo assim que selado** (FTP read-only) — uma vez
  baixado, apagar a cópia local não apaga a prova, que já saiu do
  dispositivo. O risco real é só sobre o dia ainda não coletado.
- Detecção de "dia que devia existir e não chegou" é responsabilidade de
  quem recebe (Hub/ingestão/Odoo), comparando a cadência esperada contra o
  que foi de fato baixado. **Não encontrei esse verificador implementado**
  em lugar nenhum do que revisei — é um ponto em aberto genuíno, não uma
  garantia já entregue.

### "Como diferenciar coletor desligado de arquivo apagado, num dia sem arquivo nenhum?"

**Olhando só pro cartão SD, não dá.** Ausência de arquivo é ambígua por
natureza — "não escrevi" e "escreveram e apagaram depois" terminam no
mesmo estado (nada lá). O que diferencia são testemunhas **fora** do
dispositivo, nenhuma delas prova criptográfica:

- **Telemetria MQTT daquele dia** — se existe, o coletor estava
  funcionando; arquivo ausente nesse caso pesa pra "apagado".
- **LWT/heartbeat do broker** — período coberto por "offline" é consistente
  com "estava desligado".
- **Controles físicos** (acesso ao local, câmera, procedimento de troca de
  cartão) — fora do software, responsabilidade operacional do cliente.

Conclusão honesta pra qualquer conversa técnica: **criptografia protege
contra alteração não detectada do que existe; não protege sozinha contra
destruição total do meio físico por quem tem acesso a ele.** Isso é
fronteira estrutural de qualquer sistema cujo lastro primário mora no
próprio dispositivo de borda — mitigada por tirar a prova do dispositivo
rápido (pull do Hub) e por cruzar com testemunhas paralelas (MQTT,
heartbeat), nunca eliminada por completo só com hash e assinatura.
