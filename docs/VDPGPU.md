# VDP na GPU e migração para o R2MEGA

Registro de 21/12/2026, branch `feature/VDPGPU` do R2SEGA8. O caminho direto usa Windows, SDL3 GPU, Direct3D 12 e DXBC. A opção **Display > Render with GPU** começa desligada. O R2MEGA continua inalterado.

## Do VDP à janela

1. A CPU avança o relógio do VDP junto com a placa. Mantém interrupções, acesso à memória, status, colisões e efeitos observáveis pelo jogo. O núcleo captura os dados visuais de cada linha em `Core::VideoRaster`. Preservar o estado usado por cada trecho evita aplicar retroativamente uma mudança de paleta ou scroll ao quadro inteiro.
2. Em `src/Systems/Engine.cpp`, o callback `raster` liga a composição diferida e entrega o último quadro completo. Para estados salvos, rewind ou ausência de raster, preservar a capacidade de materializar a imagem na CPU. Nunca guardar ponteiros de recursos gráficos no estado da máquina.
3. `src/Systems/VDPGPU.cpp` usa o dispositivo emprestado de `SDL_GetGPURendererDevice`. Envia os dados compactados e executa `shaders/tms9918.hlsl`. O passe simples usa grupos 16×16. A filtragem do modo 4 usa 256 threads por linha, com linhas vizinhas e informações de fundo, sprite e prioridade. O Game Gear precisa também dos vizinhos fora do LCD. O recorte e as scanlines são aplicados antes dos presets.
4. A textura RGBA8 tem usos de escrita em compute e amostragem. `SDL_CreateTextureWithProperties` associa uma vista SDL à mesma textura. A largura já reflete o recorte de 8 pixels. `VideoPresenter::draw` deve considerar o deslocamento ao interpretar o mouse, sem recortar de novo.
5. `src/Window/VideoPresenter.cpp` seleciona o preset e calcula o tamanho físico do jogo depois de escala inteira, proporção e DPI. Com textura direta, passa o renderer a `NtscShaderPipeline::initialize` e chama `renderDirect`. Sem ela, usa a entrada em ARGB e a pipeline D3D11 existente. **None** apresenta a textura do VDP sem passes adicionais.
6. O VDP envia seus comandos antes dos passes gráficos. O backend envia todos os passes em um segundo buffer de comandos no mesmo dispositivo, antes de a SDL desenhar a janela. A apresentação direta dispensa espera por fence, download do quadro, conversão RGBA para ARGB e novo upload. Os testes fazem leitura explícita para comparação.

## Contrato dos presets

`ShaderPreset.cpp` resolve arquivos e dimensões. `NtscShaderPipeline.cpp` compartilha a expansão dos includes, adaptações Cg, parâmetros, decodificação WIC e compilação. O ramo direto gera o quadrilátero por `SV_VertexID` em triangle strip e compila `quad` e `main_fragment` para Shader Model 5.1. As adaptações em memória atendem aos presets distribuídos no projeto. Não há importador genérico de Cg.

`src/Window/DirectShaderPasses.h` contém os recursos SDL GPU independentes do console. Uniformes de vértice usam space1 e de fragmento space3. Texturas e samplers de fragmento usam space2. O primeiro bloco contém dimensões da entrada e saída, contador, direção e rotação. O segundo informa as dimensões da referência anterior. O slot 0 recebe a entrada do passe e o slot 1 recebe a LUT, ORIG ou PASSPREV. Para o índice i começando em zero, a distância i+1 aponta para o original e uma distância menor positiva aponta para a saída i−distância.

| Preset | Cuidados na migração |
|---|---|
| Gauss Scanlines | Quatro passes, primeiro em ponto flutuante, contador módulo 2. Escolher pela largura nativa do console. |
| HQ2 | Carregar a LUT RGBA uma vez por pipeline e usar amostragem pontual para a tabela. |
| CRT Hyllian | Primeiro passe 2×, segundo em sRGB com amostragem pontual. Copiar os bytes codificados para RGBA8 UNORM na GPU evita outra conversão ao apresentar. |
| CRT 3D Lottes | Aplicar os parâmetros do preset sobre os valores padrão do arquivo. |
| ScaleFX | Seis passes, incluindo os alvos float, referências PASSPREV e a ampliação 3×. Preservar alfa intermediário. |

O passe final limpa o alfa em 1 e escreve somente RGB. A vista retornada pertence à pipeline. Reutilizar os alvos enquanto as dimensões permanecerem iguais. Recriar a pipeline ao mudar de preset, backend ou família de largura do Gauss. Destruir as vistas antes das texturas e liberar a pipeline e o VDP antes de destruir o renderer. Se o preset falhar, exibir o erro e voltar a None. Se a inicialização do VDP falhar, voltar à CPU.

## Sequência proposta para o Mega Drive

- Em `R2MEGA/src/Window/Window.cpp`, preservar `shaderPreset` e os caminhos atuais de `drawShader` e `uploadVideo` para referência. Portar primeiro o backend de passes e testar com uma textura conhecida. O framebuffer atual usa ARGB em inteiros com pitch baseado em `frameStride`. Validar vermelho, azul e alfa ao trocar para uma textura RGBA.
- Em `R2MEGA/src/Core/VDP/VDP.h`, `visibleWidth()` alterna entre H32 (256) e H40 (320), com 224 linhas visíveis. Usar os presets Gauss de 256 e 320 que já existem no R2MEGA. Testar a troca de largura dentro da mesma sessão. Dimensionar alvos, limites de linha e grupos de trabalho para 320 pixels.
- Implementar a captura e o compositor próprios do Mega Drive. Registrar planos A/B, janela, sprites, prioridades, scroll horizontal e vertical, CRAM, sombra e realce. Conferir alterações no meio da linha e por DMA. As estruturas compactadas e o HLSL do SG-1000 e modo 4 dependem desses consoles.
- Comparar primeiro a saída do VDP sem filtros, depois adicionar cada filtro e por fim os presets. Manter a lógica temporal na CPU. Verificar save/load, rewind, TAB, pausa, redimensionamento, tela cheia, perfis, troca de ROM e recuperação quando o dispositivo falhar.

## Reprodução e resultados

Executar da raiz do R2SEGA8 em uma compilação Release com GUI. Os testes de hardware são manuais para permitir CTest sem GPU.

```powershell
cmake --build build-release --target all vdpgpu_check direct_shader_check -j 6
ctest --test-dir build-release --output-on-failure
build-release/vdpgpu_check.exe
build-release/direct_shader_check.exe
build-release/profile_tests.exe --gpu-switches
```

O verificador do VDP aceita também caminhos de ROM como argumentos. Na etapa anterior, 300 quadros por ROM em sete jogos tiveram zero divergências antes dos presets. A medição do usuário em Sonic na floresta foi de aproximadamente 730 FPS sem filtros e 710 com filtros, antes desta etapa.

Após a integração dos shaders, o usuário observou cerca de 730 FPS na floresta de Sonic 1 do Master System, sem queda perceptível em relação à referência sem filtros. A troca entre composição pela CPU e pela GPU funcionou nos dois sentidos com shaders ativos. O teste não isolou os tempos de cada passe nem trouxe medições separadas por preset.

Nesta etapa passaram 103 testes do CTest e o menu com placa sintética do Master System, recorte, scanlines, dithering e transparência. O teste direto compara D3D11 e D3D12 em cenas sintéticas de Master System e Game Gear. Para cada preset e sistema são dois quadros em 512×384 e um com recorte em 421×317. Os números abaixo contam pixels com diferença superior a um nível por canal, somados nos três quadros.

| Preset | Master System | Game Gear |
|---|---:|---:|
| CRT e CRT 3D | 0 | 0 |
| HQ2 | 362 | 363 |
| Gauss | 421 | 421 |
| ScaleFX | 417 | 235 |

Nos dois CRTs o limite é um nível por canal. Nos outros presets o teste admite diferenças maiores nos eixos centrais de dimensões ímpares, onde a amostragem pontual pode cair entre dois texels. Em ScaleFX também admite até 0,1% dos pixels por quadro fora desses eixos. No Master System foram 31, 31 e 63 pixels nessas condições. As diferenças locais podem chegar a 255. Alfa tem de ser 255 em toda a saída. Esses limites são critérios de regressão do teste, sem garantia de equivalência pixel a pixel entre drivers.
