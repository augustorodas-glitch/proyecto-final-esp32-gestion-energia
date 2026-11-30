/* =====================================================================
 *  main.c  —  DEMOSTRACION EN WOKWI
 *  Proyecto Final · Tema 4: Gestion de energia en el ESP32
 *  Diseno Electronico y Sistemas Embebidos · Universidad de Cuenca
 *  Autor: Augusto Orlando Rodas Velez
 *
 *  Nodo de monitoreo de un ramal electrico con GESTION DE ENERGIA POR
 *  CICLO DE TRABAJO. En cada arranque el nodo ejecuta una ventana activa
 *  de 2 s (adquiere, evalua umbrales, actua) y vuelve a deep sleep.
 *  Despierta por temporizador RTC o por evento en GPIO (ext0).
 *
 *  NOTA SOBRE WOKWI: el simulador emula el deep sleep como un reinicio
 *  por watchdog. No retiene la memoria RTC, no reporta la causa de
 *  despertar y no honra ext0. Eso se verifico con una sonda minima y se
 *  documenta en el informe; el comportamiento real se valida con
 *  main_real.c sobre hardware.
 * ===================================================================== */

#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_attr.h"

/* ---------------------------------------------------------------------
 * PARAMETROS DE DISENO (decisiones propias, fijadas antes de codificar)
 * -------------------------------------------------------------------*/

/* Ventana activa fija. Es el t_activo que entra en el calculo de
 * autonomia; se mantiene constante aunque las tareas terminen antes,
 * para que el ciclo sea determinista y para dar margen al evento GPIO. */
#define VENTANA_ACTIVA_MS   2000

/* 1 = sueno de 5 s, visible durante la exposicion.
 * 0 = sueno de 10 min, el periodo operativo realista usado en el
 *     calculo de autonomia del informe.                               */
#define USAR_SUENO_DEMO     1
#define SUENO_DEMO_US       (5ULL   * 1000000ULL)
#define SUENO_OP_US         (600ULL * 1000000ULL)

/* Umbrales de proteccion del ramal supervisado. 15 A corresponde al
 * limite tipico de un ramal protegido; 40 C es el limite termico.     */
#define UMBRAL_CORRIENTE_A  15.0f
#define UMBRAL_TEMP_C       40.0f

/* El potenciometro emula el transductor de corriente: 0–3,3 V -> 0–30 A,
 * de modo que el umbral de 15 A cae a media escala.                   */
#define FONDO_ESCALA_A      30.0f

/* Mapa de pines. Todos son RTC GPIO, condicion necesaria para que el
 * dominio RTC pueda manejarlos durante el sueno.                      */
#define PIN_BOTON   GPIO_NUM_33     /* pulsador de despertar (ext0)    */
#define PIN_LED     GPIO_NUM_26     /* LED de alarma                   */
#define PIN_RELE    GPIO_NUM_25     /* rele que abre el ramal          */
#define ADC_CH_I    ADC_CHANNEL_6   /* GPIO34 - corriente              */
#define ADC_CH_T    ADC_CHANNEL_7   /* GPIO35 - temperatura (NTC)      */

/* Bits del event group: senalan que cada etapa cerro su trabajo.      */
#define BIT_SENSADO (1<<0)
#define BIT_CONTROL (1<<1)

/* Mensaje que viaja por la cola de sensado hacia control.             */
typedef struct { float corriente; float temp; uint32_t tick; } lectura_t;

/* Contador de ciclos en memoria RTC.
 * RTC_DATA_ATTR coloca la variable en RTC SLOW, el unico dominio de
 * memoria que sigue alimentado en deep sleep. En hardware real el valor
 * sobrevive al sueno e incrementa 1,2,3...; en Wokwi vuelve siempre a 1
 * porque la memoria RTC no se retiene (limitacion documentada).       */
static RTC_DATA_ATTR int rtc_ciclos = 0;

/* ---------------------------------------------------------------------
 * RECURSOS COMPARTIDOS
 * -------------------------------------------------------------------*/
static adc_oneshot_unit_handle_t adc1;      /* unidad ADC1 compartida  */
static QueueHandle_t      cola;             /* sensado -> control      */
static EventGroupHandle_t eg;               /* fin de cada etapa       */
static SemaphoreHandle_t  mtx_adc;          /* exclusion mutua del ADC */
static SemaphoreHandle_t  sem_boton;        /* ISR -> tarea_boton      */

/* ---------------------------------------------------------------------
 * ISR DEL PULSADOR
 * Patron de interrupcion diferida: la ISR no imprime ni bloquea, solo
 * entrega un semaforo y cede el procesador si desbloqueo una tarea de
 * mayor prioridad. Todo el trabajo se hace en tarea_boton.
 * Durante la ventana activa esto da evidencia observable del GPIO en
 * Wokwi, que no simula el despertar por ext0 desde deep sleep.
 * -------------------------------------------------------------------*/
static void IRAM_ATTR isr_boton(void *arg){
    BaseType_t hpw = pdFALSE;
    xSemaphoreGiveFromISR(sem_boton, &hpw);
    portYIELD_FROM_ISR(hpw);
}

/* ---------------------------------------------------------------------
 * TAREA DE SENSADO — prioridad 5 (la mas alta)
 * Es la mas prioritaria porque define el instante de muestreo: cualquier
 * retardo introduce error temporal en la medida. Toma el mutex del ADC,
 * lee los dos canales, lo libera y publica el resultado en la cola.
 * Al terminar se autoelimina: su trabajo es de una sola vez por ciclo.
 * -------------------------------------------------------------------*/
static void tarea_sensado(void *pv){
    int raw_i = 0, raw_t = 0;

    /* ADC1 es un recurso compartido: el mutex evita que dos tareas
     * lo configuren o lean de forma entrelazada.                      */
    xSemaphoreTake(mtx_adc, portMAX_DELAY);
    adc_oneshot_read(adc1, ADC_CH_I, &raw_i);
    adc_oneshot_read(adc1, ADC_CH_T, &raw_t);
    xSemaphoreGive(mtx_adc);

    /* Escalado lineal del canal de corriente. */
    float corriente = (raw_i / 4095.0f) * FONDO_ESCALA_A;

    /* Temperatura por el modelo beta del NTC:
     *   divisor 10k–NTC  ->  Rntc = 10k * Vt / (3,3 - Vt)
     *   Steinhart simplificada con B = 3950 y Tref = 298,15 K
     * Verificado en Wokwi: fijando 25,0 C y 41,2 C en el componente, el
     * log imprime 25,0 C y 41,2 C. El termino 1e-6 evita dividir por 0. */
    float vt   = (raw_t / 4095.0f) * 3.3f;
    float rntc = 10000.0f * vt / (3.3f - vt + 1e-6f);
    float temp = 1.0f / ((1.0f/298.15f) + (1.0f/3950.0f)*logf(rntc/10000.0f)) - 273.15f;

    /* La cola desacopla adquisicion de actuacion: sensado no espera a
     * que control termine, y control no necesita conocer el ADC.      */
    lectura_t r = { corriente, temp, xTaskGetTickCount() };
    xQueueSend(cola, &r, 0);

    /* Metrica de verificacion: margen de pila sin usar de esta tarea. */
    printf("| Sensado    : I=%.2f A  T=%.1f C  (stack libre %u B)\n",
           corriente, temp, (unsigned)uxTaskGetStackHighWaterMark(NULL));

    xEventGroupSetBits(eg, BIT_SENSADO);
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------------
 * TAREA DE CONTROL — prioridad 4
 * Por debajo de sensado (la medida manda) y por encima de la gestion de
 * energia (hay que actuar antes de dormir). Bloquea en la cola con un
 * timeout igual a la ventana activa, de modo que nunca queda colgada.
 * -------------------------------------------------------------------*/
static void tarea_control(void *pv){
    lectura_t r;
    if(xQueueReceive(cola, &r, pdMS_TO_TICKS(VENTANA_ACTIVA_MS)) == pdTRUE){
        bool al_i = r.corriente > UMBRAL_CORRIENTE_A;
        bool al_t = r.temp      > UMBRAL_TEMP_C;

        /* Criterio de actuacion: el LED senala cualquier alarma, pero
         * solo la sobrecorriente abre el ramal. Un exceso termico se
         * notifica, no desconecta.                                    */
        gpio_set_level(PIN_LED,  al_i || al_t);
        gpio_set_level(PIN_RELE, al_i);

        printf("+------------- TABLERO DE CONTROL -------------+\n");
        printf("| Corriente : %6.2f A (umbral %.1f) %s\n", r.corriente, UMBRAL_CORRIENTE_A, al_i?"<<ALARMA":"");
        printf("| Temperatura:%6.1f C (umbral %.1f) %s\n", r.temp,      UMBRAL_TEMP_C,      al_t?"<<ALARMA":"");
        printf("| LED:%s  Rele/ramal:%s\n", (al_i||al_t)?"ON":"OFF", al_i?"ABIERTO":"CERRADO");
        printf("+----------------------------------------------+\n");

        xEventGroupSetBits(eg, BIT_CONTROL);
    }
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------------
 * TAREA DEL PULSADOR — prioridad 3
 * Mitad diferida de la ISR. Se bloquea en el semaforo sin consumir CPU;
 * cuando llega el evento aplica un antirrebote por software y deja
 * constancia en el log. Representa la atencion bajo demanda que en
 * hardware produciria el despertar por ext0.
 * -------------------------------------------------------------------*/
static void tarea_boton(void *pv){
    for(;;){
        if(xSemaphoreTake(sem_boton, portMAX_DELAY) == pdTRUE){
            vTaskDelay(pdMS_TO_TICKS(20));                /* antirrebote */
            printf(">> EVENTO GPIO33 (boton WAKE): atencion manual — LED forzado\n");
            gpio_set_level(PIN_LED, 1);
        }
    }
}

/* ---------------------------------------------------------------------
 * TAREA DE GESTION DE ENERGIA — prioridad 2 (la mas baja)
 * Es la menos prioritaria a proposito: solo debe ejecutarse cuando no
 * queda trabajo util. Cierra la ventana, deja el hardware en estado
 * seguro, arma las dos fuentes de despertar y duerme el chip.
 * -------------------------------------------------------------------*/
static void tarea_energia(void *pv){
    TickType_t t0 = xTaskGetTickCount();

    /* Espera a que sensado y control confirmen su bit. El timeout evita
     * que un fallo de una tarea impida dormir: la gestion de energia
     * nunca debe quedar bloqueada.                                    */
    xEventGroupWaitBits(eg, BIT_SENSADO|BIT_CONTROL, pdFALSE, pdTRUE, pdMS_TO_TICKS(VENTANA_ACTIVA_MS));

    /* Las tareas suelen terminar en pocos ms, pero la ventana se
     * mantiene completa: asi t_activo es siempre 2 s (determinista para
     * el calculo de autonomia) y hay tiempo de pulsar el boton.       */
    TickType_t restante = pdMS_TO_TICKS(VENTANA_ACTIVA_MS) - (xTaskGetTickCount() - t0);
    if((int)restante > 0) vTaskDelay(restante);
    TickType_t t1 = xTaskGetTickCount();

    /* ESTADO SEGURO antes de dormir. En deep sleep los GPIO normales no
     * retienen nivel (salvo hold RTC), de modo que dejar el LED o el
     * rele energizados produciria consumo o actuacion fantasma.       */
    gpio_set_level(PIN_LED, 0);
    gpio_set_level(PIN_RELE, 0);

    /* Evidencia medida: duracion real de la ventana en ticks del
     * planificador y ocupacion del heap.                              */
    printf("| Ventana activa: %lu ticks (%d ms)\n",
           (unsigned long)(t1 - t0), (int)((t1 - t0) * portTICK_PERIOD_MS));
    printf("| Heap libre    : %lu B (min %lu B)\n",
           (unsigned long)esp_get_free_heap_size(), (unsigned long)esp_get_minimum_free_heap_size());

    /* ----- Armado de las DOS fuentes de despertar ----- */
    uint64_t sueno = USAR_SUENO_DEMO ? SUENO_DEMO_US : SUENO_OP_US;

    /* Fuente 1: temporizador RTC. Define el periodo del ciclo. */
    esp_sleep_enable_timer_wakeup(sueno);

    /* Fuente 2: ext0 sobre GPIO33. El pulsador conecta el pin a 3V3, por
     * lo que el reposo debe ser bajo: se habilita el pulldown del
     * dominio RTC y se despierta por nivel alto. Wokwi no simula esta
     * fuente; en hardware real si despierta (ver main_real.c).        */
    rtc_gpio_pulldown_en(PIN_BOTON);
    rtc_gpio_pullup_dis(PIN_BOTON);
    esp_sleep_enable_ext0_wakeup(PIN_BOTON, 1);

    printf(">> deep sleep %llu s (timer) + ext0 GPIO33 [ext0 no simulado en Wokwi]\n\n",
           sueno / 1000000ULL);

    /* Se elige deep sleep y no light sleep porque el nodo no necesita
     * conservar estado entre muestras: el mayor ahorro (~10 uA frente a
     * ~0,8 mA) compensa reiniciar el contexto en cada ciclo.          */
    esp_deep_sleep_start();
}

/* ---------------------------------------------------------------------
 * app_main — se ejecuta en CADA despertar, porque el deep sleep reinicia
 * el procesador. Reconstruye las primitivas, configura perifericos y
 * lanza las cuatro tareas; luego retorna y cede al planificador.
 * -------------------------------------------------------------------*/
void app_main(void){
    rtc_ciclos++;

    /* En hardware: 4 = TIMER, 2 = EXT0. En Wokwi siempre 0, porque el
     * simulador trata la salida del sueno como un reinicio.           */
    esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    printf("\n============ CICLO #%d ============\n", rtc_ciclos);
    printf("| Causa despertar: %d (0=reset/undef,4=timer,2=ext0) t=%lld us\n",
           (int)cause, esp_timer_get_time());

    /* Primitivas de sincronizacion. Se crean en cada ciclo porque el
     * deep sleep borra la RAM ordinaria.                              */
    cola      = xQueueCreate(4, sizeof(lectura_t));
    eg        = xEventGroupCreate();
    mtx_adc   = xSemaphoreCreateMutex();
    sem_boton = xSemaphoreCreateBinary();

    /* ADC1 en modo oneshot: una conversion por lectura, suficiente para
     * un muestreo por ciclo y mas economico que el modo continuo.
     * Atenuacion de 12 dB para cubrir el rango completo de 0 a 3,3 V.  */
    adc_oneshot_unit_init_cfg_t icfg = { .unit_id = ADC_UNIT_1, .ulp_mode = ADC_ULP_MODE_DISABLE };
    adc_oneshot_new_unit(&icfg, &adc1);
    adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    adc_oneshot_config_channel(adc1, ADC_CH_I, &ccfg);
    adc_oneshot_config_channel(adc1, ADC_CH_T, &ccfg);

    /* Salidas en estado seguro desde el arranque. */
    gpio_config_t ocfg = { .pin_bit_mask = (1ULL<<PIN_LED)|(1ULL<<PIN_RELE),
                           .mode = GPIO_MODE_OUTPUT };
    gpio_config(&ocfg);
    gpio_set_level(PIN_LED, 0); gpio_set_level(PIN_RELE, 0);

    /* Pulsador: entrada con pulldown e interrupcion por flanco de
     * subida, coherente con el reposo bajo que exige el ext0.         */
    gpio_config_t bcfg = { .pin_bit_mask = (1ULL<<PIN_BOTON), .mode = GPIO_MODE_INPUT,
                           .pull_down_en = GPIO_PULLDOWN_ENABLE, .intr_type = GPIO_INTR_POSEDGE };
    gpio_config(&bcfg);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BOTON, isr_boton, NULL);

    /* Creacion de tareas. El orden de prioridades 5 > 4 > 3 > 2 impone
     * la secuencia logica del ciclo: medir, actuar, atender eventos y,
     * solo al final, dormir.                                          */
    xTaskCreate(tarea_sensado, "sensado", 4096, NULL, 5, NULL);
    xTaskCreate(tarea_control, "control", 4096, NULL, 4, NULL);
    xTaskCreate(tarea_boton,   "boton",   3072, NULL, 3, NULL);
    xTaskCreate(tarea_energia, "energia", 4096, NULL, 2, NULL);
}
