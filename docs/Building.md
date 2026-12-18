# Compilação e testes

O projeto requer **CMake 3.16+**, um **compilador C++17** e **Git**.

## Aplicação completa

A primeira configuração baixa revisões fixadas de SDL3 e Dear ImGui e precisa
de acesso à internet. No Linux, instale também os pacotes de desenvolvimento
do backend de vídeo escolhido, como X11 ou Wayland.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
```

Para MinGW no Windows, acrescente `-G Ninja` ao primeiro comando. O Ninja
deve estar disponível no PATH, junto do compilador.

O executável é gerado em `bin/` ou `bin/Debug/` quando o gerador oferece
múltiplas configurações. Para uma compilação Release, use `Release` no lugar
de `Debug` nos comandos correspondentes.

Para jogar e avaliar continuidade de áudio, prefira **Release**. A emulação
por T-state/dot precisa produzir cada quadro dentro do prazo do console;
uma compilação Debug sem otimizações pode não sustentar tempo real, mesmo
quando todos os testes funcionais passam. As duas configurações continuam
disponíveis em pastas de build separadas.

## Núcleo sem interface gráfica

Esta configuração compila a CPU, o carregamento de ROMs e os sistemas sem
baixar SDL3 ou Dear ImGui. Os testes não precisam de janela ou dispositivo de áudio.

```sh
cmake -S . -B build-core -DR2SEGA8_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build build-core --config Debug --parallel
ctest --test-dir build-core -C Debug --output-on-failure
```

Use pastas de build distintas para configurações com e sem interface, ou
para compiladores diferentes.

## Benchmark do Master System, Game Gear e SG-1000

O alvo opcional `core_benchmark` usa uma ROM gerada em memória e cenas
sintéticas em Mode 4 (Master System e Game Gear) e Graphics II (SG-1000).
No SG-1000, os sprites têm tamanho de 16×16 e ampliação de 2×. A carga
da VRAM respeita os slots do TMS9918 e ocorre antes da medição.
Para medir em Release com Ninja, execute na raiz do projeto

```sh
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target core_benchmark
./build-release/core_benchmark
```

No Windows, o executável tem extensão `.exe`. A primeira medida usa o VDP
isolado com três ticks por chamada. A segunda inclui a Z80, a placa e a
coleta do áudio, sem apresentação gráfica. Cada medida descarta 30 quadros
de aquecimento e informa a mediana de nove blocos de 30 quadros em ms/quadro.

Para medir a Z80 isoladamente, execute `./build-release/core_benchmark --z80`.
Cada bloco de 59.736 T-states equivale à duração de um quadro NTSC com
clock normal. O teste separa operações em registradores, memória e portas,
instruções indexadas e HALT. O barramento usa 64 KiB de RAM e o hash inclui
a memória e o estado da CPU, inclusive a fase da instrução em andamento.

Para medir o SN76489 isoladamente, execute `./build-release/core_benchmark --psg`.
Cada quadro sintético usa 59.736 clocks, três tons e ruído branco sincronizado
com o terceiro tom. A saída é de 48 kHz, em mono no Master System e SG-1000
e em estéreo no Game Gear. O hash cobre o último bloco PCM. A medição do
core completo também exercita escritas frequentes na porta do PSG.

Para comparar a sincronização das três placas, execute
`./build-release/core_benchmark --clocks`. O teste mede o core com a Z80
a 100%, 137% e 200%, mantendo a duração de cada quadro em ciclos da placa.
Compare apenas execuções do mesmo sistema e percentual. A ROM sintética
escreve no PSG conforme a Z80 avança, por isso o áudio e o estado podem
mudar entre velocidades.

Compare as versões na mesma máquina e com o mesmo compilador, alternando
a ordem de execução. Confira os hashes da imagem RGBA final do VDP, do
estado final da placa e do último bloco PCM antes de comparar os tempos.
O teste `sega_vdp_tests` também compara avanços em blocos com chamadas de
um tick em Master System NTSC, PAL e Game Gear. No SG-1000, o teste
`tms9918_snapshot_audit_tests` compara os quatro modos gráficos com e
sem a opção de sprites ilimitados.

## Validação adicional da CPU

O teste `z80_control_tests` verifica a primeira busca M1 durante a execução
normal e em HALT. Ele mantém IRQ ativa durante WAIT, restaura o estado em
T2 e confirma uma única leitura em T3 antes do reconhecimento da interrupção.
Na sequência EI, INC B, altera o opcode na memória após T3 e restaura
um snapshot da CPU. Confirma que T4 usa o byte já lido, atualiza os flags e o
registrador interno Q e só então permite o reconhecimento da IRQ.
Também verifica uma NMI pendente após 256 prefixos consecutivos e uma
leitura de 16 bits que passa de FFFFh para 0000h. Nesse último caso, o
teste restaura a CPU durante BUSACK, altera a memória nos dois endereços
e verifica se apenas o byte ainda pendente reflete a mudança.

Para JR, o teste de controle cobre as quatro condições e o salto
incondicional. Ele verifica a passagem do PC por 0000h e restaura a CPU
em BUSACK antes dos cinco T-states internos. PC e WZ só recebem o destino
no último T-state de um salto tomado.

O teste `z80_wait_snapshot_tests` inclui a segunda busca M1 de uma instrução
com prefixo DD, a leitura do deslocamento de JR e DJNZ e a fase de espera
das instruções IN A,(n) e OUT (n),A.

Os testes locais são executados pelo CTest. Os vetores SingleStepTests e
os exercitadores ZEXDOC/ZEXALL são opcionais e precisam ser obtidos separadamente.
Os comandos e limites dessa validação estão em [Z80.md](Z80.md).

## Diagnóstico externo do VDP do Master System

O alvo `sms_vdp_diagnostic` executa, sem SDL, os 55 resultados numéricos das
três primeiras páginas do [SMS VDP Test](https://github.com/FluBBaOfWard/SmsVdpTest).
O executor usa NTSC, pulsa o botão 1 e lê os resultados na RAM; 21 é aprovado
apenas quando a ROM identifica NTSC. Os testes 20 e 37–40 não existem nesta
sequência. A página adicional de medições de HCounter não é avaliada.
A ROM e o montador são obtidos separadamente e ficam fora das fontes versionadas.

Para reproduzir a ROM usada nesta medição, em PowerShell, a partir da raiz:

```powershell
git clone https://github.com/FluBBaOfWard/SmsVdpTest.git build/sms-vdp-test-source
git -C build/sms-vdp-test-source checkout 490c00b38c83012dee5a7a582097f080c210a3e7
git clone https://github.com/vhelin/wla-dx.git build/wla-dx-source
git -C build/wla-dx-source checkout e96defaff17b09e6eda90b47cd62f9cb3f05c51d
cmake -S build/wla-dx-source -B build/wla-dx-build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/wla-dx-build --target wla-z80 wlalink
Push-Location build/sms-vdp-test-source
& ../wla-dx-build/binaries/wla-z80.exe -o object.o testmain.asm
Set-Content -Encoding ascii linkfile "[objects]`nobject.o"
& ../wla-dx-build/binaries/wlalink.exe -d -S linkfile VDPTest.sms
Pop-Location
cmake --build build-core --target sms_vdp_diagnostic
build-core/sms_vdp_diagnostic.exe build/sms-vdp-test-source/VDPTest.sms
```

Configure `build-core` conforme a seção anterior. A ROM gerada tem 32768 bytes
e SHA-256 `353e6d2522ae50a3bdea9ed393698b682e5d32a55e6b98bffa10bb21f23319a5`;
o executor verifica tamanho e FNV-1a antes de usar os endereços específicos
desta compilação. Código de saída 0 significa que todos passaram, 1 que houve
falhas, 2 que a entrada é inválida ou a execução ficou incompleta e 77 que a
ROM não foi encontrada. Um limite
de 1800 quadros evita espera infinita. O CTest registra cada um dos 55 resultados
individualmente, incluindo as falhas conhecidas. Por padrão procura a ROM em
`<pasta-de-build>/sms-vdp-test-source/VDPTest.sms`; configure
`-DR2SEGA8_SMS_VDP_TEST_ROM=<caminho>` para usar outra localização. Sem a ROM,
os 55 testes são marcados como não executados; uma ROM incorreta causa falha.
Cada teste executa a ROM novamente; use `ctest --parallel` para reduzir o tempo.

Medição inicial em 05/11/2026, Windows x64, Release: 45 passaram e 10 falharam.
Após implementar o latch TH e o contador horizontal, a mesma ROM passou em
**49 testes e falhou em 6**: 25 (instante de mudança do VCounter), 32 e 34
(instante das interrupções de quadro e linha), 35 (instante do flag VINT),
46 (colisão fora da área visível) e 52 (instante de colisão). Os testes 23,
24, 30 e 60 passaram nesta medição. A fase exata do contador e dos eventos
do VDP continua sujeita a investigação; esses resultados não são uma pontuação
geral de precisão ou validação dos demais consoles.

Após o ajuste dos instantes de HBlank, VCounter e VINT, a mesma execução
registra **51 aprovados e 4 falhas**. Os testes de temporização 25, 34 e 35
passaram; o teste 32 (fase da interrupção de quadro) continua falhando. Os
testes de sprites 46 e 52 também falham e o teste 60, que antes passava,
passou a falhar após a alteração de fase. A ordem e fase dos eventos continuam
aproximadas e exigem mais comparação com hardware; o VDP é compartilhado pelo
Game Gear, que não foi validado por essa ROM. Testes locais verificam os novos
limites como regressão, mas não são uma referência independente de hardware.

Nova medição após alinhar o flag de overflow à janela do VINT: **52 aprovados,
3 falhas**. O teste 60 voltou a passar; permanecem os testes 32, 46 e 52. No
segundo trecho do teste 32 a ROM espera o HCounter `84` depois da interrupção
de quadro e o emulador registra `81`; isso ainda não identifica por si só se
a diferença está na fase da IRQ, no reconhecimento pelo Z80 ou em ambos.

Após ajustar a fase da colisão no perfil Master System, a ROM registra **53
aprovados e 2 falhas**: 32 e 46. O teste 52 passa com uma aproximação de dez
dots entre o pixel processado e o latch da colisão; a posição visual é mantida.
Essa aproximação ainda não modela uma fila de pixels nem alterações de
registradores durante esse intervalo e não foi validada no Game Gear.

Após ajustar o VBlank do Master System, a ROM registra **54 aprovados e
1 falha**. O teste 32 lê `$82` e `$84` depois das duas IRQs e o teste 35
passa nas leituras antes e depois de o bit de status aparecer. Na origem do
raster do emulador, o bit é atualizado no dot 317 e a IRQ fica pendente no
dot 318 se o bit ainda estiver ativo. Uma leitura da porta BF entre os dois
eventos reconhece o VBlank e evita que o mesmo evento acione INT. Uma ROM
sintética verifica os dois caminhos, inclusive ao restaurar o estado salvo
entre o latch e a IRQ.

### Investigação do caso 46

O teste 46 coloca dois sprites no Y bruto `$F0`, marca o fim da tabela de
atributos dos sprites (SAT) com `$D0` e envia 256 bytes ao VDP. A rotina só
reescreve os atributos dos dois primeiros sprites. Ela também reativa a tela
em `R1`, lê `$BF` para limpar os flags e aguarda o contador vertical passar
por `$11` e depois `$10` antes de ler o resultado.

Nos [experimentos em hardware de JoppyFurr e enik2](https://www.smspower.org/forums/19415-OffScreenSpriteCollisionDetectionBehaviour),
o simples movimento de sprites pela borda no SMS PAL deixou `COL` zerado.
Já o caso 46 foi sensível aos bytes `SAT+$84` e `SAT+$89`, herdados da sequência
anterior, e ao momento em que a tela era habilitada. Uma
[captura do barramento de um Game Gear VA5](https://www.smspower.org/forums/10695-SMSVDPTester?start=50)
identificou leituras de refresco da SAT durante o apagamento em Mode 4. É uma
pista para a origem dos dados que chegam ao circuito de colisão. A captura
ainda não determina como esses dados acionam `COL` no Master System.

Para observar a sequência exata no emulador, use a ROM identificada acima.

```powershell
build/sms_vdp_diagnostic.exe build/sms-vdp-test-source/VDPTest.sms --trace-46
```

Na revisão 108680b, no perfil NTSC, a tela é reativada na linha 168, dot 0, com `SAT+$84=$70`
e `SAT+$89=$41`. A leitura de limpeza devolve `$00` no dot 37 da mesma linha.
A leitura final ocorre na linha 16 do quadro seguinte e devolve `$80`
(VBlank com `COL` zerado). As posições do trace são registradas ao final do
T-state emulado.

Em uma compilação experimental, estender a detecção normal de colisão do
Mode 4 às linhas fora da área ativa acionou `COL` na linha 243, dot 138. O
diagnóstico externo registrou 55 aprovados. O teste de controle do núcleo
também passou a sinalizar colisão entre sprites inteiramente fora da área
ativa com a tela já ligada, em desacordo com as observações em hardware.
Essa extensão foi descartada.

### Reativação da tela no SMS1

O caso 46 agora passa mantendo a colisão normal limitada aos pixels ativos.
O trace mostra a tela desligada a partir da linha 112 e reativada no limite
da linha 168. O modelo arma uma colisão única para o início da linha 169,
após a leitura de limpeza. O resultado de `$BF` passa de `$80` para `$A0`.
Resultado em Release sem GUI com a ROM configurada, **55/55 diagnósticos
e 85/85 casos de CTest**, sem exclusões adicionais.

A explicação é uma hipótese de trabalho. O refresh de oito linhas observado
no GG sugere testar se um byte da SAT pode ser interpretado como Y durante
o apagamento. Para a fase observada, o modelo usa o índice 4 no bloco
`$80` da SAT. A fileira é `(3 - Y) & 7`. A linha candidata `Y + fileira`
precisa cair no intervalo em que a tela ficou desligada. O número do tile
vem do atributo desse índice e os quatro planos usam a máscara normal de R6.
Uma fileira opaca representa a hipótese de dados repetidos no circuito de
colisão. Isso não desenha sprites nem altera o overflow.

Com Y igual a `$70`, a fileira é 3. Nessa fileira, os únicos padrões
transparentes do banco da ROM são `$00`, `$0E` e `$3F`. Já o padrão
`$41` tem pixels nas fileiras 2 a 7. As duas observações explicam as
faixas publicadas por enik2. O comando `--trace-46` também varia cada byte
em cópias independentes do VDP, antes do primeiro pixel após a reativação.
Foram 42 resultados com COL em 256 valores de `+$84` e 253 em 256 de
`+$89`, sem divergências. As faixas ajudaram a construir o modelo e
servem como regressão. A validação independente em outros cenários segue aberta.

A aproximação usa o conteúdo da SAT na retomada, sem reproduzir cada
leitura durante o apagamento. Aplica-se ao Master System em Mode 4 com
sprites 8×8 sem zoom, R5 bit 0 ativo e retorno no fim do HBlank ou dot 0
de uma linha múltipla de oito. A fase, o índice e o instante exato do latch
ainda precisam de medição no SMS1. O Game Gear mantém seu comportamento.

Para isolar o mecanismo em hardware, o experimento é medir o bit `$20` de
`$BF` após habilitar a tela, variando apenas um byte da SAT por execução e
depois variando a fase da escrita em `R1`, com a revisão do VDP identificada.

### Estados do Master System e Light Phaser

O Master System grava e aceita somente a versão 5 e o Game Gear somente a
versão 2. O SG-1000 permanece na versão 1. Os estados anteriores do SMS e
GG não contêm os dados das buscas em andamento. Arquivos incompatíveis
são rejeitados antes de aplicar os componentes.

O bloco de vídeo do SMS inclui o início do apagamento, a colisão pendente,
a duração restante do pulso óptico (0 a 64 dots), o valor capturado pelo
sensor e o sinal de captura pendente. A placa conserva a porta de controle
e o HCounter já transferido. A mira e o gatilho vêm da entrada atual,
inclusive após a troca de placa ao carregar um slot.

Em `master_system_state_tests`, um fundo branco com mira em (2, 0) ilumina
o sensor até x=7. TH volta ao nível alto no ciclo 48, inclusive ao restaurar
durante o pulso. O teste compara $DD e $7F em NTSC e PAL. Em `sega_vdp_tests`,
uma captura ainda pendente é entregue uma única vez após a restauração.

### Integridade da restauração

`state_atomicity_tests` introduz um dot inválido no vídeo e uma taxa de
amostragem inválida no PSG, em ensaios separados com checksum recalculado
nos três sistemas. A restauração só começa após validar vídeo e som. A CPU
valida seus dados antes de alterar os registradores. Cada rejeição deve
preservar o estado serializado e produzir o mesmo PCM e estado de uma
placa de controle após mais 4.096 ciclos.

### Temporização do Mode 4

O mapa de acessos usa como referência de software o [VDP do Mesen](https://github.com/SourMesen/Mesen2/blob/master/Core/SMS/SmsVdp.cpp).
O dot zero do R2SEGA8 corresponde ao primeiro pixel ativo. A busca do fundo
começa oito dots antes da célula, com mapa na fase 0 e pares de planos nas
fases 4 e 6. A CRAM continua sendo consultada por pixel. A primeira célula
é carregada em conjunto no dot zero e o limite da trava vertical em X=192
pode recarregar uma célula dividida pelo scroll fino.

O VDP amostra os Y da SAT em pares, começando pelos primeiros 16 na margem
anterior. A seleção é consolidada no dot 256. Os oito sprites físicos têm
buscas separadas de X/nome e planos nos intervalos 256–278 e 290–312.
Os extras visuais continuam fora dos slots físicos. O estado inclui as
buscas parciais e o pedido da CPU. Um novo pedido de VRAM substitui o
pendente. A inicialização antes do primeiro tick, o apagamento, os modos
legados e a escrita da CRAM mantêm acesso imediato. Essas escolhas ainda
precisam de comparação temporal com hardware.

`sega_vdp_tests` verifica as janelas de VRAM, a troca do buffer de leitura,
os pixels já buscados e o replay entre pares de planos. `master_system_input_tests`
alinha uma instrução IN com a borda de VBlank em NTSC e PAL, a 100% e 125%,
e compara a continuação com EI/HALT, Pause e restauração antes da leitura.

### Diagnóstico Multicolor do SG-1000

Para gerar as duas ROMs de 16 KiB, execute a partir da raiz do projeto.

```powershell
cmake --build build --target sg1000_vdp_tests
./build/sg1000_vdp_tests.exe build/p1-roms
```

Cada ROM inicializa a VRAM de teste, espera VBlank e emite 228 pares de
escritas. O intervalo entre pares é 46 T. Os períodos de 61 e 73 T passam
por todas as fases de uma linha NTSC de 228 T. A ROM lê os 456 bytes para
$C000–$C1C7 e termina em HALT. Verde indica que a última posição recebeu
$A5 e vermelho indica que ela ficou por preencher.

| ROM | Entre escritas do par | Previsão no R2SEGA8 | Cor |
|---|---:|---:|---|
| `multicolor-15t.sg` | 15 T | 440/456 | Vermelho |
| `multicolor-27t.sg` | 27 T | 456/456 | Verde |

A [reconstrução do openMSX](https://openmsx.org/vdp-vram-timing/vdp-timing-2.html)
e os tempos nominais da TI divergem na borda horizontal. Na varredura de
684 fases iniciais, 69 excedem 38 ticks e 48 excedem 45 ticks. A contagem
de 169 em 1.368 pedidos de [TMS9918Audit.md](TMS9918Audit.md) também inclui
a segunda escrita logo após cada conclusão. O mapa atual prevê lacunas em
7–29, 35–55 e 311–341 nos ciclos do diagrama. As ROMs verificam a previsão
do modelo. Para decidir entre as interpretações, registrar o resultado das
duas ROMs no mesmo SG-1000 NTSC, incluindo a revisão do chip. Se ambas
forem verdes, investigar primeiro a arbitragem na borda.
