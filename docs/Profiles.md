# Manutenção dos perfis do R2SEGA8

Ao alterar os menus Display, Audio, Input ou Hacks, verifique se a nova preferência
deve voltar ao restaurar um perfil. O perfil global e o de jogo usam a mesma
estrutura e sempre representam uma configuração completa.

## Lista de revisão para cada mudança

- [ ] Definir o valor de fábrica em `ExecutionSettings`, `AudioSettings` ou `Profile`.
- [ ] Revisar a captura e a aplicação em `Window.cpp` (`captureProfile` e `applyProfile`).
      Para um ajuste de hardware, revisar também `configuredBoard` e a abertura da ROM em `Engine.cpp`.
- [ ] Acrescentar o campo, limites e combinações permitidas em `fields(Profile &...)`
      de `src/Window/ProfileStore.cpp`. A decomposição das estruturas de execução e
      áudio faz a compilação acusar mudanças na quantidade de membros. Revisar também
      alterações de ordem, enumerações, resoluções, canais e teclas.
- [ ] Se o formato ou o significado de um campo mudar, incrementar `profileVersion`.
      Os índices de renderizadores, shaders, resoluções e modos são persistidos. Reordená-los também
      exige revisão. Os arquivos de preferências têm versões próprias.
- [ ] Em `tests/ProfileTests.cpp`, salvar um valor diferente do padrão, alterar a sessão
      e confirmar o valor após restaurar. Verificar os dois perfis, os padrões de fábrica
      e a abertura de um jogo sem perfil.
- [ ] Executar `ctest --test-dir build -R "profile_tests|save_state_store_tests|window_smoke_tests" --output-on-failure`
      após recompilar. Atualizar o README quando mudar o comportamento visível.

## Arquivos e precedência

Os caminhos são relativos à pasta `profiles` das preferências SDL.
O identificador do jogo combina o sistema escolhido e o FNV-1a de 64 bits do
conteúdo descompactado da ROM. O nome externo do arquivo não interfere.

| Arquivo | Finalidade | Versão atual |
| --- | --- | --- |
| `emulator.ini` | Configurações globais salvas pelo usuário | 3 |
| `games/<id>.ini` | Configurações completas da ROM | 3 |
| `preferences.ini` | Dois Auto-Restore e Auto-load Last Save-State global | 1 |
| `autoload/<id>.ini` | Preferência de auto-load da ROM | 1 |

A versão 2 acrescenta **Smooth Dithering** e **Enable Transparency**. O
emulador ainda lê perfis da versão 1 com os dois filtros desligados. O
próximo salvamento explícito grava a versão 3, que acrescenta o renderizador.
Perfis das versões 1 e 2 mantêm o renderizador em uso. O campo `renderer`
segue a ordem de `renderBackends` em `DisplayMenu.h`. O valor -1 preserva
o driver atual. **Restore Factory Defaults** pede a seleção automática da SDL.
Restaurar perfis ou padrões mantém a preferência manual de `resources/renderer.ini`.

### Auto-load no menu File

As duas opções ficam abaixo de **Save State Slot** e começam desativadas.
O sistema de perfis grava cada alteração imediatamente, mesmo com o
Auto-Restore desligado.

- **Global** vale para todos os jogos e pode ser alterado sem uma ROM aberta.
- **Current Game** vale apenas para a ROM carregada. Sem ROM ou com **Global**
  ativo, a opção fica desabilitada. Ao desligar **Global**, volta a valer a
  preferência individual de cada jogo.

Excluir o perfil global desativa o Auto-Restore do emulador e o Auto-load Last
Save-State global. O Auto-Restore de jogos e as preferências por ROM permanecem
inalterados. A exclusão preserva os ajustes da sessão atual. Na próxima
abertura, o emulador inicia com os padrões usuais.
Para aplicá-los imediatamente, use **Restore Factory Defaults**.

A inicialização lê o teclado independente e aplica o perfil global se solicitado.
A abertura de uma ROM decide a região antes da criação da placa e aplica o
restante do perfil somente após a carga bem-sucedida. Por último, o auto-load
busca o slot de modificação mais recente. Em caso de empate, vence o de menor
número. Um estado incompatível mantém o jogo recém-iniciado.

Os arquivos usam campos ordenados, versão e checksum. A validação ocorre antes de
aplicar os valores. Um perfil incompatível permanece no disco até o usuário
salvá-lo novamente ou excluí-lo. A gravação usa `Systems::writeAtomicFile`.
