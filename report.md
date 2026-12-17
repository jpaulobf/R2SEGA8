# R2SEGA8 — Auditoria técnica do núcleo de emulação

15 de dezembro de 2026 · versão 0.6.2 · [revisão 108680b](https://github.com/jpaulobf/R2SEGA8/tree/108680bad3bb80febd1d2c4f99e7840d8035f73c)

## Rodada P1 de 17 de dezembro de 2026

Base local `ced7348` com as otimizações de vídeo e o benchmark já presentes no workspace. Em Windows Release, **101/101** testes completos e **86/86** sem GUI, sem skips. Os **55/55** diagnósticos da ROM SMS fazem parte de ambas as contagens. O trace do caso 46 manteve as 512 variantes de SAT sem divergências.

| Item | Resultado | Limite da conclusão |
|---|---|---|
| EST-02 | Corrigido nas três placas. Seis rejeições com checksum válido preservaram estado, execução e PCM. A sonda da seção 7 agora termina com `ciclos=0`. | O teste mede a API e a fila de amostras do núcleo. |
| VDP-02 | O Mode 4 captura mapa e pares de planos em fases distintas. A sonda retorna oito zeros no primeiro tile. A porta de VRAM aguarda um slot durante a imagem ativa. | A primeira célula, a divisão em X=192, o apagamento e a contenção de pedidos sucessivos ainda são aproximações. |
| VDP-03 | O VDP amostra Y em pares e separa X/nome e planos dos oito sprites físicos. Há regressões para leitura posterior da SAT, oitavo/nono sprites, overflow, colisão e restauração entre os planos. | A seleção final ocorre no dot 256. Os sprites extras seguem um caminho visual. |
| TMS-01 | Explicada a latência máxima de 73 ticks do modelo. As três lacunas de borda explicam os 69 excessos em 684 fases iniciais de leitura e escrita. | **Aberto para medição física.** A tabela nominal não resolve o conflito. Os slots foram preservados. |
| CPU-01 | Doze combinações de IN antes, na borda e depois do latch com EI/HALT, Pause e replay em NTSC/PAL a 100% e 125%. | Teste de integração do modelo atual. Sem alteração na CPU ou certificação da borda elétrica. |

O mapa do [Mesen](https://github.com/SourMesen/Mesen2/blob/master/Core/SMS/SmsVdp.cpp) orientou as fases do Mode 4. A [análise do openMSX](https://openmsx.org/vdp-vram-timing/vdp-timing-2.html) registra a incerteza do Multicolor na borda. As ROMs próprias de 15 T e 27 T mediram 440/456 e 456/456 bytes no emulador. [Instruções de geração, interpretação e limites](docs/Building.md#diagnóstico-multicolor-do-sg-1000).

**Estados atuais** — SMS v5, GG v2 e SG-1000 v1. O SMS e o GG precisam armazenar os dados parcialmente buscados e o acesso pendente. Os formatos antigos dessas duas placas são rejeitados. Nenhum arquivo de save foi apagado.

### Custo observado

Medianas do `core_benchmark` em ms por quadro, na mesma máquina, antes e depois das mudanças. São cenas sintéticas. Não houve medição de jogos comerciais.

| Sistema | VDP antes → depois | Placa antes → depois | Restauração atual |
|---|---:|---:|---:|
| SMS | 0,342 → 0,378 | 1,494 → 1,603 | 0,366 ms |
| GG | 0,353 → 0,368 | 1,465 → 1,564 | 0,363 ms |
| SG-1000 | 0,682 → 0,673 | 2,062 → 2,080 | 0,380 ms |

Os hashes finais de imagem e PCM ficaram iguais nas três cenas. A serialização mudou os hashes de estado do SMS e GG. A última coluna é a média de 200 chamadas a `loadState` da mesma placa com uma ROM de 32 KiB zerada e um snapshot no ciclo 450, sem disco nem interface. A maior oportunidade de desempenho está nas buscas adicionais do Mode 4.

## 1. Resumo executivo da auditoria original

> **Atualização posterior à auditoria.** Os dois P0 foram tratados. VDP-01 passou com um modelo empírico de reativação da tela no SMS1. As 512 variações da SAT reproduziram as faixas usadas para formular o modelo. EST-01 foi corrigido no formato SMS v4. A suíte sem GUI passou em **85/85**, incluindo **55/55** diagnósticos. [Detalhes e limites](docs/Building.md#reativação-da-tela-no-sms1). Os resultados e as prioridades a seguir registram a linha de base de 108680b.

**Começaria pela colisão na borda vertical do Master System e pelo replay do Light Phaser.** Há um teste externo vermelho para o primeiro caso e um estado válido que produz duas leituras distintas para o segundo. O Z80 merece ser preservado como referência estável para investigar o vídeo.

| Área | Nota qualitativa | Evidência desta rodada | Próximo passo |
|---|---:|---|---|
| Z80 NMOS | **9,4/10** | 5 casos de CPU, 1 de disassembly e 1.604.000 vetores externos sem divergência | Ampliar testes de sinais simultâneos na placa |
| TMS9918 do SG-1000 | **8,9/10** | 7 testes do chip e integração SG-1000 aprovados | Resolver a incerteza de temporização em Multicolor |
| SegaVDP no Master System | **8,2/10** | Testes internos aprovados e 54/55 diagnósticos externos | Colisão fora da área visível, depois buscas de tiles e sprites |
| SegaVDP no Game Gear | **7,8/10** | Núcleo compartilhado, testes de estado e cobertura interna de paleta e recorte | Construir uma referência específica do portátil |
| PSG SN76489 e integração | **8,5/10** | Testes do chip, áudio SG-1000 e estéreo Game Gear aprovados | Comparar transições e PCM com referência independente |
| Estados e integração das placas | **7,7/10** | Testes internos aprovados, duas divergências adicionais reproduzidas no SMS | Preservar sinais transitórios e tornar a restauração atômica |

As notas expressam julgamento sobre fidelidade temporal, cobertura independente, determinismo e escopo implementado. A confiança é maior no Z80 e menor no áudio e no Game Gear. Não há conversão entre nota e percentual de jogos compatíveis. O diagnóstico do SMS não certifica o GG. A análise não incluiu GUI, shaders, partidas comerciais, medição de desempenho, sanitizadores ou captura em hardware.

### Como interpretar os resultados

- **P0** indica falha reproduzível que altera um resultado da ROM ou a leitura da CPU com um estado válido. **P1** cobre precisão temporal e robustez da API. **P2** amplia a cobertura ou o escopo.
- **Confirmado** significa observado em execução. **Diferencial** indica desacordo com um teste ou referência externa. **Inspeção** identifica uma propriedade do código. **A validar** requer evidência adicional antes de fixar o comportamento.
- Windows, GCC 15.2, Ninja, Release, GUI desligada, zlib local. No primeiro CTest passaram 30 casos e **55 foram pulados** por ausência da ROM no novo diretório de build. Com o caminho configurado, **84/85 passaram, sem skips**. Os 55 casos externos usam a mesma ROM e verificam resultados individuais. O executor exclui 20 e 37–40 e trata 21 separadamente. A contagem não representa 55 ROMs independentes.

## 2. Z80 e barramento

[Z80Clock.cpp](src/Core/CPU/Z80/Z80Clock.cpp#L149) avança por T-state e modela a cessão do barramento. A distinção entre extensão do ciclo e ciclo interno independente permite exercitar BUSREQ em limites intermediários. [Z80AuditTests.cpp](tests/Core/Z80AuditTests.cpp) já cobre RETI, WAIT, snapshots, prioridade de NMI e EI consecutivos. Preservar esses testes junto com os de semântica.

| Lote [SingleStepTests/z80](https://github.com/SingleStepTests/z80) | Vetores executados | Arquivos com falha |
|---|---:|---:|
| Base e ED | 332.000 | 0 |
| CB, DD e FD, incluindo indexados | 1.272.000 | 0 |
| Total | **1.604.000** | **0** |

Reexecução completa do ZIP local identificado em [Z80Audit.md](docs/Z80Audit.md). O [comparador](tests/Core/Z80Vectors.cpp) verifica registradores, flags, WZ/Q/P, memória observada, ordem de escritas, portas, duração e amostras de endereço, dados e sinais. Ignora campos indefinidos pela referência e normaliza Memory durante Refresh. A referência é gerada por software. O ensaio não mede bordas elétricas, nem substitui testes de sequências longas. ZEXDOC/ZEXALL não foram reexecutados.

### CPU-01 — Interrupções no limite entre CPU e placa [P1, a validar]

A placa [atualiza IRQ após avançar o VDP](src/Core/Systems/MasterSystem/MasterSystem.cpp#L194) e também após acessos às portas. Uma instrução isolada não verifica qual nível foi amostrado quando uma leitura de status coincide com a asserção de IRQ.

**Ensaio proposto.** Alinhar um IN de $BF antes, sobre e depois do evento, com EI, HALT e NMI de Pause em sequências separadas. Registrar T-state, linha, dot, fase, IRQ, IFF1, PC e byte lido. Repetir de um snapshot anterior à leitura e comparar execução contínua com blocos de um ciclo. Começar em NTSC a 100%, depois PAL e overclock fracionário. Exigir replay idêntico em cada configuração. Para decidir a borda física, comparar uma ROM mínima com captura independente. Nenhuma falha nova de opcode foi demonstrada.

## 3. Master System e Game Gear

O [SegaVDP](src/Core/VDP/SegaVDP/SegaVDP.cpp) já distingue máscaras de endereço do SMS, paleta de dois bytes do GG, scroll, prioridade, interrupções e colisão com atraso. [SegaVDPTests.cpp](tests/Core/SegaVDPTests.cpp) verifica inclusive a última coluna e a restauração antes da colisão. A granulação da saída é de um pixel, mas a captura dos dados que alimentam esse pixel ainda é desigual.

### VDP-01 — Colisão na borda vertical do SMS1 [P0, diferencial confirmado]

**Revisão do diagnóstico.** A restrição às 192 linhas explica a ausência de uma colisão normal, mas estender essa janela cria falsos positivos. A correção preserva o recorte e modela um evento transitório após o apagamento. No novo trace, COL aparece na linha 169 e a leitura final é $A0. A temporização exata no chip ainda precisa de validação.

O teste 46 de [SmsVdpTest](https://github.com/FluBBaOfWard/SmsVdpTest) falhou tanto no CTest quanto com `--trace-46`. No fonte local `testmain.asm`, linhas 4413–4467, a rotina coloca dois sprites em Y=$F0, X=$7C, padrão $41, seguidos de $D0. Limpa o status, espera VC=$11 e depois $10 e verifica o bit $20. O perfil testado espera colisão.

| T-state | Linha / dot / fase | Observação |
|---:|---|---|
| 23.693.760 | 168 / 0 / 0 | R1=$60 e sequência Y=$F0,$F0,$D0 |
| 23.693.785 | 168 / 37 / 1 | Leitura inicial de $BF devolve $00 |
| 23.778.596 | 16 / 30 / 0 | Leitura final devolve $80. Faltou $20 e a ROM registrou $FF |

**Causa estrutural.** [selectSprites](src/Core/VDP/SegaVDP/SegaVDP.cpp#L91) descarta linhas a partir de 192. [runMasterTicks](src/Core/VDP/SegaVDP/SegaVDP.cpp#L325) também restringe preparação e detecção à altura visível. Com a fórmula atual e oito linhas de altura, Y=$F0 produz linhas 241–248 no domínio de oito bits. Isso explica a ausência de sobreposição no modelo. Não determina o dot físico da colisão nem autoriza ativá-la em todo o VBlank.

**Correção e aceite.** Separar a janela de avaliação e colisão do recorte de saída. Medir a primeira e última linhas elegíveis variando Y, com sprites separados, transparentes e sobrepostos. Conferir limpeza por leitura e repetição após snapshot. Manter a imagem em 256×192 e os testes 41–45 e 47–60 verdes. Exigir 55/55 sem exceções por ROM. Tratar PAL e GG como perfis a verificar separadamente.

### VDP-02 — Busca do fundo e portas de VRAM [P1, comportamento confirmado, tempo físico a validar]

[drawPixel](src/Core/VDP/SegaVDP/SegaVDP.cpp#L246) consulta a entrada do mapa e os quatro planos a cada pixel. [writeData e readData](src/Core/VDP/SegaVDP/SegaVDP.cpp#L424) alteram memória ou buffer imediatamente. A sonda da seção 7 muda o plano zero após quatro pixels do primeiro tile. O canal vermelho fica **0 0 0 0 255 255 255 255**. O mesmo tile incorpora uma escrita feita no meio da saída. A sonda usa chamadas diretas, sem o custo de um OUT do Z80.

**Próxima medição.** Variar o instante de uma única escrita por linha em uma ROM, separando mapa, padrão e CRAM. Registrar o primeiro pixel afetado e o primeiro valor devolvido após prefetch. Só então definir os instantes de captura e os slots livres. Guardar no snapshot os dados já buscados e os pedidos pendentes. Não transplantar os tempos do TMS9918 para o SegaVDP.

### VDP-03 — Seleção e busca de sprites [P1, inspeção]

A seleção inteira da próxima linha ocorre no dot 256 e a preparação no dot zero. Uma alteração de Y, X ou padrão entre esses pontos pode revelar dados de momentos diferentes. Fazer uma varredura independente de cada campo da SAT para os índices 0, 7 e 8, com limite físico ligado e desligado. Comparar pixels, overflow e colisão. Preservar a distinção atual entre sprites extras visuais e os que participam da colisão. Medir antes de distribuir as buscas pela linha.

### GG-01 — Referência própria do portátil [P2, cobertura]

[GameGear.cpp](src/Core/Systems/GameGear/GameGear.cpp#L102) implementa Start ativo em zero, perfil internacional NTSC e roteamento estéreo em $06. O conector EXT está fora do perfil. O vídeo recorta 160×144 a partir de (48,24), com passo de 256 pixels. A CRAM retém o byte par até a escrita ímpar. O caminho de IRQ e o atraso de colisão diferem do SMS.

Priorizar um diagnóstico GG que alterne os bytes da paleta entre linhas, salve entre as escritas e confira cantos do recorte, IRQ e colisões dentro e fora da janela LCD. Comparar com uma referência GG independente. Avaliar depois outros perfis de vídeo e mapeadores com base em ROMs identificadas. [SegaMapper](src/Core/Cartridge/SegaMapper.cpp) aceita o perfil PlainROM até 1 MiB. O limite do leitor de arquivos não corresponde à capacidade do mapper.

## 4. SG-1000 e áudio

### TMS-01 — Latência em Multicolor [P1, medição confirmada, interpretação em aberto]

O [TMS9918](src/Core/VDP/TMS9918/TMS9918.cpp#L108) já arbitra acessos pendentes, busca o fundo em fases e distribui avaliação e busca dos sprites. É um bom exemplo de como estruturar testes de concorrência. A execução direta de `tms9918_vram_tests` reproduziu os valores de [TMS9918Audit.md](docs/TMS9918Audit.md).

| Condição | Ciclos do cristal medidos | Limite nominal usado pelo teste | Acima |
|---|---:|---:|---:|
| Graphics I e II | 14–77 | 86 | 0 |
| Text | 14–25 | 34 | 0 |
| Multicolor | 14–73 | 38 | 169 de 1.368 |
| Tela apagada e intervalo vertical | 14–21 | 22 | 0 |

Em Multicolor, 55 excessos começaram na área ativa. O pior caso ocorreu na fase 485, dot 242. O [teste](tests/Core/TMS9918VRAMTests.cpp#L252) deliberadamente dispensa a asserção de limite nesse modo. A tabela nominal e o diagrama de slots têm uma divergência já documentada. Manter a medição visível e comparar o mesmo intervalo entre strobe e transferência em uma placa. Não encurtar o atraso global para enquadrar o máximo, pois isso deslocaria os demais modos.

### PSG-01 — Referência para transições do SN76489 [P2, cobertura]

[SN76489.cpp](src/Core/Audio/SN76489/SN76489.cpp) distingue variantes, guarda fase de amostragem e histórico do filtro, inclusive em estéreo. O [SG-1000](src/Core/Systems/SG1000/SG1000.cpp#L124) liga READY a WAIT. O cenário mais útil para a próxima rodada é uma sequência de escritas de tom, ruído e volume junto ao divisor, repetida com roteamento esquerdo/direito no GG. Comparar primeiro a sequência digital e a duração de WAIT por placa. Depois comparar PCM com ganho e filtro controlados, retomando no meio de uma amostra. Os testes atuais não certificam a resposta analógica.

## 5. Estados e determinismo

### EST-01 — Pulso do Light Phaser se perde ou sobrevive indevidamente [P0, confirmado no Master System]

Com os mesmos controles e a mesma ROM, um estado salvo durante um pulso devolveu **$00** em `IN($DD) & $40` na máquina original e **$40** após carga em outra placa. Os dois estados serializados eram byte a byte iguais. Após mais 60 ciclos e recarga na própria placa, a leitura também foi $40. É uma divergência observável pela CPU. O ensaio reproduz a chamada de restauração usada pelo rewind, sem simular a cadência de captura da interface.

[SegaVDP::snapshot e restore](src/Core/VDP/SegaVDP/SegaVDP.cpp#L15) não preservam `phaserPulse_`, `phaserLight_`, `phaserLatchPending_` e `phaserLatch_`. O [estado SMS v2](src/Core/Systems/MasterSystem/MasterSystem.cpp#L31) já guarda o contador horizontal capturado pela placa. O pulso óptico em curso é outro estado. A omissão também permite que a placa reutilizada conserve um pulso posterior ao instante carregado, hipótese inversa a testar.

**Correção verificada.** Desde a v4, o vídeo guarda o tempo restante e a captura pendente, preservando a entrada ao vivo. A sonda agora imprime `TH 0 0 iguais=1` e `TH rewind 0`. Os testes comparam $DD e $7F ciclo a ciclo em NTSC e PAL, inclusive ao voltar de um pulso ativo para um estado escuro.

### EST-02 — Erro tardio pode deixar a placa parcialmente restaurada [P1, confirmado na API SMS]

A sonda altera a frequência do PSG no estado sintético e recalcula o checksum para exercitar a validação semântica. Uma placa com zero ciclos rejeita o estado com `Invalid SN76489 snapshot.`, mas termina com **dois ciclos de CPU**. [MasterSystem.cpp](src/Core/Systems/MasterSystem/MasterSystem.cpp#L75) aplica CPU e vídeo antes de validar o PSG. [GameGear.cpp](src/Core/Systems/GameGear/GameGear.cpp#L71) e [SG1000.cpp](src/Core/Systems/SG1000/SG1000.cpp#L61) seguem a mesma ordem, por inspeção.

**Impacto delimitado.** A [carga por slot](src/Systems/Engine.cpp#L220) usa outra placa e só a publica após sucesso. O [rewind](src/Systems/Engine.cpp#L456) restaura na instância atual, com estados produzidos internamente. A sonda não demonstrou corrupção no uso normal de F6.

**Aceite.** Validar todos os componentes antes de aplicar ou preparar uma cópia temporária com publicação única. Para cada placa, provocar rejeição tardia em vídeo e áudio e exigir que o estado anterior e a execução subsequente permaneçam iguais aos de uma placa de controle. Medir o custo no rewind.

## 6. Reprodução no PowerShell

Executar na raiz do R2SEGA8. Os caminhos abaixo correspondem aos insumos locais desta auditoria. O ZIP, a ROM e o adaptador Python não fazem parte de um clone limpo. O comparador C++ está versionado.

| Arquivo | SHA-256 |
|---|---|
| `build/z80-validation/singlestep.zip` | `9a635d9361e3358575996cd5ae7bda9b897be43f431e41ecc5fa08b9c9b73fca` |
| `tests/Core/RunZ80Vectors.py` | `cadcf1dba09cec6f93ed63d21aa1ea996174adedd25431c00f7574e5049f2bba` |
| `build/sms-vdp-test-source/VDPTest.sms` | `353e6d2522ae50a3bdea9ed393698b682e5d32a55e6b98bffa10bb21f23319a5` |

```powershell
$rom = (Resolve-Path build/sms-vdp-test-source/VDPTest.sms).Path
$zlib = (Resolve-Path build/_deps/zlib-src).Path
cmake -S . -B build-audit-dec -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DR2SEGA8_BUILD_GUI=OFF "-DFETCHCONTENT_SOURCE_DIR_ZLIB=$zlib" "-DR2SEGA8_SMS_VDP_TEST_ROM=$rom"
cmake --build build-audit-dec -j 8
ctest --test-dir build-audit-dec -j 6 --output-on-failure
./build-audit-dec/sms_vdp_diagnostic.exe $rom --trace-46
./build-audit-dec/tms9918_vram_tests.exe
$runner = 'build-audit-dec/z80_vectors.exe'
$zip = 'build/z80-validation/singlestep.zip'
python tests/Core/RunZ80Vectors.py $runner $zip --pattern 'ed *.json' --pattern '??.json'
python tests/Core/RunZ80Vectors.py $runner $zip --pattern 'cb *' --pattern 'dd *' --pattern 'fd *'
```

O CTest e o rastreamento retornam erro na revisão auditada. Para uma triagem rápida dos 55 resultados em uma execução, chamar o diagnóstico sem `--trace-46`. O [executor](tests/Core/SmsVdpDiagnostic.cpp#L104) exige a imagem de 32 KiB com FNV-1a 64 `113905aa6c257fd7`. Os hashes acima identificam os arquivos usados, sem presumir que as versões atuais dos projetos externos sejam idênticas.

## 7. Sonda C++ reproduzível

Salvar como `build-audit-dec/probe.cpp`. O último ensaio localiza a frequência NTSC em little-endian no estado artificial desta revisão. Para um teste permanente, usar o serializador para selecionar o campo explicitamente.

```cpp
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include "Common/Hash.h"
#include <iostream>
#include <memory>
#include <algorithm>
using namespace R2SEGA8;
int main() {
    auto make = [] {
        return std::make_unique<Core::MasterSystem>(
            Core::Cartridge("test.sms", std::vector<std::uint8_t>(32768), "test.sms"));
    };
    auto a = make(), b = make();
    for (auto p : {a.get(), b.get()}) p->setLightPhaser(true, 2, 0, false);
    a->output(0xbf, 0x10); a->output(0xbf, 0xc0);
    a->output(0xbe, 0x3f); // backdrop branco
    a->output(0xbf, 4); a->output(0xbf, 0x80);
    a->runCycles(2);
    auto s = a->saveState();
    b->loadState(s);
    std::cout << "TH " << (a->input(0xdd) & 64) << " " << (b->input(0xdd) & 64)
              << " iguais=" << (s == b->saveState()) << "\n";
    a->runCycles(60);
    a->loadState(s);
    std::cout << "TH rewind " << (a->input(0xdd) & 64) << "\n";
    auto v = std::make_unique<Core::SegaVDP>();
    auto reg = [&](int n, int x){ v->writeControl(x); v->writeControl(0x80+n); };
    reg(0,4); reg(1,0x40); reg(2,15); reg(3,255); reg(4,7);
    v->writeControl(1); v->writeControl(0xc0); v->writeData(3);
    v->runMasterTicks(8);
    v->writeControl(0); v->writeControl(0x40); v->writeData(255);
    v->runMasterTicks(342*192*2-8);
    for(int x=0; x<8; ++x) std::cout << int(v->frame().rgba[4*x]) << ' ';
    std::cout << "\n";
    auto c = make();
    const unsigned char hz[] = {0x99,0x9e,0x36,0};
    auto it = std::search(s.begin(),s.end(),std::begin(hz),std::end(hz));
    if(it == s.end()) return 2;
    *it ^= 1;
    auto h = Common::fnv1a64(s.data(),s.size()-8);
    for(int i=0;i<8;i++) s[s.size()-8+i]=h>>(8*i);
    try { c->loadState(s); }
    catch(const std::exception& e) {
        std::cout << e.what() << " ciclos=" << c->cpu().state().cycles << "\n";
    }
}
```

```powershell
g++ -std=c++17 -Isrc build-audit-dec/probe.cpp build-audit-dec/libr2sega8_core.a build-audit-dec/_deps/zlib-build/libzlibstatic.a -o build-audit-dec/probe.exe && build-audit-dec/probe.exe
```

Saída observada em PowerShell 7 com MinGW, na ordem EST-01, VDP-02 e EST-02.

```text
TH 0 64 iguais=1
TH rewind 64
0 0 0 0 255 255 255 255
Invalid SN76489 snapshot. ciclos=2
```

## 8. Ordem de trabalho e critérios de avanço

1. **Fixar a linha de base.** Converter EST-01 e EST-02 em testes dirigidos e reduzir VDP-01 a uma cena sintética. Manter o diagnóstico externo como verificação independente.
2. **Resolver os P0 separadamente.** Corrigir o pulso e a colisão em mudanças isoladas. Exigir replay idêntico, 30 casos internos atuais preservados, novos testes verdes e 55 diagnósticos aprovados sem skips.
3. **Automatizar a cobertura.** O [workflow de release](.github/workflows/release.yml#L42) chama CTest filtrado para ZIP em Windows e Linux. Adicionar uma suíte sem GUI por alteração, publicar contagens de executados e pulados e separar a rodada externa com hashes verificados. O [ignore](.gitignore#L23) exclui o adaptador Python. Versionar um executor reproduzível, mantendo os dados externos fora do código. Rever o [TODO.md](TODO.md), que começa com tarefas de Game Boy Color alheias a esta placa.
4. **Investigar precisão temporal.** Concluir EST-02, medir CPU-01 e as buscas do SegaVDP. Antes de alterar o pipeline, registrar tempo por quadro em Release, hashes de vídeo e PCM e sequências de IRQ em cenas determinísticas de cada placa. Repetir depois sob as mesmas condições e justificar cada diferença.
5. **Ampliar a evidência independente.** Priorizar GG, Multicolor e PSG. Registrar ROM, hash, região, perfil de sprites, sequência de entrada, duração e resultado na [lista de compatibilidade](COMPATIBILITY_LIST.md). Reservar afirmações de compatibilidade para cenários realmente executados.
