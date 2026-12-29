idf_component_register(
    SRCS "app_main.c" "togepi_hw.c" "togepi_gfx.c" "togepi_cloud.c" "togepi_ancs.c" "togepi_nets.c" "togepi_font_tc_16.c" "togepi_font_tc_20.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash esp_wifi esp_event esp_netif esp_http_client esp_http_server esp_timer driver esp_pm bt mbedtls json
)

# Automatically pack all 48 LVGL .bin sprites + 11 WAV cries into build/assets.bin!
littlefs_create_partition_image(assets ../assets_fs FLASH_IN_PROJECT)
