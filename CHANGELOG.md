# Changelog

Todas as mudanças notáveis do R2SEGA8 são documentadas aqui.

## Em desenvolvimento

- Adicionado **Display > Render** com Software, DirectX 11, OpenGL e Vulkan.
  Cada troca recria a janela nativa para evitar falhas na passagem de
  OpenGL para Vulkan e no retorno ao Software.
  A escolha manual persiste entre sessões. Os perfis de emulador e jogo
  agora incluem o renderizador e continuam aceitando as versões 1 e 2.
- A emulação do próximo quadro pode ocorrer em paralelo à apresentação
  do quadro anterior pela SDL.

- Adicionados Smooth Dithering e Enable Transparency ao menu Display para
  Master System e Game Gear em Mode 4. Os filtros podem ser combinados e
  salvos por jogo ou globalmente. Perfis da versão 1 continuam compatíveis.

- A Z80 agenda diretamente os cinco T-states internos de JR quando o
  salto é tomado e o ciclo de porta de IN A,(n) e OUT (n),A. Isso evita
  repetir a decodificação após a leitura do operando.
- A Z80 conclui instruções sem prefixo de quatro T-states no fim da
  própria busca M1, sem reprocessar a busca pelo sequenciador.
  A leitura continua em T3 e os efeitos nos registradores ocorrem em T4.

- A Z80 agenda a primeira busca M1 diretamente quando nenhuma interrupção
  é aceita. Isso evita uma suspensão do decodificador por instrução e mantém
  a leitura do opcode em T3, inclusive durante HALT.
- A Z80 evita repetir a decodificação entre leituras consecutivas de
  operandos imediatos e na busca que segue o primeiro prefixo CB, ED, DD
  ou FD. Cada byte continua usando seu próprio ciclo de barramento.
- Em HALT, a Z80 conclui a busca M1 sem retomar o decodificador. A leitura
  da memória, o refresh e a amostragem de interrupções mantêm a cadência.
- O benchmark ganhou a opção `--z80`. Os testes cobrem IRQ durante WAIT,
  restauração no meio de M1 e NMI após uma sequência longa de prefixos.

## v0.6.5

### Save states e rewind

- O Master System exige **save states v5** e o Game Gear exige **v2**.
  Esses formatos preservam as buscas de vídeo em andamento e o acesso
  pendente à VRAM. O SG-1000 continua usando o formato v1.
- As três placas validam os componentes antes de aplicar o estado. A rejeição
  de um arquivo com dados inválidos de vídeo ou áudio preserva a execução
  atual e o áudio que aguardava reprodução.
- O Master System preserva o pulso do Light Phaser e a captura do contador
  horizontal. Ao carregar um slot, a placa recebe a mira e o gatilho atuais
  antes do primeiro ciclo.

### Vídeo e controles

- No Mode 4 do Master System e Game Gear, o VDP busca o mapa e os dois pares
  de planos do tile em fases distintas. Durante a imagem ativa, acessos da
  CPU à VRAM aguardam um slot livre. A paleta continua sendo consultada por
  pixel, inclusive em mudanças de cor no meio da linha.
- O VDP lê as posições verticais dos sprites em pares e separa as buscas de
  posição horizontal, nome e padrões dos oito sprites físicos. A opção de
  sprites ilimitados mantém os extras fora dos slots físicos.
- Ajustada a colisão de sprites quando a tela do Master System volta a ser
  ativada. O modelo reproduz o caso 46 do SMS VDP Test. A primeira célula
  da linha, a trava de scroll em X=192 e o comportamento durante o apagamento
  ainda usam aproximações.

### Desempenho e áudio

- Master System e Game Gear calculam os dots completos a partir da fase do
  clock, reutilizam cores RGBA e máscaras dos registradores e atualizam a
  decodificação dos padrões ao escrever na VRAM.
- O TMS9918 do SG-1000 prepara os pixels dos sprites após buscar os padrões
  da linha. As colisões continuam sendo sinalizadas no dot correspondente,
  inclusive nas bordas. O avanço do clock respeita a preparação dos pedidos
  da CPU e os slots de acesso à VRAM.
- A sincronização da Z80 com os periféricos usa um acumulador de fase no
  overclock fracionário. A execução normal e o depurador compartilham o
  cálculo de ciclos. As atualizações de IRQ e WAIT têm menor custo de chamada.
- O SN76489 evita recalcular a mistura em escritas e transições que mantêm
  o nível de saída. O Game Gear reutiliza a contribuição por clock de cada
  lado do estéreo. A integração PCM permanece por clock, com o mesmo filtro
  de DC e o mesmo atraso de READY.

### Diagnósticos e documentação

- Novo alvo opcional `core_benchmark` para medir vídeo e placa completa.
  As opções `--clocks` e `--psg` medem a sincronização e o áudio isolado.
- Ampliados os testes de restauração, temporização de portas, interrupções,
  Light Phaser, misturador, sprites e equivalência de clocks de 100% a 200%.
  Os 55 diagnósticos numéricos do SMS VDP Test passaram na ROM documentada.
- Adicionados o rastreamento do caso 46 e os diagnósticos Multicolor do
  SG-1000. A arbitragem na borda horizontal ainda precisa de confirmação em
  hardware. Consulte [os procedimentos e limites](docs/Building.md).
- Atualizados o logotipo e a documentação do projeto. Criada a estrutura
  da [lista de compatibilidade](COMPATIBILITY_LIST.md).

## v0.6.1

- A lista de consoles passa a incluir SG-1000, Master System e Game Gear.
  SC-3000 foi removido do seletor e do carregamento de ROMs, incluindo ZIP.

## v0.4.0

- Shaders experimentais no Windows: Gauss Scanlines, HQ2, CRT, CRT 3D e
  ScaleFX, disponíveis em Display > Shaders para consoles de mesa e Game Gear.
  Detalhes e limitações estão em docs/SHADERS.md.
- Abertura de ROMs em arquivos ZIP pelo seletor ou arrastar e soltar. A primeira
  ROM SG/SC/SMS/GG do arquivo é carregada; são aceitas entradas sem compressão
  ou com DEFLATE. ZIP64, arquivos criptografados e multidisco não são suportados.
- Master System: contador horizontal e captura pelas linhas TH dos controles,
  incluindo espelhos das portas. A versão 2 dos save states preserva esses dados;
  estados da versão 1 continuam legíveis, mas versões anteriores do emulador
  não abrem os novos estados.
- Ajustados os instantes de HBlank, interrupções, contador vertical, overflow e
  colisão de sprites no VDP. O atraso de colisão no Master System é uma
  aproximação; alterações de registradores durante esse intervalo ainda não
  são modeladas por uma fila de pixels.
- Adicionado executor opcional e sem interface para o SMS VDP Test. Na ROM
  documentada, 53 dos 55 testes passaram; permanecem pendentes a fase da
  interrupção de quadro e a colisão fora da área vertical ativa. Instruções,
  resultados e limites estão em docs/Building.md.
- Save State, Load State e Rewind disponíveis para Game Gear, com três slots e atalhos F5/F6.

- Save State e Load State também disponíveis para Master System, com os mesmos
  três slots e atalhos F5/F6. O estado exige a mesma ROM e perfil NTSC/PAL.


## v0.2.5

- Display > Console Profile oferece Auto, NTSC e PAL para o Master System.
  Auto seleciona PAL para ROMs com indicação de Europa ou Austrália no nome e
  NTSC nos demais casos; mudar o perfil reinicia o jogo carregado. A opção fica
  desabilitada enquanto um jogo de SG-1000 está aberto.
- Perfil PAL do Master System com 313 linhas, contador vertical PAL e clocks de
  CPU e PSG correspondentes, a aproximadamente 49,70 Hz. Corrigido o piscar
  das primeiras linhas de The Addams Family (Europe).
- VSync mantém a cadência de emulação do console em monitores mais rápidos,
  repetindo quadros de apresentação quando necessário. Testes cobrem os perfis,
  o contador PAL e a disponibilidade do menu.

- File > Recent Files reúne até dez ROMs carregadas com sucesso, com as mais
  recentes primeiro; o seletor volta à última pasta de ROM disponível. Histórico
  e pasta são persistidos em resources/config.ini.
- Save State e Load State para SG-1000, com três slots por ROM e atalhos F5/F6.
  Os estados incluem CPU, vídeo, áudio e memória, com validação de integridade
  e compatibilidade antes da restauração.
- Display > Pixel Art adiciona o filtro da SDL para pixel art, mutuamente
  exclusivo com Bilinear Filter.

- Menu Display com tela cheia borderless em dois modos: imagem esticada para
  preencher a tela ou centralizada com a proporção do console preservada.
  O menu fica oculto em tela cheia; Esc retorna à última escala de janela.
- Display > Bilinear Filter usa o filtro linear do SDL3 quando ativado;
  desativado por padrão, preservando o filtro nearest.
- Hacks > Enable Unlimited Sprites controla o limite de sprites do TMS9918,
  ativado por padrão e preservado ao abrir ROM, reiniciar ou carregar estado.
- Avanço rápido também pode ser mantido pelo gatilho R2 de qualquer joystick,
  além do atalho TAB; a entrada não aciona botões do console.
- Menu Input com opções mutuamente exclusivas para inverter A/B ou alternar
  as funções de A, B, Turbo A e Turbo B no teclado e nos dois joysticks.
- Testes de interface e controles virtuais para as novas opções, incluindo
  filtros, tela cheia, restauração da janela e desconexão do joystick.


## v0.1.0

- Repasse do SG-1000: colisões nas bordas horizontais de sprites conforme o
  manual da TI, com testes de núcleo, restauração e leitura de status pelo Z80.
- Testes das portas não decodificadas e comparação das janelas VRAM da TI;
  divergências e medições pendentes em docs/TMS9918Audit.md.
- Testes e documentação atualizados para os ajustes locais de controles e VSync.

- Pause/Break alterna pausa manual; menus e seletor de ROM suspendem a emulação
  temporariamente, preservando a pausa manual ao fechar. Comunicação por callbacks.
- Pausa interrompe CPU/VDP/PSG, limpa áudio e suspende avanço rápido; retomada
  reinicia prazos e exclui o tempo pausado da média de FPS sem zerá-la.
- Testes de pausa manual dentro/fora dos menus, captura, repetição, descarga e FPS.

- FPS recalculados a cada quadro com a contagem atual, preservando a medição
  ao pressionar/soltar TAB ou alternar VSync, sem zerar o título nem esperar a janela completa.

- Corrigido gargalo de retomada das micro-operações do Z80 no MinGW x64:
  contexto sem SEH evita desenrolamento de pilha a cada acesso, preservando T-states.
- Avanço rápido executa até oito quadros por apresentação, consultando TAB e
  eventos entre eles. FPS emulados exibidos antes da ROM no título da janela.
- Contador de FPS com medição por tempo real e testes de atualização do título,
  troca de ROM e descarga. Medições e referências em docs/Performance.md.

- Display > VSync como primeira opção (ativada por padrão), com um quadro
  por apresentação e espera vertical da SDL, sem limitador adicional.
- Hacks > Enable Fast-Forward ativado por padrão: TAB mantido suspende VSync e
  sleep, silencia a saída de áudio e descarta PCM sem parar a emulação do PSG.
  Trocas de modo reiniciam prazos e limpam áudio ao entrar/sair do avanço rápido.
- Testes dos menus por callbacks e de TAB, incluindo captura, foco e minimização.

- Revisão do TMS9918: testes de hardware selecionam explicitamente quatro
  sprites por linha; sprites ilimitados permanecem habilitados por padrão.
- Protegida a seleção de sprites contra escrita além do banco após restaurar
  um estado saturado; novos testes de status/INT e snapshots por meio-dot.
  Referências e limites da revisão registrados em docs/TMS9918Audit.md.

- Revisão do Z80 com documentação oficial: corrigidos limites de BUSREQ em
  M-cycles internos, instante da notificação RETI e proteção de setState em
  instruções com prefixos pendentes. Novos testes de DMA, IM 0, WAIT e snapshots.
- Executor SingleStepTests passa a rejeitar validações sem vetores. Relatório
  da revisão e falhas de vídeo já presentes na base registrados em docs/Z80Audit.md.

- Board e placas concretas dos consoles movidas para Core; seleção dos consoles
  isolada em Systems/BoardFactory. SDL e suporte da Engine permanecem fora do Core.

- Corrigidas pausas artificiais de áudio causadas por tratar a fila de entrada
  vazia da SDL como underrun e reiniciar repetidamente a preparação de 40 ms.
- Engine passa a usar 59.736 T-states por quadro NTSC do SG-1000, equivalentes
  a 59,922743 Hz, com prazos racionais e recuperação limitada de pequenos atrasos.
- Reduzido o trabalho repetido do mixer/amostrador sem mudar o PCM de Wonder Boy
  na comparação offline de dez segundos.

- File > Reset (F12) reinicia a máquina com a ROM carregada e preserva os ajustes
  de áudio; File > Unload libera a máquina, limpa áudio e restaura o título.

- Menu Audio com ativação e volume de Master, Tone 1/2/3 e Noise, preservados
  durante a sessão e nas trocas de ROM, sem alterar o estado do hardware emulado.

- Áudio do SG-1000 com PSG SN76489AN: três tons, ruído periódico/branco,
  atenuação de 2 dB, divisor zero da variante TI e READY ligado a WAIT da CPU.
- Geração PCM mono a 48 kHz pelo clock emulado e reprodução SDL3, com fila
  limitada, limpeza ao trocar a ROM e recuperação após esvaziamento.
- Testes do PSG, integração CPU/VDP/PSG e reprodução com dispositivo SDL dummy.

- Corrigida a inicialização de The Castle (Japan): reconhecimento pelo tamanho e
  CRC-32 e suporte aos 8 KiB de RAM do cartucho em `8000–9FFF`, separados da RAM
  interna do SG-1000. Testes cobrem limites, ROM espelhada, isolamento da memória,
  reset e execução da CPU usando a RAM adicional.

- Seleção de ROM com carga imediata ao clicar, identificação pela extensão
  SG/SC/SMS/GG sem distinção de maiúsculas e remoção da etapa de confirmação.
- Drag-and-drop e caminhos de arquivo também carregam diretamente; falhas
  mantêm o diálogo aberto sem repetir tentativas ou substituir a ROM anterior.
- ZIP e identificação automática de BIN adiados; o seletor informa essa limitação.

- Janela principal dedicada ao vídeo, com MemoryInspector e callbacks de ROM/RAM
  preservados para futuras janelas de Debug.
- Menu Display com 1X–5X e Ctrl+1–5, padrão 3X, tamanho de vídeo separado do menu
  e apresentação centralizada com proporção preservada em toda a área disponível.
- Política de tamanho fixo com maximização: bloqueio de bordas/comando de resize
  no Windows e retorno ao preset para tamanhos normais arbitrários.
- Exclusive Fullscreen excluído do plano; tela cheia usa modos borderless.

- Controles do SG-1000: enum lógico, maps de teclado/gamepad, dois jogadores,
  analógico com zona morta e detecção inicial/hotplug pela SDL3.
- Portas DC/DD e espelhos ativos em zero, Start como Pause/Hold por NMI e
  turbo sincronizado aos quadros emulados, inclusive durante HALT/WAIT.
- Callbacks de eventos/disponibilidade mantêm Window independente do núcleo;
  foco, captura e diálogos liberam as entradas. Testes incluem controles virtuais.

- Aplicação temporal dos registradores do TMS9918: formato da célula preservado
  em trocas de modo e avanço dos latches de saída durante apagamento.
- Condição comum de habilitação de sprites para seleção, buscas, composição e
  colisão; novas fases de saída incluídas nos snapshots.
- Testes de alterações de R0–R7 entre dots/fetches, troca de slots com acesso
  pendente e ROM Z80 com mudanças de cor durante o raster.

- Sequenciador de VRAM do TMS9918: slots de CPU por modo, refresh, preparação
  de acessos, pré-busca adiada e substituição de pedidos rápidos sem fila.
- Fetches de nome, cor e padrão em fases por dot, com células de pré-busca,
  latches de saída e estado completo para retomada.
- Testes dos mapas de slots, escritas entre fases de background e ROMs Z80
  comparando transferências rápidas e espaçadas com o display ativo.

- Sprites do TMS9918 com seleção e buscas distribuídas por dot, SIZE/MAG,
  early clock, prioridade, transparência, colisão e flag/índice do quinto sprite.
- Limite de hardware de quatro sprites por linha e opção no núcleo para até 32,
  com fetch adicional por dot e estado completo para retomada.
- Testes de sprites, fases do fetch, snapshots e ROM própria com conferência
  de todos os pixels e reconhecimento de colisão/overflow pela ISR do Z80.

- Backgrounds Graphics II, Text e Multicolor do TMS9918, com máscaras e bancos
  de padrões/cores, caracteres de 6×8 e blocos de cor de 4×4.
- Testes de pixels e ROMs próprias dos quatro modos, com inicialização pelo
  Z80, conferência de VBlank/INT e exportação das imagens para revisão.

- TMS9918 inicial: VRAM de 16 KiB, oito registradores, portas de dados/controle,
  buffer de leitura, incremento de endereço e latches de controle.
- Raster NTSC e interrupção de VBlank ligados ao clock e a INT do Z80 no SG-1000,
  com decodificação dos espelhos de porta 80–BF.
- Background Graphics I e backdrop em quadros RGBA, apresentados por callback
  com textura SDL e filtro nearest, mantendo a janela independente do núcleo.
- Testes de VDP, integração Z80/VDP e apresentação; ROM própria de demonstração
  exportável com conferência de todos os pixels e atendimento de VBlank por uma ISR emulada.

- Interface desacoplada da emulação: `Window` e `FileManager` comunicam ações
  e consultas por callbacks; a `Engine` inspeciona ROMs, cria cartuchos e aciona a `Board`.
- Teste da janela independente do núcleo, incluindo erros de callbacks e notificação de saída.

- Limite provisório de 60 FPS na `Engine`, com pausa entre quadros e orçamento
  de CPU por quadro; controle de ritmo removido da janela e VSync desativado por enquanto.

- Classe base das máquinas renomeada de `System` para `Board`, com criação
  pela fábrica `createBoard()` e integração à `Engine`.

- Entrada da aplicação em `Emulator.cpp`, com inicialização e loop de emulação
  organizados em `Systems/Engine.cpp` pela classe `Engine` e seu método `run()`.

- Z80 NMOS em C++17 com execução por T-state, instruções básicas e prefixadas,
  interrupções, HALT, WAIT, BUSRQ/BUSACK e snapshots no meio de uma instrução.
- Execução do SG-1000 pelo barramento de ROM/RAM, orçamento exato de ciclos
  e notificação do barramento por T-state para a futura integração dos periféricos.
- Testes da ULA, flags, instruções, interrupções, fases de acesso e restauração;
  executores opcionais de vetores SingleStepTests e dos exercitadores ZEXDOC/ZEXALL.

- Seletor de unidades no diálogo de ROMs do Windows, com navegação para a raiz
  do disco selecionado e tratamento de unidades indisponíveis.

- Janela SDL3 com interface Dear ImGui, menu File > Open, Ctrl+O e abertura
  por arrastar arquivos. Seletor de ROMs com navegação por pastas e escolha do sistema.
- Leitura de ROMs brutas, sugestão por extensão e cabeçalho Sega, inspeção de
  ROM/RAM e preservação da máquina ativa em caso de falha no carregamento.
- Classes próprias para SG-1000, SC-3000, Master System e Game Gear. Primeiro
  mapa de memória do SG-1000 para ROM simples e RAM espelhada.
- CMake adaptado ao projeto e testes de carregamento, memória e interface.

## [0.0.1] - 2026-10-20

Primeira versão do R2SEGA8, ainda em desenvolvimento.
