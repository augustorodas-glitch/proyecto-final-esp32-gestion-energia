# Gestión de energía en el ESP32 con FreeRTOS

**Proyecto Final — Tema 4** · Diseño Electrónico y Sistemas Embebidos
Maestría en Ciencias de la Ingeniería Eléctrica · Universidad de Cuenca
Autor: **Augusto Orlando Rodas Vélez** · Tutor: Ing. Juan Diego Belesaca, MSc.

Nodo de monitoreo de un ramal eléctrico que incorpora **gestión de energía por ciclo de trabajo**: permanece en *deep sleep* y despierta periódicamente —por temporizador RTC— o bajo demanda —por un evento en GPIO (`ext0`)— para adquirir corriente y temperatura, evaluar umbrales de protección y actuar sobre una alarma y un relé, antes de volver al estado de mínimo consumo.

Entorno: **C sobre ESP-IDF v5.4.4 + FreeRTOS** (sin APIs de Arduino). Simulación en **Wokwi**; validación en **ESP32-D0WDQ6** real.

---

## ⚠️ Este proyecto contiene DOS firmwares

| Archivo | Para qué sirve | Pulsador de despertar |
|---|---|---|
| `main/main.c` | **Demostración en Wokwi.** Nodo completo: 4 tareas FreeRTOS, sensores, alarma, relé y ciclo de deep sleep | GPIO33 (pulsador del `diagram.json`), despierta en **nivel alto** |
| `main/main_real.c` | **Validación en hardware.** Referencia mínima de gestión de energía, sin sensores, para contrastar contra Wokwi | GPIO0 = botón **BOOT** de la DevKit, despierta en **nivel bajo** |

Cada uno define su propio `app_main()`, así que **solo se compila uno a la vez**. Si se listan los dos, el enlazador falla con *símbolo `app_main` duplicado*.

### Cómo cambiar entre los dos — una sola línea

Editar **`main/CMakeLists.txt`**, primera línea (`SRCS`):

```cmake
# Para la DEMOSTRACIÓN en Wokwi  (valor por defecto del repositorio)
idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc driver esp_timer)
```

```cmake
# Para la VALIDACIÓN en hardware
idf_component_register(SRCS "main_real.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc driver esp_timer)
```

Guardar, recompilar y ejecutar. No hay que tocar ningún otro archivo.

> Si tras el cambio aparece `ninja: error: '.../main/main.c', missing and no known rule to make it`, el nombre escrito en `SRCS` no coincide con un archivo existente en `main/`.

---

## Circuito

Parte del circuito del repositorio del curso. **El único componente añadido es el pulsador de despertar** (GPIO33), justificado como fuente de atención bajo demanda (`ext0`), que es un requisito del tema.

| Componente | Pin | Función | Nota |
|---|---|---|---|
| Potenciómetro | GPIO34 (ADC1_CH6) | Emula el transductor de corriente, 0–3,3 V → 0–30 A | Solo entrada, RTC |
| Sensor NTC | GPIO35 (ADC1_CH7) | Temperatura | Solo entrada, RTC |
| LED «ALARMA» + 220 Ω | GPIO26 | Señaliza cualquier alarma | RTC |
| Módulo de relé | GPIO25 | Abre el ramal por sobrecorriente | RTC |
| Pulsador «WAKE» | GPIO33 | Fuente de despertar `ext0` | **Añadido**, RTC |

Todos los pines son RTC GPIO, condición necesaria para que el dominio RTC los maneje durante el sueño.

Umbrales: **I > 15 A** (límite típico de un ramal protegido) y **T > 40 °C**.

---

## Cómo ejecutar

### A. Demostración en Wokwi (VS Code)

1. `main/CMakeLists.txt` → `SRCS "main.c"`.
2. Compilar: `idf.py build` (o *ESP-IDF: Build your project*).
3. `F1` → **Wokwi: Start Simulator**.

> La extensión de Wokwi no compila: primero se construye el firmware y después se simula. `wokwi.toml` apunta a `build/superloop.bin` y `build/superloop.elf`.

### B. Validación en hardware

1. `main/CMakeLists.txt` → `SRCS "main_real.c"`.
2. Conectar el ESP32 por USB e identificar el puerto.
3. `idf.py -p COM3 flash monitor` (sustituir por el puerto correspondiente). Salir del monitor con `Ctrl + ]`.

---

## Qué se debe observar

### En la demostración de Wokwi (`main.c`)

1. **El ciclo de trabajo.** Cada ~7 s el nodo imprime un bloque `CICLO #n`, ejecuta la ventana activa y anuncia `deep sleep 5 s`. Luego aparece la secuencia de arranque y comienza otro ciclo.
2. **La ventana activa medida.** Al final de cada ciclo: `Ventana activa: 200 ticks (2000 ms)`. Es evidencia medida, no afirmada, y es el `t_activo` del cálculo de autonomía.
3. **La alarma por sobrecorriente.** Subir el potenciómetro por encima de media escala (> 15 A): el LED enciende y el relé pasa a `ABIERTO`.
4. **La alarma térmica.** Subir el NTC por encima de 40 °C: el LED enciende, pero el relé permanece `CERRADO` — un exceso térmico se notifica, no desconecta.
5. **La calibración de temperatura.** Fijando 25,0 °C en el componente NTC, el log imprime `T=25.0 C`. Verifica el modelo beta implementado.
6. **El evento GPIO.** Pulsar «WAKE» durante los 2 s de ventana activa imprime `>> EVENTO GPIO33 (boton WAKE)`.
7. **Las métricas.** `stack libre` por tarea y `Heap libre` en cada ciclo.

### Lo que **no** se va a ver en Wokwi (y es parte del resultado)

El simulador emula el *deep sleep* como un **reinicio por watchdog**. Por tanto:

- El contador `CICLO #` **se queda en 1**: la memoria RTC no se retiene.
- `Causa despertar` es siempre **0**: no se reporta la causa.
- El **pulsador no despierta** el chip: `ext0` no está simulado.
- El reinicio aparece como `rst:0x8 (TG1WDT_SYS_RESET)`.
- **No hay medición de corriente**: por eso la autonomía se calcula con el *datasheet*.

Esto se verificó con una sonda mínima **antes** de diseñar la demostración, y motivó la validación en hardware.

### En la validación de hardware (`main_real.c`)

Lo que la simulación no reproduce, el silicio sí:

| | Wokwi | ESP32-D0WDQ6 real |
|---|---|---|
| Contador en memoria RTC | fijo en 1 | **persiste**: 1 → 4 → 10 → 22 |
| Despertar por temporizador | reset, causa 0 | **causa 4 (TIMER)** |
| Despertar por `ext0` | no se reproduce | **causa 2 (EXT0 / BOOT)** |
| Motivo de reinicio | `TG1WDT_SYS_RESET` | **`DEEPSLEEP` (rst:0x5)** |

Para provocar el despertar por `ext0`: durante los 5 s de sueño, **tocar y soltar** el botón **BOOT**.

> **No mantener BOOT presionado.** GPIO0 es pin de *strapping*: si está en bajo en el instante del reinicio, el ESP32 arranca en modo descarga en lugar de ejecutar la aplicación.

---

## Estructura del repositorio

```
.
├── README.md                   Este archivo
├── CMakeLists.txt              Proyecto ESP-IDF (nombre: superloop)
├── wokwi.toml                  Rutas del firmware para el simulador
├── diagram.json                Circuito de Wokwi
├── docs/
│   ├── tabla-diseno.md         Diseño registrado ANTES de generar el código
│   └── bitacora-prompts.md     Bitácora de uso de IA
└── main/
    ├── CMakeLists.txt          ← aquí se elige qué firmware compilar
    ├── main.c                  Demostración (Wokwi)
    └── main_real.c             Validación (hardware)
```

---

## Resultado principal

Con una ventana activa de 2 s y un período de sueño de 10 min, la corriente media del ciclo es de **0,126 mA** (corrientes del *datasheet*: 35 mA activo a 160 MHz con radio apagada, 10 µA en *deep sleep*). Con una batería LiPo de 1200 mAh la autonomía estimada es de **≈ 317 días**, frente a **≈ 1,4 días** del mismo nodo en operación continua: una mejora de **~220×**.

Estas cifras corresponden al **módulo**. En una placa de desarrollo el consumo en sueño lo domina la electrónica de a bordo (regulador y puente USB-serie), del orden de miliamperios.

---

## Declaración de uso de IA

El código fue generado por un asistente de IA a partir de la especificación redactada por el autor, y verificado por el autor en Wokwi y en hardware real. El autor es responsable de la totalidad del material entregado. La secuencia de instrucciones se documenta en [`docs/bitacora-prompts.md`](docs/bitacora-prompts.md).
