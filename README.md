# Steel Gunner Port

Puerto nativo de **Steel Gunner** (Namco System 2, 1991) en C11 + SDL3.
Emula la placa arcade completa: 2× MC68000 (master/esclavo), MC6809E de sonido,
HD63705Z0 MCU de E/S, y los chips custom Namco C148/C116/C123/C355/C140/YM2151.

## Requisitos de compilación

- CMake 3.20+
- Ninja o MSVC
- SDL3 3.4.20 (se descarga automáticamente vía FetchContent)
- ROMs de MAME: `sgunner.zip` y `namcoc65.zip` (no incluidas)

## Compilación (Windows + MSVC)

```cmd
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja
cmake --build build --config Release
```

El ejecutable se genera en `build/bin/SteelGunner.exe`.

## Uso

```cmd
build/bin/SteelGunner.exe sgunner.zip
```

Arrastra `sgunner.zip` sobre la ventana si no se pasa como argumento.

## Controles

| Tecla / Gamepad | Acción |
|---|---|
| Ratón | Apuntar la pistola de luz (jugador 1) |
| Stick derecho (gamepad) | Apuntar la pistola de luz |
| Ctrl / Botón Sur (A) | Disparo (trigger) |
| Alt / Botón Este (B) | Botón 2 |
| 1 / Start | Iniciar jugador 1 |
| 2 / Back | Iniciar jugador 2 |
| 5 / Coin | Moneda jugador 1 |
| 6 | Moneda jugador 2 |
| F2 | Efecto CRT (scanlines) |
| F3 | Escalado entero / ajuste a ventana |
| F5 | Reset |
| F11 | Pantalla completa |
| ESC | Salir |

## Estructura del proyecto

```
sgunner-port/
  CMakeLists.txt
  README.md
  LICENSE
  ports/sdl/main.c      # Frontend SDL3 (ventana, audio, gamepad, ratón)
  runtime/include/sgunner/*.h   # Cabeceras del emulador
  runtime/src/*.c           # Núcleo: 68k glue, MCU, video, sonido, ROM loader
  runtime/third_party/musashi/  # Núcleo 68000 (vendored)
  tools/sgunner_inspect.c      # Herramienta CLI de inspección
  roms/                      # ROMs del usuario (no se suben al repo)
```

## Apoyar el proyecto / Donaciones

Si te gusta este port y quieres apoyar su desarrollo, puedes colaborar con una donación:

- **PayPal**: [https://paypal.me/andresadmim](https://paypal.me/andresadmim)
- **MercadoPago (Argentina)**: Alias `ecos.ruda.kilo.mp`

## Licencia

BSD 3-Clause. Véase `LICENSE`.
