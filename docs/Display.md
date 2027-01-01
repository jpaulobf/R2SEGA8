# Apresentação da janela

A janela principal apresenta o vídeo e os menus File, Options, Profiles, Debug e About.
O menu Options reúne System, Display, Audio, Input e Hacks.
Cartridge ROM e System RAM não são consultados nem desenhados nessa tela.
O callback `memory`, os tipos neutros de consulta e o desenho hexadecimal
foram preservados em `Window::MemoryInspector` para futuras janelas de Debug.

## Perfil do console

`Options > System > Console Region` seleciona Auto, NTSC ou PAL para o Master System.
Auto usa PAL para nomes de ROM iniciados por `(Europe` ou `(Australia` na
indicação regional e NTSC nos demais casos. Trocar o perfil com um jogo de
Master System carregado reinicia a máquina. O menu fica desabilitado com
SG-1000 ou Game Gear carregado. Sem ROM, o menu permite escolher a preferência.

## Filtros de Mode 4

No Master System e no Game Gear, **Options > Display > Smooth Dithering** suaviza
xadrezes de duas cores no fundo. **Options > Display > Enable Transparency** mistura
a cor de uma malha com a camada atrás dela em proporções iguais. O VDP
captura a cor do fundo e do sprite antes de resolver a prioridade. Assim,
cada pixel da malha pode revelar uma cor diferente. Em tiles prioritários
o efeito só se aplica onde há um sprite por baixo.

Os dois filtros procuram duas linhas consecutivas em fases opostas,
com pelo menos quatro pixels por linha para pontos individuais (4 × 2)
ou seis para pares horizontais (6 × 2). A busca acompanha o scroll
horizontal do fundo. A arte
intencional pode formar o mesmo padrão. Os dois filtros começam desligados
e podem ser selecionados por jogo. SG-1000 e modos legados não são afetados.

A composição visual ocorre antes do recorte do Game Gear, da escala e dos
shaders. O Light Phaser usa a imagem original. Ao ativar o primeiro filtro,
a captura começa nos próximos pixels emulados. Se o jogo estiver pausado,
retome a execução para obter um quadro completo.

Os save states em disco mantêm o quadro original e o formato anterior.
O rewind guarda o quadro apresentado. Alterar a seleção de filtros limpa o
histórico para evitar a reprodução de quadros com a configuração anterior.

## Renderizador

Em **Options > Display > Render**, logo abaixo de **VSync**, escolha Software, DirectX
11, OpenGL ou Vulkan. A SDL informa quais drivers estão disponíveis. Se um
driver falhar ao iniciar, o emulador usa Software e registra o erro no console.
A troca mantém a ROM em execução, recria a janela nativa e as texturas e
reaplica o VSync. A nova janela evita que o formato de pixel do OpenGL
interfira na criação da superfície do Vulkan ou na apresentação em Software.
Uma falha de inicialização permite tentar o mesmo driver de novo pelo menu.

**Options > Display > Render with GPU** começa desmarcado. No Windows com Direct3D 12,
a opção ativa a composição do VDP na GPU para SG-1000, Master System e Game Gear.
Desmarcar restaura o renderizador anterior. Escolher outro driver em **Render**
também desativa a composição na GPU. A troca preserva o jogo em andamento.

Scanlines e o recorte de 8 pixels à esquerda funcionam na GPU nos três consoles.
No modo 4 do Master System e do Game Gear, a GPU também aplica Smooth Dithering
e Enable Transparency. Os quatro efeitos podem ser combinados.

Os cinco [shaders](SHADERS.md) recebem a textura do VDP já filtrada.
Escolher **None** remove o pós-processamento e mantém a composição na GPU.
O [guia de migração para o R2MEGA](VDPGPU.md) descreve os passes e os testes.

A escolha manual fica em `resources/renderer.ini`. Sem preferência, a SDL
escolhe o driver inicial. A variável `SDL_RENDER_DRIVER` tem prioridade na
inicialização, inclusive sobre o perfil automático do emulador. Depois disso,
restaurar um perfil ou abrir uma ROM com perfil automático pode trocar o
renderizador da sessão.

Para testar as trocas no Windows com os quatro drivers disponíveis, execute
`build\profile_tests.exe --render-switches` em uma sessão gráfica. O teste
usa preferências temporárias e uma imagem sintética. Ele percorre 27 trocas
pelo menu, verifica o driver ativo e confere os pixels em Software.
Use `build\profile_tests.exe --gpu-switches` para alternar CPU e GPU e verificar
a preservação do estado da máquina e a restauração dos perfis. A suíte
padrão usa o driver de vídeo virtual da SDL.

## VSync e avanço rápido

`Options > Display > VSync` é a primeira opção do submenu Display.
Começa ativada. `Options > Hacks > Enable Fast-Forward` começa ativada e permite
acelerar enquanto TAB estiver pressionado. As preferências pertencem à sessão
da Engine e são consultadas/alteradas pela Window somente por callbacks.

| Modo efetivo | Execução e apresentação |
| --- | --- |
| VSync desativado | Clock original da placa, com prazos racionais e sleep; SG-1000 NTSC a aproximadamente 59,922743 Hz. |
| VSync ativado | A placa segue seu clock original. A SDL sincroniza a apresentação com o monitor, reapresentando a imagem anterior quando nenhum quadro novo estiver pronto. |
| TAB pressionado com fast-forward permitido | Até oito quadros por apresentação, sem VSync nem sleep; PCM descartado e saída silenciada. |

O lote de avanço rápido consulta eventos e entradas entre os quadros, permitindo
soltar TAB sem esperar a apresentação seguinte. Nenhum clock da máquina é
descartado; somente imagens intermediárias deixam de ser apresentadas.

Com ou sem VSync, atrasos curtos podem exigir até quatro quadros emulados antes
de uma apresentação. Em PAL (~49,7 Hz) numa tela de 60 Hz, alguns quadros ficam
visíveis por duas atualizações, o que pode deixar o scroll irregular.

## FPS no título

O título usa `R2SEGA8 | FPS : 59.92 | Nome da ROM.sg`. A Engine mede os
quadros emulados por segundo real e fornece a média parcial à Window por
callback a cada quadro, sem esperar fechar a janela de 500 ms. Quadros intermediários do avanço rápido também
entram na conta; chamadas de renderização sem emulação não entram.

Sem ROM, a indicação é zero e o nome do arquivo é removido. Carga e reset da
máquina reiniciam a medição. Trocas de modo, inclusive pressionar/soltar TAB,
preservam o valor e a contagem atual; o quadro seguinte já atualiza a média.
A renovação periódica da janela também preserva o último valor. A Window preserva o nome da ROM e só
atualiza o título nativo quando o texto muda. A análise do gargalo de execução
no MinGW está registrada em [Performance.md](Performance.md).

## Transições entre modos

TAB suspende temporariamente VSync sem apagar a preferência do menu. Soltar TAB
restaura o modo anterior. Captura pela interface, abertura de menus/diálogos,
perda de foco, minimização, reset e troca de ROM liberam a tecla memorizada.
Desativar a opção em Hacks também impede o avanço rápido. A fila de áudio é
limpa ao entrar e sair dele; os ajustes de volume/ativação são preservados e o
PSG continua sendo emulado. Turbo dos controles continua seguindo os quadros
emulados, inclusive em avanço rápido.

Entrar ou sair do avanço rápido reinicia os prazos. Alternar apenas o VSync
preserva a agenda da máquina.
Minimizar usa o limitador nativo mesmo com VSync selecionado, evitando depender
de apresentações suspensas para limitar o loop. Se a SDL rejeitar a ativação
de VSync, a Engine registra a falha e retorna ao ritmo nativo com a opção
desmarcada. A configuração do renderizador usa
[`SDL_SetRenderVSync`](https://wiki.libsdl.org/SDL3/SDL_SetRenderVSync).

Os testes de janela verificam os callbacks dos dois menus, a configuração SDL,
a suspensão temporária sem alterar a preferência e TAB através do ImGui/Input.
Os testes de entrada cobrem soltura, captura, modificadores, repetição, perda
de foco e minimização. A espera física pelo monitor precisa de teste com uma
janela real; o backend dummy não certifica sincronização de hardware.

## Pausa manual e menus

Pause/Break alterna a pausa manual quando há uma ROM carregada. Repetições
automáticas, atalhos modificados e eventos de outras janelas são ignorados.
O atalho continua disponível dentro de um menu, mesmo com captura do teclado.

Abrir menus ou o seletor de ROM solicita uma pausa temporária pelo callback
`menuPause`. Fechá-los libera somente essa solicitação: a execução continua
suspensa se Pause/Break tiver solicitado uma pausa manual. `Systems::PauseState`
mantém as duas origens independentes; a Window não conhece CPU, Board ou Engine.

Durante a pausa, a Engine mantém eventos e apresentação, sem avançar CPU,
VDP ou PSG. A saída de áudio é limpa, o avanço rápido é interrompido e as
entradas memorizadas são liberadas. Retomar inicia novos prazos para não
recuperar o tempo pausado. O contador de FPS preserva o valor e a contagem,
excluindo da média o tempo em que a emulação ficou suspensa.

## Escalas e proporção

Display oferece 1X, 2X, 3X, 4X e 5X, com atalhos Ctrl+1 até Ctrl+5.
A escala padrão é 3X. As dimensões indicam a área de vídeo em pixels:

| Escala | Vídeo SG-1000 |
| --- | --- |
| 1X | 256×192 |
| 2X | 512×384 |
| 3X | 768×576 |
| 4X | 1024×768 |
| 5X | 1280×960 |

A janela é centralizada no monitor atual ao abrir e a cada escolha de escala,
inclusive quando precisa restaurar uma janela maximizada. O monitor escolhido
é preservado durante a restauração assíncrona.

A altura da barra de menus é acrescentada ao tamanho cliente, sem retirar
pixels da imagem. A densidade de pixels da janela converte os presets para
as coordenadas lógicas do sistema; densidades fracionárias podem exigir
arredondamento de um pixel. A barra usa o tamanho real da fonte do ImGui.

O vídeo ocupa a maior área disponível abaixo do menu, sem o antigo limite
de 384 pixels de altura nem margens de conteúdo na janela principal. A
proporção nativa de apresentação é 4:3 para o perfil SG-1000. Ao maximizar,
a imagem fica centralizada, com barras no espaço que exceder essa proporção.
O filtro permanece nearest. A seleção de escala em uma janela maximizada
solicita restauração e aplica o preset; ações do menu são aplicadas depois
de apresentar o quadro com a geometria usada durante seu desenho.

`DisplaySize` recebe largura/altura da aplicação. A Engine fornece 256×192;
Window continua sem incluir Core, Board ou Engine. O aspecto de apresentação
usa essa configuração neutra, sem deduzir o console ou inspecionar a ROM.

## Redimensionamento e maximização

A SDL exige `SDL_WINDOW_RESIZABLE` para permitir maximização. Por isso a
política de tamanho é separada dessa flag:

- No Windows, uma subclassificação da janela nativa bloqueia as bordas de
  redimensionamento e o comando SC_SIZE, preservando mover, minimizar,
  maximizar e restaurar. A subclassificação é removida antes de destruir a janela.
- Eventos que deixem a janela normal com um tamanho arbitrário restauram o
  preset, sem impor tamanho mínimo/máximo que também limite a maximização.
  Esse mecanismo serve de fallback nas demais plataformas; o bloqueio nativo
  de bordas foi implementado especificamente para Win32.
- Restauração e troca de escala respeitam os eventos assíncronos da SDL.
  O seletor de arquivos ajusta seus limites ao viewport, inclusive em 1X.

Fullscreen fica para uma etapa futura: **borderless com proporção preservada**
e **borderless stretched**. Exclusive Fullscreen não faz parte do plano e
nenhum modo fullscreen é ativado nesta etapa.

## Validação

`window_smoke_tests` confere 3X inicial, todos os atalhos 1X–5X, escolha pelo
menu Display, rejeição de repetição/eventos de outra janela, correção de
tamanho normal arbitrário e retorno ao preset após uma maximização simulada.
Os vértices enviados ao renderizador verificam tamanho exato da imagem,
centralização e proporção em áreas largas e altas. O callback de memória
permanece sem chamadas na janela principal.

O backend dummy não maximiza uma janela nativa. A simulação cobre o contrato
SDL da política e o layout; bordas e botões reais do gerenciador de janelas
continuam sujeitos à revisão manual no desktop.

Referências: [SDL_SetWindowResizable](https://wiki.libsdl.org/SDL3/SDL_SetWindowResizable)
e [SDL_MaximizeWindow](https://wiki.libsdl.org/SDL3/SDL_MaximizeWindow).
