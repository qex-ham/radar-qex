# Micro Radar QEX

Rastreador de voos em tempo real para a placa **ESP32 CYD** (ESP32-2432S028R). Mostra os aviões ao
redor da sua localização num radar estilo osciloscópio, com o contorno da cidade ao fundo, clima e
relógio.

<p align="center">
  <img src="tela-verde.jpg" alt="Radar no tema verde" width="300">
  &nbsp;&nbsp;
  <img src="tela-vermelha.jpg" alt="Radar no tema vermelho" width="300">
</p>

## Instalação (sem toolchain)

Grave o firmware direto pelo navegador, sem VSCode nem PlatformIO:

👉 **https://qex-ham.github.io/radar-qex-install/**

Ou baixe o instalador offline para Windows na mesma página.

## Recursos

- Fontes de dados ADS-B: **OpenSky**, **adsb.lol** e **airplanes.live**, com troca automática se
  uma sair do ar
- Origem e destino do voo na tela de detalhes (toque num avião)
- Clima ao vivo (**OpenWeatherMap** ou **Open-Meteo**) e relógio
- Contorno da cidade desenhado no radar, com cache no cartão SD
- Unidades **métricas** (km/h, m, km) ou **aeronáuticas** (kt, ft, NM, ft/min)
- Temas **verde** e **vermelho**
- Interface em **português**, **inglês** e **italiano**
- Aviso sonoro (beep) para avião novo e emergência, com volume e tom ajustáveis
- Várias redes Wi-Fi memorizadas: conecta sozinho ao trocar de local
- Aviso na tela quando há versão nova de firmware

## Build

Projeto PlatformIO. Abra a pasta [`micro-radar-cyd`](.) e rode `pio run -t upload`.

## Hardware

Roda em duas placas da família "Cheap Yellow Display", com o **mesmo firmware**:

| Placa | Tela | Controlador |
|---|---|---|
| ESP32-2432S028R | 2.8", 240x320 | ILI9341 + toque resistivo XPT2046 |
| ESP32-3248S035R | 3.5", 320x480 | ST7796 + toque resistivo XPT2046 |

Não há binário separado nem opção a escolher na instalação: o firmware identifica a placa sozinho
no boot. Se por algum motivo errar, dá para forçar o modelo em **Display board**, na configuração
web.

Só a variante **R** (toque resistivo) da 3.5" é suportada. A variante C usa um toque capacitivo
GT911, que não está implementado.

Um alto-falante de 8Ω no conector JST habilita os beeps (opcional), nas duas placas.

Versao CYD por [Adib](https://abidcg.blogspot.com/2026/07/micro-radar-cyd.html?m=1) · projeto original por [Anthony Sturdy](https://github.com/AnthonySturdy/micro-radar)
