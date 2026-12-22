# Sonic em Green Hill no Master System

Referência de desempenho de 22/12/2026, revisão `faf7d64`, Windows x64, GCC 15.2.0, Release com `-O3 -g -DNDEBUG`. ROM Sonic The Hedgehog (USA, Europe), 262.144 bytes, CRC32 `B519E833`.

## Como repetir a medição

1. Iniciar em NTSC, velocidade de 100%, controles neutros e áudio mono a 48 kHz. Deixar a demonstração automática chegar ao quadro 1.320 e salvar o estado.
2. Restaurar esse estado antes de cada rodada. Cronometrar os quadros 1.321 a 1.800, com Sonic em movimento em Green Hill. Para cada quadro, executar `runCycles(cyclesPerFrame())`, recolher o áudio com `takeAudio` e acumular o PCM em memória. Excluir carga, gravação e hashes do intervalo.
3. Alternar CPU e variante na ordem ABBA três vezes por comparação. Usar a mediana das médias de 480 quadros. Medir sem janela, limite de FPS, filtros, saída de som ou apresentação de vídeo. Separar as rodadas com amostragem das medições de velocidade.

## Custo do núcleo

A mediana dos 12 controles das duas comparações foi **1,577 ms por quadro (634,3 FPS)**.

| Comparação | CPU normal | Variante | Redução de tempo |
| --- | ---: | ---: | ---: |
| Captura para GPU com `deferComposition(true)` | 1,561 ms | 1,357 ms | 13,1% |
| Mesmo modo com `skipNextRaster()` a cada quadro | 1,587 ms | 1,377 ms | 13,2% |

A captura produziu os 480 rasters. Os 737,2 FPS equivalentes excluem transferência, execução dos shaders e apresentação. A segunda comparação mantém o relógio do VDP ativo. A variação entre controles supera a diferença entre as variantes.

## Distribuição por componente

Percentuais exclusivos por amostragem da thread de emulação, com média por rodada. As colunas usam 16.158 amostras na CPU e 7.103 com composição adiada. Os tempos estimados usam a referência de 1,577 ms.

| Componente | CPU | ms na CPU | Captura para GPU |
| --- | ---: | ---: | ---: |
| VDP | 41,89% | 0,661 | 32,76% |
| Z80 | 40,06% | 0,632 | 46,06% |
| Runtime e endereços sem atribuição | 9,28% | 0,146 | 10,41% |
| PSG SN76489 | 5,33% | 0,084 | 6,72% |
| Barramento, mapper e portas | 2,06% | 0,032 | 2,24% |
| Placa, sincronização e controles | 1,38% | 0,022 | 1,80% |

Na CPU, as maiores funções foram `Z80::tick` (19,74%), `SegaVDP::drawPixel<false>` (13,86%) e `SegaVDP::runDots<false>` (10,20%). Uma verificação adicional encontrou 696 de 7.986 amostras na região da msvcrt, incluindo 119 em `_setjmp`. Mantivemos esses custos separados do Z80.

## Próximo experimento

Uma execução instrumentada à parte contou 5.626.235 chamadas a `resume()` e 3.474.356 a `longjmp`. Os prefixos DD, ED e FD responderam por 61,55% dos saltos. Só FD CB somou 957.552 (27,56%). Essas contagens medem frequência. O ganho de um caminho direto precisa ser medido em tempo por quadro.

Começar pelo Z80, comum aos dois modos. Preservar a chamada de relógio por T-state que sincroniza VDP, PSG, controles e IRQ no Master System.

## Conferência dos resultados

CPU e captura terminaram no quadro 1.800, com 107.524.800 ciclos acumulados e os mesmos hashes FNV-1a de 64 bits.

| Dado | Hash |
| --- | --- |
| Estado final | `c645319b6eb079b2` |
| PCM dos 480 quadros, 384.495 amostras | `ddf1df69fdb79d8f` |
| RGBA final retornado pelo núcleo | `6661e84be2811b7b` |

A execução sem raster preservou ciclos e PCM e alterou o estado e a imagem final. A conferência de RGBA cobre apenas o último quadro do núcleo. A saída real da GPU ficou fora do teste.

## Primeira otimização do Z80

A tabela de fases de `tick()` preserva o relógio do barramento em cada T-state. DJNZ, JR, JP e LD r,(HL) passam a terminar diretamente no sequenciador. Para DD CB e FD CB, o sequenciador prepara o acesso indexado e o decodificador original continua responsável pela operação CB.

Repetimos a referência e a versão otimizada na mesma sessão, alternando executáveis. Cada versão fez três blocos ABBA de quatro rodadas, com seis medições por modo. A referência desta sessão é a usada no cálculo dos ganhos.

| Modo | Antes | Depois | Ganho em FPS |
| --- | ---: | ---: | ---: |
| CPU | 1,534 ms (652 FPS) | 1,385 ms (722 FPS) | 10,7% |
| Captura para GPU | 1,344 ms (744 FPS) | 1,195 ms (837 FPS) | 12,4% |

As 24 rodadas reproduziram os ciclos e os três hashes da referência. Os 87 testes passaram, incluindo os diagnósticos da VDP e seis novos casos de WAIT com restauração de estado. Falta medir a apresentação real na janela.

## TAB com GPU e janela a 60 Hz

Em uma cópia temporária com SDL3 e Direct3D 12, alternamos 600 ms em velocidade normal e 2,6 s de avanço rápido. Perfis e saves ficaram isolados e a saída de som foi desativada. Medimos o tempo dentro de SDL_RenderPresent separadamente da espera restante pelo último quadro que roda em paralelo.

Antes da correção, três das oito ativações completas ficaram em 480 FPS, com oito quadros emulados por apresentação. Present consumiu de 8,5 a 11,1 ms por lote nessas três ativações. O prazo calculado antes de apresentar já estava próximo de vencer ao voltar ao loop.

Passamos a agendar o intervalo a partir do fim do lote só durante o avanço rápido com GPU e frequência de monitor conhecida. Nenhuma das oito ativações completas repetiu o patamar de 480 FPS. A janela passou a exibir cerca de 51 imagens por segundo durante TAB nesse monitor.

Em outra execução, restauramos a demonstração perto do quadro 1.320 a cada ciclo. Entre 90 e 590 ms após o início previsto do TAB em Green Hill, medimos 691 FPS na primeira ativação e 818 a 822 FPS nas sete seguintes. A ativação parcial no fim do teste mediu 795 FPS. Esses valores dependem da cena e do monitor.

## Segunda otimização do Z80

Para simular o TAB sem janela, usamos lotes fixos de 16 quadros. Nos primeiros 14 chamamos `skipNextRaster()` e nos dois últimos preparamos o raster para a GPU. Com os atalhos da primeira rodada, 6.194 amostras nesse cenário mostraram 53,3% no Z80, 28,5% na VDP e 7,1% no PSG. A amostragem inclui rotinas inline e serve para localizar custos, sem medir o tempo de apresentação.

A segunda rodada executa diretamente ADD HL,rr, INC/DEC rr, LD rr,nn, LD r,n e as operações de ALU com imediato. LDI/LDD, OUTI/OUTD e suas variantes com repetição agendam as transferências sem reexecutar a instrução a cada ciclo. O decodificador comum ainda calcula os flags e decide a repetição.

| Modo sem janela | Antes | Depois | Ganho em FPS |
| --- | ---: | ---: | ---: |
| CPU | 1,390 ms | 1,320 ms | 5,3% |
| Lote que simula TAB com GPU | 1,185 ms | 1,125 ms | 5,3% |

Quatro rodadas por versão e modo, nas mesmas condições de Green Hill. Os hashes de estado, áudio e imagem final coincidiram. Uma comparação temporária de 4.096 casos (256 opcodes base e 256 ED, oito estados iniciais, com WAIT) encontrou os mesmos registradores e sinais de barramento em 36.541 T-states. Os 103 testes passaram, incluindo sete novos casos de WAIT e restauração.

Na cópia instrumentada com janela, GPU Direct3D 12 e monitor a 60 Hz, repetimos as oito ativações completas descritas acima. A mediana passou de 820,4 para 850,9 FPS (+3,7%). A primeira ativação marcou 739 FPS e as sete seguintes ficaram entre 850 e 855 FPS, arredondados. As medições com janela comparam sessões distintas e não incluem saída de áudio.

## VDP do Master System e Game Gear

Comparamos a integração de `fetchTile()` e `clockMode4()` pelo compilador e um atalho para o apagamento horizontal. Mantivemos ambos. Depois das colisões da borda direita, um avanço de um ou dois dots pode conter no máximo uma busca par. O atalho exclui a janela dos eventos de HBlank, a mudança de linha e os pulsos ativos do Light Phaser. O caminho geral e o atalho compartilham a seleção de buscas e acessos à VRAM.

| Green Hill sem janela | Antes | Depois | Ganho em FPS |
| --- | ---: | ---: | ---: |
| CPU | 1,316 ms (760 FPS) | 1,295 ms (772 FPS) | 1,6% |
| Lote que simula TAB com GPU | 1,120 ms (893 FPS) | 1,063 ms (940 FPS) | 5,3% |

Na comparação final intercalada, cada versão executou quatro rodadas de 480 quadros por modo. Estado final, PCM e RGBA final coincidiram. Os 103 testes passaram. Novos casos verificam os slots de escrita da VRAM nos dots 280, 314 e 336 com composição normal e adiada.

Com janela e Direct3D 12 a 60 Hz, a mediana das oito ativações passou de 850,9 para 926,4 FPS (+8,9%). A primeira marcou 832 FPS e as sete seguintes ficaram entre 922 e 931 FPS. Usamos a mesma cópia instrumentada, sem saída de áudio, em sessões diferentes. A comparação intercalada sem janela isola melhor o ganho da VDP. As medições de velocidade cobrem o Master System.

## Perfil após a otimização da VDP

Repetimos os quadros 1.321 a 1.800 com seis rodadas de velocidade por modo no núcleo Release e outras seis por modo com símbolos e amostragem. Alternamos a ordem dos três modos. As 36 rodadas reproduziram os ciclos, o estado final, o PCM e o RGBA final da referência.

| Modo sem janela | Mediana por quadro | FPS equivalentes | Amostras |
| --- | ---: | ---: | ---: |
| CPU | 1,295 ms | 772 | 6.933 |
| Captura dos 480 rasters para GPU | 1,069 ms | 936 | 5.787 |
| TAB simulado, 60 rasters em 480 quadros | 1,060 ms | 944 | 5.645 |

| Componente | CPU | Captura para GPU | TAB simulado | Tempo estimado por quadro no TAB |
| --- | ---: | ---: | ---: | ---: |
| Z80 | 43,27% | 50,28% | 51,62% | 547 µs |
| VDP | 42,86% | 32,56% | 31,48% | 334 µs |
| PSG | 6,05% | 7,51% | 7,53% | 80 µs |
| Runtime e sem atribuição | 4,56% | 5,53% | 4,96% | 53 µs |
| Placa e sincronização | 1,65% | 2,30% | 2,55% | 27 µs |
| Barramento | 1,62% | 1,82% | 1,85% | 20 µs |

As porcentagens são médias das seis distribuições por modo. No TAB, as maiores funções foram `Z80::tick()` (27,51%), `SegaVDP::runMasterTicks()` (15,81%), `Z80::continueFetch()` (9,24%), `SN76489::tick()` (5,92%) e `SegaVDP::clockMode4()` (5,50%). A atribuição por linha pode variar com a otimização do compilador.

O núcleo precisa economizar aproximadamente 60 µs por quadro para atingir 1.000 FPS nesse lote. Um próximo experimento seria reduzir a cópia do histórico de micro-operações em `Z80::tick()`, comparando os sinais por T-state e a restauração de snapshots. A amostragem indica onde investigar, sem prever o ganho.

Na repetição com a janela instrumentada a 60 Hz, Direct3D 12 e sem saída de áudio, as oito ativações do TAB em Green Hill tiveram mediana de 923,7 FPS emulados. A primeira marcou 897 FPS e as outras sete ficaram entre 923 e 930 FPS. A sessão anterior havia marcado 926,4 FPS de mediana. São janelas de medição diferentes das rodadas de 480 quadros sem apresentação.

## Z80 por ciclo de máquina

`tick()` continua avançando exatamente um T-state. `runCycles()` usa o mesmo sequenciador e pode percorrer as fases de um ciclo de máquina até consumir o orçamento. Quando há tempo para uma busca M1 ou leitura inteira, as fases usam entradas constantes da tabela. Cada fase atualiza os pinos e chama o barramento, que pode mudar WAIT durante a chamada. Mantivemos o histórico das micro-operações e o formato dos snapshots.

| Green Hill | Antes | Depois | Ganho em FPS |
| --- | ---: | ---: | ---: |
| CPU sem janela | 772 | 858 | 11,1% |
| TAB simulado sem janela | 946 | 1.058 | 11,8% |
| TAB com janela e GPU | 924 | 1.025 | 10,9% |

Na comparação intercalada sem janela, as medianas de quatro rodadas por modo e versão passaram de 1,295 para 1,166 ms na CPU e de 1,057 para 0,945 ms no lote que simula TAB. Os hashes de estado, PCM e RGBA final coincidiram. Na janela instrumentada a 60 Hz com Direct3D 12 e sem saída de áudio, as oito ativações completas mediram entre 1.021 e 1.027 FPS emulados no trecho de Green Hill. A referência com janela foi a sessão anterior.

Os 103 testes passaram. A auditoria compara chamadas individuais e lotes de até 64 T-states com WAIT, BUSREQ e NMI gerados pelo barramento. Uma comparação temporária entre versões verificou os pinos e dois snapshots em cada um de 4.096 casos de 64 T-states, com restauração no meio da execução. Nenhuma divergência foi detectada.
