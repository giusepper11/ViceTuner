# ViceTuner v2.3.2-bench.1 • protocolo para o PS5 Slim

Esta versão mede o comportamento do jogo sem mudar o DRS, o TAA2U ou a geração de quadros. A meta do ensaio é sustentar 40 FPS reais e, em Smooth 2×, enviar mais 40 quadros gerados por segundo. O painel não confirma o que a televisão exibiu.

## Como registrar uma sessão

1. No computador ou celular, abra a interface do ViceTuner e selecione **Benchmark**. Use uma única aba, em primeiro plano, sem suspensão automática durante o teste.
2. Confira no painel de desempenho o modo, a frequência e o VRR. Aguarde o jogo carregar e estabilizar. Escolha 30, 60, 120 ou 300 segundos. Use 120 para o protocolo abaixo.
3. Clique em **Start**. A primeira amostra nova estabelece a referência. Comece o percurso ao aparecer **Recording**. **Stop** encerra antes do prazo. Confira o tempo válido, a cobertura do FG e as interrupções mesmo quando aparecer **Complete**.
4. Salve o JSON antes de iniciar outra sessão ou recarregar a página. O CSV contém os intervalos para análise em planilha. O JSON inclui a configuração inicial, as amostras, o motivo de término e o resumo. O histórico fica na memória do navegador. Os downloads dependem do suporte do navegador, por isso prefira o computador.
5. Em **Compare two sessions**, carregue dois JSONs nos campos A e B. A coluna final mostra B menos A. Compare totais somente com tempos válidos equivalentes. O painel recalcula os resumos a partir das linhas.

## O que os dados significam

- A interface consulta `/api/status` a cada 500 ms durante a captura e a cada segundo fora dela. As novas propriedades são `sample_ms` (relógio monotônico do console), `sample_seq` (tentativa de leitura), `attach_id` (vínculo ao jogo), `telemetry_valid` (contador real lido) e `fg_valid` (contexto do FG lido com buffers registrados).
- **Real FPS** usa a diferença de `frame_count` dividida pelos segundos do intervalo. **FG submitted/s** usa a diferença de `fg_flips`. **FG skips** soma incrementos de `fg_skips`. Esses contadores têm semânticas próprias e não precisam somar o total de quadros esperados.
- **No FG submissions** indica um intervalo válido com FG habilitado e zero envios. Pode ocorrer em menus ou pausas. FG desligado ou sem leitura válida aparece como indisponível. O painel não inventa quadros usando o multiplicador configurado.
- As médias usam a duração dos intervalos. O intervalo médio entre quadros é o tempo válido dividido pelo total de quadros reais. Uma janela com zero quadros conta no tempo total e não tem intervalo individual calculável. Os extremos são de janelas de amostragem, sem medir cada quadro. Não se pode derivar 1% low, tempo de GPU ou latência de controle desses números.
- **Below target** soma janelas com FPS inferior à meta configurada, com padrão de 40 se ausente. Uma pequena diferença pode decorrer do arredondamento temporal. Avalie também o gráfico. **DRS request** é a escala solicitada, sujeita ao alinhamento interno do jogo. Temperaturas são as últimas leituras disponíveis.
- Leituras repetidas não avançam a série. Falhas, saltos na sequência e intervalos acima de 1,25 s são marcados e excluídos das taxas. A perda de conexão exige nova referência. Após 1,5 s sem atualização a interface sinaliza dados antigos. Mudança de configuração, troca de processo ou reinício de contadores encerra a sessão. Guarde o JSON incompleto para diagnóstico e repita o percurso.
- O tempo do navegador inclui atrasos da rede. O tempo válido usa o relógio do console. O término automático ocorre na primeira amostra que alcança a duração escolhida, com limite de espera adicional de 1,5 s.

## Matriz de validação em hardware

Use saída 4K, 120 Hz e VRR. Mantenha HDR consistente, mesmas opções de sombras, LOD, reflexos, nitidez, Reflex e clima. Fixe a meta em 40 FPS e desative o ajuste automático de LOD. Reinicie o jogo entre perfis para aplicar alterações de memória e teto de resolução. Confira que a opção de FG foi aplicada antes de cada percurso.

| Perfil | FG | Escala inicial | DRS |
|---|---|---:|---:|
| A | Desligado | 50% | 0 |
| B | Smooth 2× | 50% | 0 |
| C | Smooth 2× | 55% | 0 |
| D | Smooth 2× | 55% | 40 |
| E | Smooth 3× | 50% | 0 |

Faça três repetições por perfil em cada cena. São 60 capturas de 120 s, equivalentes a duas horas de medição. Alterne a ordem dos perfis entre repetições. Use o mesmo save, local inicial, percurso, câmera e horário. Registre clima, versão do jogo, firmware e observações junto com os arquivos. Nome sugerido para cada par de exportações, `B-centro-01.json` e `B-centro-01.csv`.

| Cena | Percurso |
|---|---|
| centro | Trânsito intenso na mesma avenida |
| velocidade | Direção rápida, mesmo veículo e rota |
| vegetacao | Giro rápido da câmera diante de folhagem |
| noite | Via com iluminação complexa e reflexos |

**Custo da telemetria.** Para cada par, repita o mesmo percurso sem iniciar o benchmark. No controle, leia `/api/status` apenas no início e no fim, com o painel fechado. Calcule FPS como 1000 × diferença de frame_count / diferença de sample_ms. Exija o mesmo PID e attach_id, com leituras válidas e sem interrupção. Registre os FPS da execução com benchmark e do controle. Calcule 100 × (1 − FPS com benchmark / FPS de controle) por par e tire a média dos três pares de cada perfil e cena. Não interprete cenários limitados a 40 FPS como prova de folga na GPU.

Aprovação no Slim exige impacto médio inferior a 1% em cada conjunto, nenhum encerramento inesperado e conferência dos intervalos sem FG. Refaça pares com falhas de conexão. Os testes de PC não confirmam esses critérios.

## Validação local

Na raiz do repositório, rode `node --test src/tests/test_benchmark.js` e `node src/tests/test_benchmark_ui.js`. O segundo usa Chrome ou Chromium em um perfil temporário. Defina `CHROME_BIN` se necessário. Aceita o caminho do ELF como argumento para testar a página embutida.

No Linux com Clang 18, Python 3 e o SDK configurado em `PS5_PAYLOAD_SDK`, execute o teste de status a partir da raiz do repositório. Ele usa um par de sockets locais para verificar leituras válidas, repetidas e indisponíveis.

```bash
(
  set -eu
  work=$(mktemp -d)
  trap 'rm -rf -- "$work"' EXIT
  make -C src vt_icon_data.h vt_ui_blob.h
  clang-18 -DHOST_TEST -Wall -Wextra -Werror -Os -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Isrc -Isrc/core -Isrc/fg -Isrc/vt src/tests/test_status.c \
    src/vt/{vt_config,vt_timecycle,vt_camera}.c -lm -o "$work/test_status"
  "$work/test_status" > "$work/status.jsonl"
  python3 -c 'import json,sys; rows=[json.loads(line) for line in sys.stdin]; assert len(rows)==4 and rows[0]==rows[1]; print("PASS status API")' < "$work/status.jsonl"
)
```
