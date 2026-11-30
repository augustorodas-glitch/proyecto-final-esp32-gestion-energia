/* =====================================================================
 *  main_real.c  —  VALIDACION EN HARDWARE
 *  Proyecto Final · Tema 4: Gestion de energia en el ESP32
 *  Autor: Augusto Orlando Rodas Velez
 *  Chip verificado: ESP32-D0WDQ6 (revision v1.0), 4 MB de flash
 *
 *  PROPOSITO
 *  Este firmware NO es la demostracion: es la referencia que permite
 *  contrastar lo observado en Wokwi contra el silicio real. Reproduce el
 *  mismo ciclo de trabajo (ventana activa + deep sleep con dos fuentes
 *  de despertar), pero sin sensores ni actuadores, para que el log quede
 *  limpio y centrado en la gestion de energia.
 *
 *  QUE DEMUESTRA, y que Wokwi no reproduce:
 *    1. El contador en memoria RTC PERSISTE entre ciclos (1,2,3...).
 *    2. La causa de despertar se REPORTA: 4 = TIMER, 2 = EXT0.
 *    3. El motivo de reinicio es DEEPSLEEP, no un reset por watchdog.
 *    4. El boton SI despierta el chip por ext0.
 *
 *  DIFERENCIA DE PIN RESPECTO A LA SIMULACION
 *  En Wokwi el pulsador de despertar esta en GPIO33. En la placa fisica
 *  no hay pulsador cableado, asi que se reutiliza el boton BOOT, que
 *  esta conectado a GPIO0. Esto obliga a invertir la logica (ver abajo).
 * ===================================================================== */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "driver/rtc_io.h"

/* Boton BOOT de la DevKit = GPIO0, que es RTC GPIO y sirve para ext0.
 * ADVERTENCIA: GPIO0 es pin de strapping. Si esta en BAJO en el instante
 * del reinicio, el ESP32 arranca en modo descarga en vez de ejecutar la
 * aplicacion. Por eso el boton se TOCA y se SUELTA, nunca se mantiene. */
#define PIN_BOOT          GPIO_NUM_0

/* Misma ventana activa que la demostracion, para que los tiempos sean
 * comparables entre simulacion y hardware.                            */
#define VENTANA_ACTIVA_MS 2000

/* 5 s para observar varios ciclos durante la defensa.
 * Para el regimen operativo del informe seria (600ULL * 1000000ULL).  */
#define SUENO_US          (5ULL * 1000000ULL)

/* Variable en RTC SLOW: el unico dominio de memoria alimentado durante
 * el deep sleep. En hardware real conserva su valor entre ciclos; esa
 * persistencia es justamente una de las cosas que Wokwi no reproduce. */
static RTC_DATA_ATTR int ciclos_rtc = 0;

/* Decodifica la causa de despertar a texto, para que la captura del
 * monitor serie sea legible como figura del informe sin anotaciones.  */
static const char *causa_txt(esp_sleep_wakeup_cause_t c){
    switch(c){
        case ESP_SLEEP_WAKEUP_TIMER:     return "TIMER";
        case ESP_SLEEP_WAKEUP_EXT0:      return "EXT0 (GPIO0/BOOT)";
        case ESP_SLEEP_WAKEUP_EXT1:      return "EXT1";
        case ESP_SLEEP_WAKEUP_UNDEFINED: return "UNDEFINED (reset/arranque)";
        default:                         return "otra";
    }
}

/* Decodifica el motivo de reinicio. La distincion clave es
 * POWERON (primer arranque) frente a DEEPSLEEP (retorno del sueno):
 * en Wokwi este valor seria un reset por watchdog.                    */
static const char *reset_txt(esp_reset_reason_t r){
    switch(r){
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_SW:        return "SW";
        case ESP_RST_BROWNOUT:  return "BROWNOUT";
        default:                return "otro";
    }
}

/* ---------------------------------------------------------------------
 * app_main — se ejecuta completo en cada despertar, igual que en la
 * demostracion, porque el deep sleep reinicia el procesador.
 * -------------------------------------------------------------------*/
void app_main(void){
    ciclos_rtc++;

    esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    esp_reset_reason_t rr = esp_reset_reason();

    /* Las cuatro primeras lineas son la evidencia del contraste
     * simulacion / hardware que se reporta en el informe.             */
    printf("\n========= VALIDACION HW — CICLO #%d =========\n", ciclos_rtc);
    printf("| Contador RTC    : %d  (persiste en deep sleep real)\n", ciclos_rtc);
    printf("| Causa despertar : %d (%s)\n", (int)cause, causa_txt(cause));
    printf("| Motivo reinicio : %d (%s)\n", (int)rr, reset_txt(rr));
    printf("| Uptime          : %lld us\n", esp_timer_get_time());
    printf("| Heap libre      : %lu B\n", (unsigned long)esp_get_free_heap_size());

    /* Ventana activa equivalente a la de la demostracion. Aqui no hay
     * tareas porque el objetivo es aislar la gestion de energia.      */
    printf("| Ventana activa de %d ms...\n", VENTANA_ACTIVA_MS);
    vTaskDelay(pdMS_TO_TICKS(VENTANA_ACTIVA_MS));

    /* ----- Las dos fuentes de despertar ----- */

    /* Fuente 1: temporizador RTC. Fija el periodo del ciclo. */
    esp_sleep_enable_timer_wakeup(SUENO_US);

    /* Fuente 2: ext0 sobre el boton BOOT.
     * Logica INVERTIDA respecto a la simulacion: BOOT tiene pull-up, de
     * modo que reposa en ALTO y al pulsarlo cae a BAJO. Por eso se
     * habilita el pull-up del dominio RTC y se despierta con nivel 0,
     * mientras que en main.c (GPIO33 contra 3V3) se usa pulldown y
     * nivel 1.                                                        */
    rtc_gpio_pullup_en(PIN_BOOT);
    rtc_gpio_pulldown_dis(PIN_BOOT);
    esp_sleep_enable_ext0_wakeup(PIN_BOOT, 0);

    printf("| -> deep sleep %llu s (timer) | toca BOOT para EXT0 (no lo mantengas)\n",
           SUENO_US / 1000000ULL);

    /* A partir de aqui el chip queda en ~10 uA hasta que venza el
     * temporizador o se pulse BOOT. El retorno es un reinicio: la
     * ejecucion no continua despues de esta llamada.                  */
    esp_deep_sleep_start();
}
