# Tablero del port (una fila por tarea)

Lo actualiza la sesión de integración con cada fusión. El plan, las reglas y las puertas de autorización están en `docs/PLAN_64BIT.es.md`.
Estados: **hecho** (con commit y prueba), **en curso**, **pendiente**, **esperando** (a una decisión, un permiso o un equipo).

| Hito | Tarea | Dueño | Estado | Commit | Prueba que lo demuestra |
|---|---|---|---|---|---|
| H0 | Tablero, ramas al día, nada sin commit | integración | hecho | este archivo | ramas subidas (`git ls-remote`), worktree limpio |
| — | Arena de 64 bits (2 GiB por defecto, 4 GiB disponible) | integración | hecho | `fec2e4c` | `guest_arena`, `raw_platform_arena`, `raw_platform_arena_4g`, `platform64_4g` |
| — | Platform64: imagen, imports, hilos, timers, SEH | integración | hecho | `9341c3b` y siguientes | `platform64` |
| — | Capas Win32 / DirectInput para 64 bits | platform-api | hecho | `65f3a26` (merge) | `platform64` (registro, recursos, user32, archivos) |
| — | Direct3D 9 del guest sobre la capa nue_d3d9 (GPU nula) | D3D9 | hecho | `03bb75a` (merge) | `d3d9_facade`, arranque hasta el bucle principal |
| — | DirectSound sobre la arena | integración | hecho | `a9e330c` | `dsound_install64` |
| — | Backend rápido x86_64 | integración + generador | hecho | `abcf3fd` | `fast64_boot` (misma secuencia de imports que el motor de referencia) |
| H1 | Mods completos en 64 bits (ventana, registro, gamma portados) | integración | hecho | `9364b57`, `f18c845` | `NFSU2_BOOT64_MODS=all` hasta el bucle principal; 32 bits 58/58, 64 bits 48/48 |
| H2 | Todo AOT: módulos de audio traducidos, SLEIGH fuera del producto (32 y 64) | integración + generador | hecho (SLEIGH queda solo en pruebas) | `f60eb83` (generador), `c5366fa`, `c3073bf` | partida del usuario en 32 bits (menú y carrera, 5 min): 25 bancos enlazados, 18 ejecutaron su código traducido, sin fallos, «se ve bien»; arranque 64 bits: bancos enlazados; 32 bits 59/59, 64 bits 48/48 |
| H3 | Núcleo de 64 bits sin Windows (arena POSIX, sin `windows.h`, servicios sobre NUE) | integración + platform-api + audio | hecho | `6328cd5`, `7ce945c`, `5fa2418` | CI `port64` linux-x64 (run 47449092080): núcleo, `speed_fast64` y `nfsu2_launcher64` compilan y enlazan; `guest_arena_tests` (arena POSIX) pasa y `nfsu2_launcher64 --info` corre; Windows x64 igual que antes |
| H4 | Ventana SDL3 de NUE visible en Windows x64, bgfx dibujando | nue-core, nue-gfx (verificado por integración) | hecho | `66ada58` (NUE como submódulo fijado) | `hello_gfx` de NUE: 600 frames en ventana visible (Direct3D 11, AMD); `nue_window_smoke` en el port: ventana NUE + nue_gfx + capa Direct3D 9 de NUE, 600 frames |
| H5 | El juego en la ventana de NUE en Windows x64 (GPU, entrada, audio reales) | integración + D3D9 + platform-api + audio | hecho | `047f4dc`, `8d7212d`, `a7988e3`, `8805d21`, `e1e10f7` (y NUE `6e88661`) | el usuario jugó menú, carga y carrera en `nfsu2_play64` (unos 55 fps en carrera con cargador); el registro muestra el código de los bancos de audio ejecutado traducido en 64 bits |
| H6 | Un solo launcher (`nue_main`), datos por carpeta o importación, conversión de texturas, paquetes | integración | hecho para Windows x64: `nfsu2_launcher64` y el paquete `dist/NFSU2-x64`; la importación de datos y la conversión de texturas van con H8 | `7ce65af`, `0013c01`, `d754a1f`, `2601c2a`, `2c5372f` | el usuario jugó el paquete Windows x64; `tools/test_launcher64.py` 10/10 |
| H7 | Linux x64 | integración + nue-linux | pendiente | | artefacto de CI |
| H8 | Android arm64 | integración + nue-android + generador | en curso: CI `port64` android-arm64 compila el núcleo con el NDK (x87 en `double`); falta el APK y la prueba en el teléfono | | APK instalado por `adb` y probado |
| H9 | iOS arm64 | integración + nue-ios | esperando (cuenta de Apple) | | IPA firmada probada |
| H10 | Móvil: modo táctil, controles en pantalla, HUD y menús | integración + platform-api | en curso: el táctil funciona como ratón (`effc848`, NUE `c7c97c8`); HUD táctil en la rama `hud-lab` (módulo `modules/touch_hud`); gráficos de los botones en `claude/touch-ui-assets-d8e97e` | | revisión del usuario en el teléfono |

Decisiones tomadas: x87 en arm64 = `double` por defecto en todas las salidas aarch64 (Android, iOS, macOS ARM, Linux ARM, Windows ARM); `soft80` solo como referencia o validación; x86 = `host` (usuario, 2026-12-15).
