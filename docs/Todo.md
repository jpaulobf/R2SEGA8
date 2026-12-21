# R2SEGA8 — Plano de implementação

Após concluir os testes básicos do Game Gear e registrar os resultados do
Master System na [lista de compatibilidade](../COMPATIBILITY_LIST.md), revisar
as prioridades conforme as falhas encontradas.

## Ordem sugerida para a versão 1.0

Os números remetem às tarefas nas cinco fases abaixo. Marque cada caixa
quando a funcionalidade estiver implementada e testada.

| Ordem | Funcionalidade | Fase |
| ---: | --- | :---: |
| 1 | Persistência de SRAM | 1 |
| 2 | Mapeadores adicionais | 1 |
| 3 | Áudio FM YM2413 | 1 |
| 4 | Informações da ROM | 2 |
| 5 | Detecção automática de hardware e região | 1 |
| 6 | Capturas de tela | 2 |
| 7 | Miniaturas dos save states | 2 |
| 8 | Game Genie e Pro Action Replay | 2 |
| 9 | Remapeamento de gamepads | 2 |
| 10 | Testes automatizados de regressão com ROMs | 4 |

## Fase 1 — Consolidação da emulação

### Prioridade essencial

- [x] **1. SRAM** — Gravar e restaurar arquivos `.sav` por jogo, independentemente dos save states. Verificar se o progresso persiste ao fechar e reabrir o emulador.
- [x] **2. Codemasters** — Troca de bancos e RAM volátil de 8 KiB testadas no Master System e no Game Gear, incluindo save states e rewind.
  - [x] RAM adicional validada durante uma partida de *Ernie Els Golf* no Game Gear.

### Prioridade alta

- [ ] **2. Outros mapeadores** — Adicionar mapeadores coreanos e especiais conforme os cartuchos identificados nos testes.
- [ ] **3. Áudio FM** — Emular o Yamaha YM2413 nas configurações de Master System compatíveis.
- [ ] **5. Detecção automática** — Identificar o hardware, o mapeador e a região da ROM.
- [ ] Refinar a sincronização entre CPU, VDP e PSG.

### Prioridade média

- [ ] Permitir a seleção de BIOS opcionais fornecidas pelo usuário e a inicialização por elas.
- [ ] Implementar o modo Master System do Game Gear.

## Fase 2 — Experiência do jogador

- [ ] **4. Informações da ROM** — Exibir região, tamanho, mapeador, CRC32 e cabeçalho.
- [ ] **6. Capturas de tela** — Salvar imagens em PNG com e sem shaders.
- [ ] **7. Save states** — Mostrar miniatura, data e hora de cada slot.
- [ ] **8. Game Genie** — Gerenciar códigos por jogo.
- [ ] **8. Pro Action Replay** — Aplicar códigos e permitir a edição de valores na memória.
- [ ] **9. Gamepads** — Remapear cada botão individualmente por controle.
- [ ] Salvar e retomar automaticamente a última sessão.
- [x] Permitir configurações específicas por jogo e um perfil global.
- [x] Carregar o save state mais recente ao abrir a ROM, com ativação global ou individual por jogo.
- [ ] **Revisão contínua** — A cada opção nova de Display, Audio, Input ou Hacks, seguir o [guia de manutenção dos perfis](Profiles.md).
- [ ] Avançar um quadro por vez durante a pausa.
- [ ] Oferecer câmera lenta com velocidade configurável.
- [ ] Aplicar patches IPS e BPS automaticamente ao carregar a ROM.

### Usabilidade dos menus

- [ ] Adicionar dicas ao passar o mouse sobre as opções de **Profiles**. Explicar quando salvar alterações, a diferença entre restaurar configurações e retomar uma partida e o que acontece ao excluir um perfil ou restaurar os padrões de fábrica.
- [x] Agrupar as opções de Auto-load no menu File e desabilitar Current Game enquanto Global estiver ativo, preservando a escolha individual.
- [ ] Exibir notificações breves na tela após salvar, restaurar ou excluir um perfil com sucesso.
- [ ] Estender as dicas aos demais menus, começando por **Hacks**, com uma explicação do efeito de cada opção.

### Filtros de vídeo do R2MEGA

Os dois efeitos estão disponíveis no Master System e no Game Gear em Mode 4.

- [ ] Avaliar o SG-1000 separadamente.

- [x] **Display > Smooth Dithering** — Suavizar padrões de cores alternadas em pixels individuais ou pares horizontais, preservando textos, grades e texturas intencionais.
- [x] **Display > Enable Transparency** — Detectar malhas de pixels opacos e transparentes (*mesh*). Preservar as cores e prioridades antes da composição no VDP para misturar as camadas quando o fundo estiver disponível.
- [x] Deixar os filtros desligados por padrão, permitir o uso separado ou combinado e salvar as opções em Emulator Profile e Game Profile.
- [x] Aplicar os efeitos apenas à imagem apresentada. Preservar os pixels originais usados pelo Light Phaser e validar shaders, rewind e save states.
- [ ] Comparar capturas com e sem os filtros em cenas com água, sombras e gradientes. Conferir se os detalhes dos sprites e do cenário continuam legíveis.

## Fase 3 — Fidelidade ao hardware

- [ ] Emular o cabo de conexão do Game Gear com duas instâncias locais sincronizadas.
- [ ] Emular os óculos Sega 3-D Glasses, incluindo o modo anáglifo.
- [ ] Adicionar suporte ao controle rotativo Paddle Control.
- [ ] Emular o trackball Sports Pad.
- [ ] Simular a resposta e a persistência da tela LCD original do Game Gear.
- [ ] Permitir a seleção manual entre região japonesa e internacional, independentemente de PAL e NTSC.

## Fase 4 — Ferramentas de desenvolvimento

- [ ] **10. Regressão com ROMs** — Executar uma coleção de ROMs automaticamente e comparar os resultados com uma referência para identificar regressões por jogo.
- [ ] Visualizar a VRAM.
- [ ] Visualizar tiles.
- [ ] Visualizar sprites.
- [ ] Inspecionar paletas.
- [ ] Visualizar mapas de tiles.
- [ ] Monitorar os canais de áudio PSG e FM.
- [ ] Editar a memória em hexadecimal.
- [ ] Gravar e reproduzir entradas dos controles de forma determinística.
- [ ] Medir o desempenho por ROM.

## Fase 5 — Recursos avançados

- [ ] Integrar o RetroAchievements.
- [ ] Implementar Run-Ahead para reduzir a latência dos controles.
- [ ] Oferecer partidas em rede (Netplay).
- [ ] Gravar vídeos das partidas.
- [ ] Exportar áudio em WAV.
- [ ] Criar uma biblioteca de jogos com capas.
- [ ] Traduzir a interface para vários idiomas.
- [ ] Implementar um atualizador automático.

### User Profiles — proposta para depois da versão 1.0

Permitir que várias pessoas usem o mesmo emulador com preferências e progresso
independentes. O **User Profile** fica entre o **Emulator Profile** e o
**Game Profile**. As configurações do jogo têm prioridade sobre as do usuário,
que por sua vez têm prioridade sobre as configurações globais.

- [ ] Manter um **Default User** permanente que preserve os perfis e o progresso existentes.
- [ ] Adicionar **Profiles > User Profile** para criar, selecionar, renomear e excluir usuários, salvar e restaurar preferências e oferecer **Remember Last User**.
- [ ] Separar por usuário as configurações de vídeo, áudio, controles e hacks, além dos Game Profiles de cada ROM.
- [ ] Separar SRAM (`.sav`), save states e a seleção do último estado por usuário. Testar a troca de usuário com a mesma ROM aberta para evitar sobrescrever o progresso de outra pessoa.
- [ ] Manter históricos de jogos recentes, favoritos e estatísticas de tempo de jogo individuais. Avaliar conquistas por usuário.
- [ ] Avaliar uma identidade compartilhada entre os emuladores da família R2, mantendo as configurações de cada emulador independentes.

## R2FrontEnd — proposta de projeto futuro

Criar uma interface opcional para a biblioteca do R2NES, R2BOY, R2SEGA8 e
R2MEGA. Cada emulador continuará funcionando de forma independente. O jogador
poderá escolher um jogo pela capa e retomar uma partida pela imagem do slot.

- [ ] Reunir os jogos em uma biblioteca com capas, fotos, capturas de tela e informações por título.
- [ ] Gerar uma miniatura ao salvar cada estado e atualizá-la ao sobrescrever o slot. Identificar a captura pelo emulador, sistema, ROM, usuário e slot.
- [ ] Mostrar miniatura, data e hora de cada slot. Permitir iniciar uma nova partida ou retomar um estado mesmo quando faltar a captura.
- [ ] Definir como iniciar cada emulador pela linha de comando com a ROM, o usuário e o slot escolhidos. Dar prioridade à escolha explícita do jogador sobre o Auto-load, sem alterar as preferências salvas.
- [ ] Integrar User Profiles e Game Profiles, preservando o progresso de cada pessoa.
- [ ] Oferecer favoritos, jogos recentes, estatísticas de uso e tempo de jogo.
- [ ] Permitir navegar pela biblioteca e escolher uma partida usando apenas o gamepad.
