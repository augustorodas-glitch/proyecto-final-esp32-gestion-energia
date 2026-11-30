# Bitácora de prompts

**Proyecto Final — Tema 4: Gestión de energía en el ESP32**
Autor: Augusto Orlando Rodas Vélez · Universidad de Cuenca
Asistente utilizado: Claude (Anthropic)

> Se registra la secuencia de instrucciones dadas al asistente de IA, en orden cronológico, junto con lo que el estudiante aportó y verificó en cada etapa. El estudiante es responsable de todo el material entregado; responder «lo hizo la IA» no es una justificación válida.

---

## P1 — Encuadre del proyecto

> «Ayúdame generando la guía paso a paso de este proyecto final; elegí el tema 4 de gestión de energía. Ten en cuenta que al final vas a generar el informe final, así que pídeme las capturas que necesites.»

**Aporte del estudiante:** enunciado del proyecto, elección del tema, `diagram.json` del nodo del curso.
**Resultado:** plan por fases (investigación, diseño, especificación, simulación, medición, informe).

---

## P2 — Verificación previa del simulador

> «¿Qué modos de sueño simula realmente Wokwi?»

**Motivo:** el enunciado recomienda confirmarlo antes de diseñar.
**Resultado:** sonda mínima en ESP-IDF que imprime el contador en memoria RTC y la causa de despertar.
**Verificación del estudiante:** ejecutada en Wokwi. Resultado medido: `boot` fijo en 1, `cause = 0`, reinicio `TG1WDT_SYS_RESET`. El simulador emula el *deep sleep* como un reinicio.

---

## P3 — Segunda sonda: despertar por GPIO

> «Reescribe el `diagram.json` completo agregando el pulsador y prueba si Wokwi honra el `ext0`.»

**Verificación del estudiante:** pulsador añadido en GPIO33 y ejecutado. Resultado: el botón no despierta el chip; solo el temporizador reinicia. **Wokwi no simula `ext0`.**
**Consecuencia de diseño:** la autonomía se calculará con el *datasheet* y la semántica del sueño se validará en hardware.

---

## P4 — Decisiones de diseño (aportadas por el estudiante)

El estudiante fijó, antes de pedir código:

- Ventana activa de **2 s**.
- Sueño de **5 s** en la demostración y **10 min** como período operativo.
- Batería de referencia: **LiPo 1200 mAh / 3,7 V**, elegida por su baja impedancia interna frente a los picos transitorios del despertar; **Li-ion 2000 mAh** como caso comparativo.
- Umbral de **15 A**, mantenido como límite típico de un ramal protegido.

---

## P5 — Especificación entregada a la IA

> «Nodo de monitoreo de un ramal eléctrico con gestión de energía por ciclo de trabajo, en ESP-IDF v5.x + FreeRTOS (sin Arduino), partiendo del circuito del curso (potenciómetro = corriente en GPIO34, NTC en GPIO35, LED en GPIO26, relé en GPIO25) más un pulsador de despertar en GPIO33. Ventana activa de 2 s con tres tareas —`sensado` (prio 5), `control` (prio 4), `energia` (prio 2)— coordinadas por cola, mutex y event group. Umbrales I > 15 A y T > 40 °C → alarma en LED y apertura del ramal por el relé. Al cerrar la ventana: estado seguro de las salidas, armado de temporizador y `ext0`, y `esp_deep_sleep_start()`. El log debe reportar número de ciclo, causa de despertar, lecturas, estado de actuadores, ticks de la ventana activa, *stack high-water mark* y heap libre.»

**Resultado:** `main/main.c`.

---

## P6 — Verificación y corrección del código generado

**Verificaciones ejecutadas por el estudiante en Wokwi:**

| Comprobación | Resultado |
|---|---|
| Ventana activa | `200 ticks (2000 ms)` — correcto |
| Modelo de temperatura | NTC fijado en 25,0 °C → log `T=25.0 C`; en 41,2 °C → `T=41.2 C` |
| Alarma por sobrecorriente | I = 30 A → LED encendido y relé `ABIERTO` |
| Alarma térmica | T = 41,2 °C → LED encendido, relé `CERRADO` (correcto por diseño) |
| Evento GPIO | Pulsador atendido dentro de la ventana activa |

**Incidencias detectadas y corregidas durante el trabajo:**

1. Se intentó ejecutar el proyecto con el botón *Run* genérico del editor, que compila con `gcc` del PC. Error `gcc no se reconoce`. **Corrección:** el código ESP-IDF se compila con `idf.py build` y se simula con la extensión de Wokwi.
2. Al renombrar el archivo fuente, el build falló con `ninja: error: main.c missing and no known rule to make it`. **Causa:** `main/CMakeLists.txt` apunta a un nombre de archivo concreto. **Corrección:** mantener la coherencia entre `SRCS` y el archivo existente.
3. Se listaron los dos archivos a la vez en `SRCS`. **Causa:** ambos definen `app_main()`. **Corrección:** compilar uno solo por vez.

---

## P7 — Variante de validación en hardware

> «Adapta una variante `main_real.c` centrada en la gestión de energía, que decodifique la causa de despertar y el motivo de reinicio a texto y mantenga el contador en memoria RTC, para contrastar con la simulación.»

**Ajuste pedido por el estudiante:** usar el botón **BOOT** de la DevKit en lugar de un pulsador externo.
**Consecuencia técnica identificada:** BOOT está en GPIO0, con *pull-up*, de modo que la lógica se invierte (pull-up RTC y despertar en nivel bajo); además GPIO0 es pin de *strapping*, por lo que debe tocarse y soltarse.

**Verificación del estudiante sobre ESP32-D0WDQ6 (rev. v1.0):** contador RTC persistente (1 → 4 → 10 → 22), `causa 4 (TIMER)`, `causa 2 (EXT0/BOOT)` y reinicio `DEEPSLEEP`. Confirma lo que la simulación no reproduce.

---

## P8 — Cálculo de autonomía

> «Calcula la corriente media y la autonomía a partir de las corrientes del *datasheet* del ESP32 para las baterías LiPo 1200 mAh y Li-ion 2000 mAh, con una tabla de sensibilidad al período de sueño.»

**Decisión del estudiante:** usar el **valor medio** del rango de *modem-sleep* a 160 MHz (35 mA) en lugar del extremo superior.
**Resultado:** 0,126 mA de corriente media; ≈ 317 días con la LiPo de 1200 mAh.

---

## P9 — Documentación

Marco teórico, informe IEEE, diapositivas y este repositorio. Todo el contenido técnico se apoya en mediciones realizadas y verificadas por el estudiante.

---

## Resumen del uso de IA

| Aportado por el estudiante | Generado por la IA |
|---|---|
| Elección del tema y lectura del enunciado | Redacción de código a partir de la especificación |
| Circuito base y decisión del componente añadido | Estructura del informe y de las diapositivas |
| Parámetros de diseño (ventana, períodos, umbrales, batería) | Cálculos de autonomía a partir de los datos del *datasheet* |
| Ejecución de todas las simulaciones y pruebas en hardware | Comentarios y documentación |
| Verificación y validación de cada resultado | — |
