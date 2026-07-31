# Criptografia do Sentinela: chave assimétrica, hash e assinatura — como se encaixam

Documento técnico explicando a matemática e a implementação por trás da
prova criptográfica do Sentinela: geração de chave ECDSA P-256, hash
encadeado (SHA-256) e assinatura digital — o que cada peça garante, e por
que uma sozinha não bastaria.

Duas primitivas diferentes fazem esse trabalho, e vale separar bem porque
cada uma resolve um problema distinto:

- **Hash (SHA-256)** — função determinística, pública, **sem chave
  nenhuma**. Qualquer pessoa calcula. Serve para *amarrar* o conteúdo
  (integridade sequencial).
- **Assinatura (ECDSA sobre a curva P-256)** — essa sim usa chave
  assimétrica. Serve para *atribuir autoria* (só quem tem a chave privada
  produz uma assinatura válida).

A pergunta "como saber que o hash está certo com a chave pública" mistura
as duas — e a resposta é justamente que **a chave pública não verifica o
hash**. O restante do documento desenrola isso com cuidado.

---

## 1. O grupo matemático por trás — onde mora a dificuldade

A curva P-256 (secp256r1) define, sobre um corpo finito $\mathbb{F}_p$
($p$ primo de 256 bits), o conjunto de pontos $(x,y)$ que satisfazem

$$y^2 \equiv x^3 + ax + b \pmod p$$

Esses pontos, com a operação geométrica de "soma de pontos" (reta
secante/tangente, terceiro ponto de interseção refletido), formam um
**grupo abeliano** de ordem $n$ (também da ordem de $2^{256}$), com
elemento neutro $\mathcal{O}$ (ponto no infinito) e um ponto gerador fixo
$G$, parâmetro público da curva.

A operação que importa é a **multiplicação escalar**: dado um inteiro $d$
e o ponto $G$, calcular

$$Q = d \cdot G = \underbrace{G + G + \cdots + G}_{d \text{ vezes}}$$

Isso **não é feito por soma repetida** (seria inviável para
$d \sim 2^{256}$) — usa-se *double-and-add*, o análogo de exponenciação
rápida: a cada bit de $d$, dobra o ponto atual e opcionalmente soma $G$.
Custo: $O(\log_2 d) \approx 256$ operações de ponto. Rápido, poucos
milissegundos num ESP32.

A pergunta que sustenta tudo é a inversa: **dado $Q$ e $G$, achar $d$.**
Isso é o *Elliptic Curve Discrete Logarithm Problem* (ECDLP). Não existe
algoritmo clássico conhecido melhor que $O(\sqrt{n})$ (Pollard-rho), o que
para $n \approx 2^{256}$ dá $\approx 2^{128}$ operações — um número que
nenhuma capacidade computacional realista (nem somando todo o poder de
cômputo do planeta por décadas) alcança. Essa assimetria — multiplicar é
$O(\log n)$, inverter é $O(\sqrt n)$ — é o **alçapão** (trapdoor) inteiro
em que a criptografia de chave pública se apoia aqui. Não é diferente em
espírito do RSA (fácil multiplicar dois primos, difícil fatorar o
produto); só troca o grupo multiplicativo de $\mathbb{Z}_n^*$ pelo grupo
de pontos da curva, que dá a mesma margem de segurança com chaves bem
menores.

---

## 2. Geração do par de chaves — o que o firmware faz de fato

No primeiro boot (`src/crypto/assinador.c::gerar_e_gravar`):

1. **Semente de aleatoriedade**: o ESP-IDF liga um `mbedtls_entropy_func`
   alimentado pelo TRNG de hardware do chip (ruído físico — RF/analógico —,
   não um PRNG determinístico de software). Isso semeia um `CTR_DRBG`
   (gerador pseudoaleatório criptográfico, AES em modo contador) — é dele
   que sai todo bit aleatório usado a partir daqui.
2. **Escolha da chave privada**: `mbedtls_ecp_gen_key` sorteia $d$, um
   inteiro uniforme em $[1, n-1]$, usando o DRBG acima.
3. **Derivação da chave pública**: calcula $Q = d \cdot G$ por
   multiplicação escalar (mbedTLS usa uma variante tipo Montgomery ladder,
   que além de rápida é resistente a side-channel — o padrão de acesso à
   memória não vaza informação sobre os bits de $d$ por tempo/potência).
4. **Persistência**: o par $(d, Q)$ — mbedTLS guarda os dois dentro do
   mesmo `mbedtls_pk_context` — é serializado em DER e gravado no NVS,
   namespace `"coletor"`, chave `"ec_priv"`. **Só a chave privada precisa
   ser guardada**; $Q$ pode sempre ser recalculado a partir de $d$ e $G$
   (que são públicos/fixos), mas mbedTLS já guarda ambos por conveniência.
5. Esse par **nunca mais é regenerado** enquanto existir (há uma trava
   explícita contra sobrescrever identidade existente — ver
   `assinador_deve_gerar`). Apagar o NVS não "reseta" a chave, destrói a
   identidade — por design.

Note o que isso implica fisicamente: $d$ nunca é transmitido, nunca
aparece em nenhum payload MQTT, nunca sai por serial. Ele é lido do NVS só
dentro do próprio processo, usado internamente pelo mbedTLS, e apagado da
pilha (`mbedtls_platform_zeroize`) assim que a operação termina —
justamente para não sobreviver num coredump caso o firmware trave logo
depois.

---

## 3. Assinar — o que acontece com o hash da linha

Aqui entra o detalhe mais sutil do sistema, documentado no próprio código
(`assinador.h`, comentário "O QUE SE ASSINA"):

A cadeia de hash produz, para cada linha, um digest SHA-256 de 32 bytes,
**representado como string hexadecimal ASCII de 64 caracteres**
(`hash_hex`). O ECDSA não assina "o hash" diretamente — ele assina
**outro digest**, calculado sobre essa *string* de 64 caracteres:

$$z = \text{SHA256}(\texttt{hash\_hex})$$

Ou seja: há um SHA-256 sobre os bytes crus (a cadeia de integridade em si)
e **depois** um segundo SHA-256 sobre a representação textual desse hash,
que é o que efetivamente entra no ECDSA. Isso é uma escolha de
implementação (replicando `contrato/identidade.py` do servidor) — assinar
os 32 bytes crus produziria uma assinatura "válida" só que sobre uma
mensagem diferente da que o verificador reconstrói, e tudo seria rejeitado
silenciosamente. É um contrato byte a byte, sem margem de interpretação.

Com $z$ em mãos, o ECDSA faz:

1. Sorteia (ou deriva deterministicamente, ver nota abaixo) um nonce
   $k \in [1, n-1]$.
2. Calcula o ponto $R = k \cdot G$, e toma $r = R_x \bmod n$ (a coordenada
   $x$ de $R$).
3. Calcula $s = k^{-1}(z + r \cdot d) \bmod n$ — **aqui, e só aqui, entra
   a chave privada $d$**.
4. A assinatura é o par $(r, s)$, codificado em DER e depois base64 (é
   essa string que vai na coluna `sig` da linha).

**Nonce determinístico (RFC 6979)**: mbedTLS deriva $k$ de forma
determinística a partir de $(d, z)$ via HMAC, em vez de sortear $k$ do
zero a cada assinatura, e ainda aplica um *blinding* (multiplicar $d$ e
$k$ por um fator aleatório que se cancela no resultado final) só para
robustez contra side-channel, não porque o algoritmo exija.

Por que isso importa matematicamente: se $k$ **repetisse** entre duas
assinaturas com $z$ diferente (mesmo $d$), você teria

$$s_1 = k^{-1}(z_1 + r d), \qquad s_2 = k^{-1}(z_2 + r d)$$

duas equações lineares em $\mathbb{Z}_n$ com duas incógnitas ($k$ e $d$) —
sistema $2\times2$ trivialmente solúvel, e a chave privada vaza por
completo. Foi exatamente esse bug (RNG fraco reutilizando $k$) que vazou a
chave de assinatura de firmware do PlayStation 3 em 2010. Usar $k$
determinístico por mensagem (RFC 6979) elimina essa classe de erro: mesmo
com um TRNG ruim em algum outro ponto do sistema, o nonce da assinatura
nunca repete para mensagens diferentes.

---

## 4. Verificar — o que a chave pública faz, e o que ela NÃO faz

O verificador (o `ingestao/validador.py` do servidor) tem $Q$, o hash
reconstruído $z$, e a assinatura $(r,s)$ lida da linha. Ele calcula:

1. $w = s^{-1} \bmod n$
2. $u_1 = z w \bmod n$, $u_2 = r w \bmod n$
3. $P = u_1 \cdot G + u_2 \cdot Q$
4. Aceita **se e somente se** $P_x \bmod n = r$

Por que isso funciona **sem jamais precisar de $d$**? Substitua $Q = dG$ e
lembre que $s = k^{-1}(z+rd) \Rightarrow z + rd = sk$:

$$P = u_1 G + u_2 Q = zwG + rwdG = w(z+rd)G = w(sk)G = (s^{-1}s)kG = kG = R$$

Logo $P_x = R_x = r$ — a equação fecha porque $R$, $d$ e $k$ se cancelam
algebricamente na combinação certa. **O verificador nunca precisa isolar
$d$ nem $k$**: ele só faz aritmética de ponto com valores públicos ($G$,
$Q$, $z$, $r$, $s$) e confere uma igualdade. É esse o pulo do gato de todo
esquema de assinatura de curva elíptica: assinar e verificar são
operações **diferentes**, e só a de assinar depende do segredo.

Respondendo ponto a ponto:

**"Como saber que o hash da linha está certo com a chave pública?"**
Não é a chave pública que confirma o hash. O hash se confirma
**recalculando**: qualquer verificador pega o conteúdo da linha anterior +
linha atual, roda SHA-256 (função pública, sem segredo nenhum) e compara
com o que está gravado. Isso é só aritmética determinística — zero
criptografia assimétrica envolvida. A chave pública entra depois, numa
etapa **separada**, para confirmar que **aquele hash específico foi
assinado por quem tem a chave privada correspondente** — ou seja, ela não
valida o conteúdo, valida a *autoria* do conteúdo já validado por hash.

**"Por que não dá para gerar dados/hash novo só com a chave pública?"**
Gerar um hash novo, tecnicamente, qualquer um consegue — SHA-256 não tem
segredo. O que trava o ataque é a etapa seguinte: para aquele hash forjado
ser **aceito** pelo validador, ele precisa vir acompanhado de uma
assinatura $(r,s)$ que satisfaça a equação de verificação para o $Q$
daquele coletor. Produzir esse $(r,s)$ exige $d$ (passo 3 da assinatura,
$s = k^{-1}(z+rd)$). Sem $d$, as únicas saídas são: (a) resolver o ECDLP
para extrair $d$ de $Q$ — inviável, seção 1; ou (b) adivinhar $(r,s)$ por
força bruta — espaço de $\approx 2^{256}$ valores, também inviável. Não há
atalho algébrico conhecido que contorne isso.

**"Por que não dá pra 'remontar' um novo hash aproveitando assinaturas
antigas?"**
Porque $z$ (o digest da mensagem) entra **dentro** da equação de $s$ de
forma não separável — $s$ amarra $z$, $r$, $d$ e $k$ todos juntos numa
única combinação linear módulo $n$. Uma assinatura válida para $z_1$ não
satisfaz a equação de verificação para nenhum outro $z_2 \neq z_1$ com o
mesmo $(r,s)$ (a não ser por colisão, probabilidade desprezível num espaço
de $2^{256}$). Não existe operação de "reciclar pedaços" de assinaturas
antigas para forjar uma nova — cada assinatura é atômica em relação à
mensagem que assina.

---

## 5. Fechando o ciclo com o arquivo

Juntando as duas primitivas na cadeia real:

| Etapa | Mecanismo | Precisa de segredo? | O que garante |
|---|---|---|---|
| Linha → hash | SHA-256 (público) | Não | Sequência: alterar/reordenar/remover uma linha quebra o encadeamento à frente, detectável por qualquer um |
| Hash → assinatura | ECDSA com $d$ | **Sim, $d$** | Autoria: só o coletor dono de $d$ produz uma assinatura que valida contra o $Q$ dele |
| Assinatura → verificação | ECDSA com $Q$ | Não (só $Q$, público) | Qualquer parte confirma autoria sem jamais ter acesso a $d$ |

O hash sozinho, sem assinatura, **não impediria fraude por quem controla o
arquivo inteiro** — reescrever uma linha e recalcular todos os hashes
seguintes é trivial computacionalmente, é só rodar SHA-256 de novo N
vezes. É a assinatura por linha, dependente de $d$, que fecha essa brecha:
forjar uma linha exige não só um hash novo (fácil) mas uma assinatura nova
para esse hash (impossível sem a chave privada). É por isso que os dois
mecanismos coexistem — um faz o trabalho de estrutura/sequência, o outro
faz o trabalho de segredo/autoria, e nenhum dos dois sozinho bastaria.

---

*Documento de apoio técnico. Ver também
[`docs/SEGURANCA-E-CONFORMIDADE.md`](SEGURANCA-E-CONFORMIDADE.md) (versão
para apresentação ao cliente, sem a matemática) e
[`docs/ARQUITETURA.md`](ARQUITETURA.md) (implementação completa do
firmware).*
