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

- [ ] **1. SRAM** — Gravar e restaurar arquivos `.sav` por jogo, independentemente dos save states. Verificar se o progresso persiste ao fechar e reabrir o emulador.
- [ ] **2. Codemasters** — Implementar o mapeador e testar a troca de bancos.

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
- [ ] Permitir configurações específicas por jogo.
- [ ] Avançar um quadro por vez durante a pausa.
- [ ] Oferecer câmera lenta com velocidade configurável.
- [ ] Aplicar patches IPS e BPS automaticamente ao carregar a ROM.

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
