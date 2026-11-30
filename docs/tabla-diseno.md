# Tabla de diseño de la demostración

**Proyecto Final — Tema 4: Gestión de energía en el ESP32**
Autor: Augusto Orlando Rodas Vélez · Universidad de Cuenca

> Este documento registra el diseño **antes** de generar el código con IA, conforme al método del curso: el estudiante diseña, la IA genera, Wokwi ejecuta y el estudiante verifica y defiende.

---

## 1. Objetivo de la demostración

Transformar el nodo de monitoreo del curso —de operación continua— en un **nodo de bajo consumo gobernado por un ciclo de trabajo**, que despierte por **temporizador** y por **GPIO**, y permita estimar la autonomía con batería.

## 2. Tabla de tareas

| Tarea | Prioridad | Mecanismo de sincronización | Recurso | Función |
|---|---|---|---|---|
| `sensado` | **5** (máxima) | Toma `mtx_adc`; escribe en `cola`; fija `BIT_SENSADO` | ADC1 (CH6, CH7) | Adquiere corriente y temperatura al inicio de la ventana activa |
| `control` | **4** | Lee `cola` con *timeout*; fija `BIT_CONTROL` | GPIO26 (LED), GPIO25 (relé) | Evalúa umbrales y acciona alarma y relé |
| `boton` | **3** | Espera `sem_boton` (entregado desde la ISR) | GPIO33 | Atiende el evento del pulsador durante la ventana activa |
| `energia` | **2** (mínima) | Espera `BIT_SENSADO \| BIT_CONTROL` en `eg` | Dominio RTC, fuentes de despertar | Cierra la ventana, estado seguro y entra en *deep sleep* |

### Justificación de las prioridades

- **`sensado` = 5.** Define el instante de muestreo; cualquier retardo introduce error temporal en la medida.
- **`control` = 4.** Debe actuar sobre la protección antes de que el nodo duerma, pero después de disponer de la medida.
- **`boton` = 3.** Evento asíncrono y esporádico; no debe desplazar a la cadena de medición y protección.
- **`energia` = 2.** La más baja a propósito: solo debe ejecutarse cuando no queda trabajo útil pendiente.

## 3. Mecanismos y por qué cada uno

| Mecanismo | Instancia | Razón de la elección |
|---|---|---|
| **Cola** | `cola` (4 × `lectura_t`) | Desacopla adquisición de actuación: `sensado` no espera a `control`, y `control` no conoce el ADC |
| **Mutex** | `mtx_adc` | ADC1 es un recurso compartido; evita configuración o lectura entrelazada |
| **Event group** | `eg` (`BIT_SENSADO`, `BIT_CONTROL`) | Permite a `energia` esperar la conclusión de **dos** tareas con una sola espera |
| **Semáforo binario** | `sem_boton` | Interrupción diferida: la ISR no imprime ni bloquea, solo señaliza |
| **`RTC_DATA_ATTR`** | `rtc_ciclos` | Única memoria alimentada en *deep sleep*; cuenta los ciclos en hardware real |

## 4. Parámetros de diseño

| Parámetro | Valor | Justificación |
|---|---|---|
| Ventana activa | **2 s** | Suficiente para medir, actuar y registrar; fija y determinista para el cálculo de autonomía |
| Período de sueño (demo) | **5 s** | Hace el ciclo observable en pocos minutos de exposición |
| Período de sueño (operativo) | **10 min** | Equilibrio entre autonomía y resolución temporal del monitoreo |
| Umbral de corriente | **15 A** | Límite típico de un ramal protegido |
| Umbral de temperatura | **40 °C** | Límite térmico de operación |
| Fondo de escala de corriente | **30 A** | Sitúa el umbral de 15 A a media escala del potenciómetro |
| Batería de diseño | **LiPo 1200 mAh / 3,7 V** | Baja impedancia interna frente a los picos transitorios del despertar |

## 5. Fuentes de despertar

| Fuente | API | Configuración | Rol |
|---|---|---|---|
| Temporizador RTC | `esp_sleep_enable_timer_wakeup()` | 5 s (demo) / 600 s (operativo) | Define el período del ciclo de trabajo |
| `ext0` sobre GPIO33 | `esp_sleep_enable_ext0_wakeup()` | Pulldown RTC, despierta en **nivel alto** | Atención bajo demanda por evento externo |

En la validación de hardware se usa el botón **BOOT** (GPIO0), que tiene *pull-up*: pull-up RTC y despertar en **nivel bajo**.

## 6. Flujo por arranque

```
Arranque (deep sleep reinicia el procesador)
   │
   ├─ Incrementar contador en memoria RTC
   ├─ Leer causa de despertar  (4 = TIMER, 2 = EXT0)
   ├─ Crear primitivas, configurar ADC y GPIO
   ├─ Lanzar las 4 tareas
   │
   ├─ VENTANA ACTIVA (2 s fijos)
   │     sensado → cola → control → LED / relé
   │     boton: atiende el evento GPIO si lo hay
   │
   ├─ Salidas a ESTADO SEGURO (LED y relé apagados)
   ├─ Registrar ventana en ticks, heap y stack
   ├─ Armar temporizador + ext0
   └─ esp_deep_sleep_start()   →   vuelve al arranque
```

## 7. Resultado esperado

1. El log muestra bloques `CICLO #n` separados por el período de sueño.
2. La ventana activa mide **200 ticks (2000 ms)**.
3. Con I > 15 A el LED enciende y el relé abre; con T > 40 °C el LED enciende y el relé permanece cerrado.
4. El pulsador genera un evento registrado dentro de la ventana activa.
5. La corriente media del ciclo permite estimar la autonomía con el *datasheet*.

## 8. Criterios de verificación

| Qué se verifica | Cómo |
|---|---|
| Duración de la ventana activa | `xTaskGetTickCount()` al inicio y al final; se reporta en ticks y ms |
| Modelo de temperatura | Fijar valores conocidos en el NTC de Wokwi y comparar con el log |
| Lógica de protección | Barrer el potenciómetro cruzando el umbral y observar LED y relé |
| Dimensionamiento de pilas | `uxTaskGetStackHighWaterMark()` por tarea |
| Ausencia de fugas de memoria | `esp_get_free_heap_size()` y mínimo histórico en cada ciclo |
| Semántica del *deep sleep* | Contraste del mismo firmware en Wokwi y en hardware real |

## 9. Limitaciones conocidas de la simulación

Verificadas con una sonda mínima **antes** de construir la demostración:

- Wokwi emula el *deep sleep* como un reinicio por watchdog (`TG1WDT_SYS_RESET`).
- No retiene la memoria RTC: el contador vuelve a 1 en cada ciclo.
- No reporta la causa de despertar: `esp_sleep_get_wakeup_cause()` devuelve 0.
- No reproduce el despertar por `ext0`.
- No mide corriente, por lo que la autonomía se calcula con el *datasheet*.

Estas limitaciones motivaron la subsección de validación en hardware del informe.
