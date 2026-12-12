/*
 * SPDX-FileCopyrightText: 2015-2022 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: 2026 Pitkadev OÜ
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The ESP-IDF 5.3 second-stage bootloader (components/bootloader/subproject/main/
 * bootloader_start.c) with one change, in selected_boot_partition(): the "test" app partition,
 * where the Pusk launcher lives, is started
 *   - after a power-on: switching the Cardputer off and on always brings the menu back;
 *   - after a wake from deep sleep: the way the shop (and the "menu" command) returns to Pusk;
 *   - when otadata points at no app (a fresh install, or after Pusk cleared it).
 * After any other reset (esp_restart(), a crash, a watchdog) the app that otadata points at
 * starts, as usual: that is the app Pusk launched, and how Pusk launches it.
 */
#include <stdbool.h>
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "bootloader_init.h"
#include "bootloader_utility.h"
#include "bootloader_common.h"
#include "bootloader_flash_priv.h"
#include "esp_flash_partitions.h"

static const char *TAG = "pusk";

static int select_partition_number(bootloader_state_t *bs);
static int selected_boot_partition(const bootloader_state_t *bs);

void __attribute__((noreturn)) call_start_cpu0(void)
{
    // 1. Hardware initialization
    if (bootloader_init() != ESP_OK) {
        bootloader_reset();
    }

    // 2. Select the number of boot partition
    bootloader_state_t bs = {0};
    int boot_index = select_partition_number(&bs);
    if (boot_index == INVALID_INDEX) {
        bootloader_reset();
    }

    // 3. Load the app image for booting
    bootloader_utility_load_boot_image(&bs, boot_index);
}

static int select_partition_number(bootloader_state_t *bs)
{
    if (!bootloader_utility_load_partition_table(bs)) {
        ESP_LOGE(TAG, "load partition table error!");
        return INVALID_INDEX;
    }
    return selected_boot_partition(bs);
}

// True if otadata names no app: a fresh install, or Pusk cleared it. (The stock selection would
// then start ota_0 and write otadata for it.)
static bool otadata_empty(const bootloader_state_t *bs)
{
    if (bs->ota_info.offset == 0 || bs->ota_info.size < 2 * SPI_FLASH_SEC_SIZE) {
        return true;
    }
    const esp_ota_select_entry_t *d = bootloader_mmap(bs->ota_info.offset, bs->ota_info.size);
    if (!d) {
        return false;
    }
    esp_ota_select_entry_t a = d[0], b = d[SPI_FLASH_SEC_SIZE / sizeof(esp_ota_select_entry_t)];
    bootloader_munmap(d);
    return !bootloader_common_ota_select_valid(&a) && !bootloader_common_ota_select_valid(&b);
}

static int selected_boot_partition(const bootloader_state_t *bs)
{
    if (bs->test.offset != 0) {
        soc_reset_reason_t reason = esp_rom_get_reset_reason(0);
        if (reason == RESET_REASON_CHIP_POWER_ON || reason == RESET_REASON_CORE_DEEP_SLEEP || otadata_empty(bs)) {
            ESP_LOGI(TAG, "reset reason %d: starting the launcher", (int)reason);
            return TEST_APP_INDEX;
        }
    }
    // Otherwise the app that otadata points at (no launcher in the table: the stock behaviour).
    return bootloader_utility_get_selected_boot_partition(bs);
}

// Return global reent struct if any newlib functions are linked to bootloader
struct _reent *__getreent(void)
{
    return _GLOBAL_REENT;
}
