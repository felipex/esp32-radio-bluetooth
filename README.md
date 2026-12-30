# Rádio web e som do PC na caixa Bluetooth, via ESP32

O ESP32 recebe áudio pelo Wi-Fi e o envia, em estéreo, para uma caixa ou fone Bluetooth (A2DP). Há dois modos, escolhidos no `menuconfig`:

- **Rádio web:** a placa toca rádios da internet sozinha, sem o PC.
- **PC:** a placa toca o que estiver tocando no PC.

```
rádio na internet   --Wi-Fi/HTTP, MP3-->   ESP32  --Bluetooth A2DP, SBC-->  caixa
PC (send_audio.py)  --Wi-Fi/TCP, ADPCM-->  ESP32  --Bluetooth A2DP, SBC-->  caixa
```

Baseado no exemplo `a2dp_source` da Espressif.

## O que é preciso

- Placa com o **ESP32 original** (WROOM-32, WROVER, PICO-D4), com 4 MB de flash ou mais. ESP32-S2, S3, C3, C6 e H2 não servem, porque não têm Bluetooth Clássico.
- Rede Wi-Fi de **2,4 GHz**. No modo PC, o computador precisa estar na mesma rede.
- ESP-IDF 6.1.
- Só para o modo PC: Linux, Python 3 e `parec` (PulseAudio, ou PipeWire com compatibilidade PulseAudio).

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
| Audio source | **Web radio** ou **PC** (padrão) |
| Extra web radio address | rádio adicional, no fim da lista (opcional); a escolhida pela busca a substitui |
| GPIO of the button | botão que troca de rádio (padrão 0, o BOOT) |
| TCP port that receives audio | porta do modo PC (padrão 5000) |

O `sdkconfig.defaults` já vem com o nome e o MAC de uma caixa específica: troque pelos da sua. Para descobri-los, deixe o MAC vazio e veja no monitor as linhas `Nearby device: MAC ..., name "..."`.

A senha do Wi-Fi fica em texto puro no `sdkconfig` e no firmware compilado (`build/`). Os dois estão no `.gitignore`; não os publique.

## Modo rádio web

A música começa sozinha alguns segundos depois que a caixa conecta. Há duas formas de trocar de rádio:

- **Pelo celular:** abra `http://IP_DA_PLACA` no navegador, na mesma rede Wi-Fi, e toque na rádio. O IP aparece no monitor (`ready, address ...`); vale a pena reservá-lo no roteador.
- **Pelo botão BOOT:** cada toque passa para a próxima; vários toques seguidos pulam várias.

A placa volta na última rádio que tocou.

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

## Modo PC

1. Ligue a placa e a caixa. Se a caixa não conectar em uns 20 s, coloque-a em modo de pareamento.
2. Veja o IP da placa no monitor (`ready, address ...`). Vale a pena reservá-lo no roteador.
3. Com a música tocando no PC, rode:

```
tools/send_audio.py IP_DA_PLACA
```

`Ctrl-C` encerra. É enviado tudo o que sai na saída de som padrão do PC, inclusive notificações.

`tools/send_audio.py IP_DA_PLACA --tone` envia um tom que alterna entre esquerda e direita, útil para testar sem música.

### Estatísticas

A cada 10 s, o `send_audio.py` mostra uma linha enviada pela placa:

```
ESP32: received 7623 KB, buffer 99%, underruns 0, dropped 485 KB, free heap 38560 (min 30852)
```

| Campo | Significado |
|---|---|
| `buffer` | reserva de áudio na placa; o normal é perto de 90% ou mais |
| `underruns` | cortes por falta de áudio desde o início do envio |
| `dropped` | áudio descartado; sobe enquanto a caixa não está tocando |
| `free heap` | memória livre agora e a menor desde que a placa ligou, em bytes |

Prefira essas linhas ao monitor serial durante o uso: abrir a porta serial pode reiniciar a placa.

## Problemas comuns

| Sintoma | O que fazer |
|---|---|
| Log com `error: 0x4` ao conectar | a caixa não respondeu: ligue-a em modo de pareamento e desconecte-a do celular e do PC |
| `skipped ...` com a música tocando, ou `underruns` subindo | Wi-Fi lento ou com interferência: aproxime a placa do roteador e da caixa |
| `unknown audio format` no monitor | o `send_audio.py` em execução é de outra versão: feche e rode de novo |
| `timed out` ou `No route to host` | o IP da placa mudou, ou já há outro envio ativo (só um por vez) |

## Limitações

- No modo PC, atraso de cerca de 1,5 s, mais o da caixa. Serve para música, não para vídeo.
- Wi-Fi e Bluetooth dividem o mesmo rádio, então travadas longas ainda podem causar cortes.
- Uma caixa por vez, com o codec SBC.
- Não há senha: qualquer aparelho da rede pode trocar a rádio ou, no modo PC, enviar som.
- Testado só em ESP32. A configuração para ESP32-S31 vem do exemplo original e não foi testada aqui.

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

### Escolha da placa

Recomendada: **ESP32-WROVER-E, de preferência com porta de rede**. Com o áudio chegando pelo cabo, o rádio fica só para o Bluetooth, e a PSRAM permite um buffer muito maior.

| Placa | Prós | Contras |
|---|---|---|
| WROVER-E com rede ([Olimex ESP32-POE-WROVER](https://olimex.com/Products/IoT/ESP32/ESP32-POE), [LilyGO T-Internet-POE](https://www.cnx-software.com/2020/06/10/ttgo-t-internet-poe-board-provides-ethernet-poe-wifi-bluetooth/)) | a mais estável para caixa Bluetooth | mais cara; precisa de cabo |
| WROVER-E comum (DevKit) | simples e barata | Wi-Fi e Bluetooth dividem o rádio |
| [ESP32-S31](https://www.cnx-software.com/2026/05/22/esp32-s31-development-boards-iot-smart-audio-and-hmi-applications/) | mais nova e potente, com Bluetooth Clássico e Wi-Fi 6 | sem confirmação de que o cspot rode nela |
| ESP32-S3 com PSRAM | rápida e fácil de achar | sem Bluetooth Clássico: só toca com DAC e caixa com fio |

Ao comprar, confira:

- se o anúncio diz **WROVER** e PSRAM, porque placas parecidas vêm com WROOM, sem PSRAM;
- a flash: 4 MB é o mínimo e fica apertado com Spotify e rádio juntos; prefira 8 ou 16 MB;
- a PSRAM: o ESP32 original só acessa 4 MB diretamente, mesmo em módulos de 8 MB.

Detalhes de arquitetura e das escolhas de configuração estão no [CLAUDE.md](CLAUDE.md).
