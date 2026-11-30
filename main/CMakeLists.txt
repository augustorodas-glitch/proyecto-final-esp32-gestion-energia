# =============================================================
#  SELECTOR DE FIRMWARE  —  modificar UNICAMENTE la linea SRCS
# =============================================================
#  Este proyecto contiene DOS programas, cada uno con su propio
#  app_main(). Solo puede compilarse uno a la vez: si se listan
#  los dos, el enlazador falla por simbolo app_main duplicado.
#
#    SRCS "main.c"       -> DEMOSTRACION EN WOKWI (por defecto)
#    SRCS "main_real.c"  -> VALIDACION EN HARDWARE (ESP32 fisico)
#
#  Cambiar el nombre, guardar y volver a compilar. Ver README.md.
# =============================================================

idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc driver esp_timer)
