# Rádio web na caixa Bluetooth, via ESP32

O ESP32 toca rádios da internet, em estéreo, numa caixa ou fone Bluetooth (A2DP), sem precisar de PC. A troca de rádio é feita pelo celular ou por um botão na placa.

```
rádio na internet  --Wi-Fi/HTTP, MP3-->  ESP32  --Bluetooth A2DP, SBC-->  caixa
```

Baseado no exemplo `a2dp_source` da Espressif.

## O que é preciso

- Placa com o **ESP32 original** (WROOM-32, WROVER, PICO-D4), com 4 MB de flash ou mais. ESP32-S2, S3, C3, C6 e H2 não servem, porque não têm Bluetooth Clássico. Veja [Placas](#placas).
- Rede Wi-Fi de **2,4 GHz**.
- ESP-IDF 6.1.

## Configurar e gravar

```
idf.py menuconfig
idf.py -p /dev/ttyUSB0 flash monitor
```

Se o `idf.py` não for encontrado, ative antes o ambiente do ESP-IDF. No menu, abra **A2DP Example Configuration**:

| Opção | Uso |
|---|---|
| Target Device MAC address | MAC da caixa; a placa conecta direto nela |
| Target Device Name | nome da caixa, usado só se o MAC estiver vazio |
| Wi-Fi network name / password | sua rede; com o nome vazio, a placa toca um tom de teste |
| Name of the board on the network | nome usado no endereço da página (padrão `radio`, ou seja, `http://radio.local`); use um diferente para cada placa |
| Extra web radio address | rádio adicional, no fim da lista (opcional); a escolhida pela busca a substitui |
| GPIO of the button | botão que troca de rádio (padrão 0, o BOOT) |

Informe a sua caixa pelo MAC ou pelo nome exato. Para descobri-los, deixe o MAC vazio e veja no monitor as linhas `Nearby device: MAC ..., name "..."`.

A senha do Wi-Fi fica em texto puro no `sdkconfig` e no firmware compilado (`build/`). Os dois estão no `.gitignore`; não os publique.

## Usar

A música começa sozinha alguns segundos depois que a caixa conecta. Há duas formas de trocar de rádio:

- **Pelo celular:** abra `http://radio.local` no navegador, na mesma rede Wi-Fi, e toque na rádio. Digite com o `http://`. Alguns celulares e roteadores não aceitam nomes `.local`; nesse caso, use `http://IP_DA_PLACA`. O IP aparece no monitor (`ready, address ...`); vale a pena reservá-lo no roteador.
- **Pelo botão BOOT:** cada toque passa para a próxima; vários toques seguidos pulam várias.

A placa volta na última rádio que tocou.

A página mostra o **nome da música**, nas rádios que o enviam (a maioria), e uma estimativa do **tempo da música**:

- A duração vem do catálogo do iTunes, consultado pelo celular. Pode ser de outra versão da música, e nem todas são encontradas.
- O tempo decorrido só é conhecido a partir da primeira troca de música depois de sintonizar, exceto na SomaFM, que publica os horários.
- Com a página aberta, a Apple recebe o nome de cada música que toca, e a SomaFM, qual rádio dela você ouve.

A página também ajusta o **volume da caixa** e acompanha os botões dela. O controle só aparece com a caixa conectada, e se ela aceitar esse comando.

O botão **Mudo** tira só o som, e a rádio continua. Mexer no volume pela página ou escolher outra rádio traz o som de volta.

### Buscar outras rádios

A página também busca rádios do mundo todo, por nome ou estilo, no [Radio Browser](https://www.radio-browser.info), um catálogo comunitário e gratuito. Dá para limitar a busca ao Brasil.

- Toque num resultado para ouvir. A rádio aparece no topo de "Minhas rádios", no lugar da última que você buscou.
- **Guardar** a transforma em favorita; **Remover** a tira da lista. Cabem 10 favoritas, que continuam lá depois de desligar a placa e também entram na sequência do botão BOOT.
- Quem consulta o catálogo é o celular, que precisa de internet. O Radio Browser recebe o texto buscado e qual rádio foi escolhida.
- A busca já esconde as rádios em `https://`, em outros formatos ou acima de 192 kbps. Mesmo assim, algumas não tocam; a página mostra o motivo.

- Não segure o BOOT ao ligar: a placa entra em modo de gravação e não toca.
- A lista de rádios fica em `main/stations.h`; depois de editar, grave de novo.
- Só servem endereços diretos `http://`, em MP3 a 44,1 kHz. Não servem `https://`, AAC nem playlists (`.pls`, `.m3u`): a memória desta placa não comporta.

A cada 10 s, o monitor serial mostra o estado: `underruns` são os cortes, e `skipped`, os trechos de MP3 descartados (alguns a cada troca de rádio são normais).

## Problemas comuns

| Sintoma | O que fazer |
|---|---|
| Log com `error: 0x4` ao conectar | a caixa não respondeu: ligue-a em modo de pareamento e desconecte-a do celular e do PC |
| `skipped ...` com a música tocando, ou `underruns` subindo | Wi-Fi lento ou com interferência: aproxime a placa do roteador e da caixa |
| A caixa se desconecta ou para de tocar | espere uns 30 s: a placa reconecta sozinha. Se não voltar, abra `http://radio.local/log` antes de reiniciar qualquer coisa: ele mostra os últimos eventos e o motivo da queda |
| A página não abre | o celular está em outra rede, ou não aceita `radio.local`, ou o IP da placa mudou: veja `ready, address ...` no monitor |

## Testes

```
tests/run.sh                    # no PC, em segundos: módulos em C e a página
tests/board.py /dev/ttyUSB0     # com a placa e a caixa ligadas, cerca de 1 minuto e meio
```

O primeiro precisa do `gcc` e do Chrome, e de o projeto já ter sido compilado uma vez. O segundo precisa do `pyserial` (o ambiente do ESP-IDF já o inclui), **reinicia a placa** e troca de rádio por alguns segundos.

## Limitações

- Wi-Fi e Bluetooth dividem o mesmo rádio, então travadas longas ainda podem causar cortes.
- Uma caixa por vez, com o codec SBC.
- Não há senha: qualquer aparelho da rede pode trocar a rádio.
- Testado só em ESP32. Para o ESP32-S31, o projeto apenas compila.

## Placas

> Levantamento de 30 de dezembro de 2026, nas páginas dos fabricantes e das lojas. Este projeto só foi testado numa WROOM-32 comum. Confira preço e estoque antes de comprar.

O que decide é o **Bluetooth Clássico**, sem o qual não há som na caixa. Na linha da Espressif, só o **ESP32 original** e o novo **ESP32-S31** têm. As placas com S3, C3, C5 ou C6 não servem, mesmo com PSRAM.

- **Este projeto (rádio em `http://`):** qualquer placa abaixo com o ESP32 original serve, com ou sem PSRAM.
- **Próximo projeto (Spotify, `https://`, AAC e pausa de alguns minutos):** exige pelo menos **4 MB de PSRAM**. O programa atual ainda não usa a PSRAM.

### Recomendação

1. **ESP32-DevKitC-VE**, da Espressif: serve para os dois projetos, com o chip mais conhecido e compatível com o que já existe para Spotify.
2. **ESP32-S31-Function-CoreBoard-1**, da Espressif: mais memória e porta de rede, para quem aceita ser dos primeiros a usar.
3. **M5Stack Core2 v1.3**: já vem com caixa, tela, bateria e alto-falante.

### Espressif

| Placa | Chip | Flash / PSRAM | Este projeto | Com PSRAM | Observação |
|---|---|---|---|---|---|
| [ESP32-DevKitC-32E](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html) | ESP32 | 4 MB / não tem | sim | não | equivale à placa testada |
| [**ESP32-DevKitC-VE**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html) | ESP32 (WROVER-E) | 8 MB / 8 MB | sim | **sim** | a versão VIE usa antena externa |
| [ESP32-Ethernet-Kit-VE](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-ethernet-kit/user_guide.html) | ESP32 (WROVER-E) | 4 MB / 8 MB | sim | sim | porta de rede; flash apertada para o Spotify |
| [**ESP32-S31-Function-CoreBoard-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html) | ESP32-S31 | 16 MB / 16 MB | compila, não testado | **sim** | porta de rede; [US$ 22,89 no lançamento](https://www.xda-developers.com/you-can-now-buy-the-esp32-s31-development-board-and-its-at-a-nice-price-point/) |
| [ESP32-S31-Korvo-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) | ESP32-S31 | 16 MB / 16 MB | compila, não testado | sim | tela, microfones, saída para alto-falante e microSD |

### M5Stack

| Placa | Chip | Flash / PSRAM | Este projeto | Com PSRAM | Observação |
|---|---|---|---|---|---|
| [**Core2 v1.3**](https://docs.m5stack.com/en/core/Core2_v1.3) | ESP32 | 16 MB / 8 MB | sim | **sim** | tela de toque; [US$ 42,90](https://shop.m5stack.com/products/m5stack-core2-esp32-iot-development-kit-v1-3). A v1.1 saiu de linha |
| [Fire v2.7](https://docs.m5stack.com/en/core/Fire_v2.7) | ESP32 | 16 MB / 8 MB | sim | sim | tela e três botões; [US$ 49,90](https://shop.m5stack.com/products/m5stack-fire-iot-development-kit-psram-v2-7) |
| [Tough](https://docs.m5stack.com/en/core/Tough) | ESP32 | 16 MB / 8 MB | sim | sim | caixa reforçada, tela de toque; US$ 49,90 |
| [StickC Plus2](https://docs.m5stack.com/en/core/StickC-Plus2) | ESP32-PICO-V3-02 | 8 MB / 2 MB | sim | não: PSRAM pequena | saiu de linha |
| [Basic v2.7](https://docs.m5stack.com/en/core/Basic_v2.7) | ESP32 | 16 MB / não tem | sim | não | tela e três botões |
| [Atom Lite](https://docs.m5stack.com/en/core/Atom-Lite) | ESP32-PICO-D4 | 4 MB / não tem | sim | não | minúscula, a menor opção para este projeto |

Não servem: CoreS3, StickS3, AtomS3 e Stamp-S3, todas com o ESP32-S3. Não encontrei placa da M5Stack com o ESP32-S31.

### Seeed Studio

| Placa | Chip | Flash / PSRAM | Este projeto | Com PSRAM | Observação |
|---|---|---|---|---|---|
| [XIAO ESP32-S31 Sense](https://github.com/Seeed-Studio/platform-seeedboards/pull/108) | ESP32-S31 | 32 MB / 32 MB | deve servir | deve servir | **ainda não lançada**; dados do código publicado pela Seeed |
| [Louder-ESP32](https://www.seeedstudio.com/Louder-ESP32-p-6401.html) | ESP32 (WROVER) | 16 MB / 8 MB | sim | sim | tem amplificador para caixas com fio; US$ 24, sem estoque |

Não servem: XIAO ESP32-C3, C6 e S3, que só têm Bluetooth LE. Hoje a Seeed não tem uma boa opção em estoque entre as que encontrei.

### Outras marcas

- **Com porta de rede e WROVER:** [Olimex ESP32-POE-WROVER](https://olimex.com/Products/IoT/ESP32/ESP32-POE) e [LilyGO T-Internet-POE](https://www.cnx-software.com/2020/06/10/ttgo-t-internet-poe-board-provides-ethernet-poe-wifi-bluetooth/) (confira se a versão tem PSRAM). Com o áudio pelo cabo, o rádio da placa fica só para o Bluetooth, mas o programa atual ainda não usa a rede com fio.
- **ESP32-S31 pequena e barata:** [Waveshare ESP32-S31-Zero](https://www.waveshare.com/esp32-s31-zero.htm), com 16 ou 32 MB de PSRAM, de US$ 8,99 a 12,99.

### Antes de comprar

- **WROVER, não WROOM:** placas parecidas vêm com WROOM, sem PSRAM.
- **Flash:** 4 MB bastam para este projeto; para o Spotify, prefira 8 ou 16 MB.
- **PSRAM no ESP32 original:** ele só acessa 4 MB diretamente, mesmo em módulos de 8 MB.
- **Botão:** o BOOT fica em outro pino em algumas placas, e algumas não o têm. Ajuste o pino no `menuconfig` ou use só a página.
- **ESP32-S31:** no ESP-IDF 6.1 ele ainda é experimental (`--preview`). Este projeto compilou para ele, mas nunca rodou numa placa dessas. Também não achei confirmação de que o cspot, usado para o Spotify, funcione nele.

Para compilar para o S31, rode `idf.py --preview set-target esp32s31`, que **apaga as suas configurações do `menuconfig`**. Depois, no `menuconfig`, escolha 16 MB de flash e a tabela de partições personalizada (`partitions.csv`).

## Outras plataformas

> Levantamento de dezembro de 2026, para a placa atual (WROOM-32, sem PSRAM).

Quase todas entregam o áudio por `https://`, para o qual falta memória nesta placa. Uma saída é uma "ponte" (ainda não implementada): um programa num PC ou Raspberry Pi sempre ligado, que converte o áudio para MP3 a 44,1 kHz e o entrega por `http://`, como se fosse mais uma rádio.

| Plataforma | Nesta placa | Observação |
|---|---|---|
| [Radio Browser](https://www.radio-browser.info) | **sim, já incluído** | de 117 rádios brasileiras em `http://` e MP3 testadas, 97 estavam no formato certo |
| [Funkwhale](https://www.funkwhale.audio) (federada, ActivityPub) | com ponte, ou talvez com servidor próprio em `http://` | o servidor open.audio permite ouvir sem conta, mas exige `https://`; reprodução não testada |
| [Audius](https://docs.audius.org/developers/api/stream-track) (descentralizada) | com ponte | MP3, mas em `https://`; a faixa testada era de 48 kHz |
| [Internet Archive](https://archive.org) | com ponte | MP3, mas o arquivo final vem por `https://` |
| [SoundCloud](https://developers.soundcloud.com/blog/api-streaming-urls) | não recomendado | está trocando o MP3 por AAC em HLS |
| [Last.fm](https://www.last.fm/api/scrobbling) | não toca música | encerrou o streaming em 2014; serve só para registrar o que foi ouvido |

## Próximos passos: Spotify

> Planejado, ainda não implementado. Levantamento de dezembro de 2026; confira preços e compatibilidade antes de comprar.

O objetivo é a placa tocar músicas do Spotify direto da internet:

- A placa aparece no app como um aparelho Spotify Connect. Exige conta Premium e uma placa com PSRAM, que a WROOM-32 não tem. Com PSRAM, a rádio também poderia aceitar `https://` e AAC.
- A biblioteca [cspot](https://github.com/GluxKind/cspot) faz isso, mas não é oficial: pode parar de funcionar se o Spotify mudar algo, e convém verificar os termos de uso.

O [squeezelite-esp32](https://github.com/sle118/squeezelite-esp32) é um firmware pronto com Spotify (via cspot) e saída para caixa Bluetooth. Exige 4 MB de flash e 4 MB de PSRAM, e serve de referência ou alternativa.

As placas indicadas estão em [Placas](#placas).

Detalhes de arquitetura e das escolhas de configuração estão no [CLAUDE.md](CLAUDE.md).

## Licença

Copyright (c) 2026 felipe. Este projeto usa a [licença MIT](LICENSE): pode ser usado, modificado e distribuído, desde que o aviso de direitos autorais seja mantido.

Partes de terceiros mantêm as próprias licenças:

- `main/main.c`, `main/bt_app_core.c` e `main/bt_app_core.h` derivam do exemplo `a2dp_source` da Espressif, publicado como Unlicense ou CC0-1.0.
- O decodificador de MP3 Helix, da RealNetworks, não está neste repositório: é baixado na compilação, sob a RPSL 1.0 ou a RCSL 1.0. Quem distribuir o firmware já compilado precisa cumprir também essa licença.
- O ESP-IDF usa a Apache 2.0 e inclui bibliotecas de Wi-Fi e Bluetooth fornecidas só em binário.
