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

👉 **https://rodrigoux.github.io/radar-qex-install/**

Ou baixe o instalador offline para Windows na mesma página.

## Recursos

- Fontes de dados ADS-B: **OpenSky**, **adsb.lol** e **airplanes.live**, com troca automática se
  uma sair do ar
- Origem e destino do voo na tela de detalhes (toque num avião)
- Clima ao vivo (**OpenWeatherMap** ou **Open-Meteo**) e relógio
- Contorno da cidade desenhado no radar, com cache no cartão SD
- Temas **verde** e **vermelho**
- Interface em **português**, **inglês** e **italiano**
- Aviso sonoro (beep) para avião novo e emergência, com volume e tom ajustáveis
- Várias redes Wi-Fi memorizadas: conecta sozinho ao trocar de local
- Aviso na tela quando há versão nova de firmware

## Build

Projeto PlatformIO. Abra a pasta [`micro-radar-cyd`](.) e rode `pio run -t upload`.

## Hardware

ESP32-2432S028R ("Cheap Yellow Display") — ESP32 com tela ILI9341 320x240 e toque resistivo. Um
alto-falante de 8Ω no conector JST habilita os beeps (opcional).
