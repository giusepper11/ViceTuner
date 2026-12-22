# Invitation: LSFG 4.0 X2 title-side adapter — reviewers & testers wanted

Olá! Estamos abrindo o branch **`lsfg4-x2`** do ViceTuner para revisão
colaborativa antes do merge na `main`, e você está convidado a
participar.

## O que estamos construindo

A integração do Lossless Scaling FG 4.0 X2 ao GTA VI Enhanced no PS5,
pelo lado do processo do jogo (title-side): descoberta das superfícies
do runtime de FG embutido, máquina de ownership de buffers à prova de
falhas, captura de proveniência do contexto de compute e um harness de
drill que já rodou no hardware real várias vezes.

## Por que abrir agora

Todo o ciclo M1→W3 foi executado e verificado em hardware: descoberta
positiva de sessão, retenção do anel de observação por sessão inteira,
verificação do pacote com SHA-256 streaming, semântica de gate com
alloc diferido — e três incidentes de estabilidade rendendo um modelo
de causa raiz e novas salvaguardas operacionais. O próximo passo (W4,
residência de memória exclusiva) muda o risco: passa de "observar" para
"reservar". Antes disso queremos mais olhos.

## Como participar

1. **Leia** `docs/lsfg4-x2.md` (arquitetura) e
   `docs/lsfg4-x2-findings.md` (achados de campo).
2. **Rode** as suítes locais: `make -C src/lsfg/title host` e as suítes
   de `src/tests/` (todelas ASan/UBSan, registradas no CI).
3. **Revise** com foco nos pontos abertos:
   - identidade da proveniência (correlação não é identidade);
   - a reescrita passiva do drill (consumir snapshots da bridge em vez
     de ler a memória do jogo de forma independente);
   - o gatilho de contadores vivos vs. mortos no runtime.
4. **Teste em console** apenas se tiver ambiente próprio autorizado —
   os pacotes do LSFG não são distribuídos no repositório; a integração
   é contra a interface.

Issues e PRs contra o branch `lsfg4-x2`. Revisões de risco (qualquer
coisa que toque o present loop) ganham prioridade.
