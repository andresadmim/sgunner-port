# Changelog

## [0.1.0] - 2026-12-28

- Esqueleto inicial del puerto de Steel Gunner (Namco System 2)
- Núcleo 68000 (Musashi) para master y esclavo con cambio de contexto
- Emulador HD63705Z0 MCU portado desde FBNeo m6805
- Núcleo MC6809/6309 para sonido (desde ddragon-port)
- YM2151 FM y C140 PCM para audio
- C116 (paleta/recorte/IRQ raster), C123 (tilemaps), C355 (sprites con zoom)
- C148 (controlador de interrupciones master/esclavo)
- Frontend SDL3 con luz de ratón/analógico, gamepad, CRT y escalado entero
- Cargador de ROMs ZIP con inflate DEFLATE
