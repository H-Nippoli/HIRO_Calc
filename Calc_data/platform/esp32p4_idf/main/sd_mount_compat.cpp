// Arduino 3.3.12's SD_MMC clears SDMMC_HOST_DEFAULT().flags when it selects
// bus width. IDF 5.5.5 then calls sdmmc_host_deinit_slot() as a no-argument
// function on mount failure. Restore only the matching host's required flag,
// using a local copy so the Arduino caller's configuration remains untouched.

#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"

extern "C" esp_err_t __real_esp_vfs_fat_sdmmc_mount(const char *base_path,
                                                    const sdmmc_host_t *host_config,
                                                    const void *slot_config,
                                                    const esp_vfs_fat_mount_config_t *mount_config,
                                                    sdmmc_card_t **out_card);

extern "C" esp_err_t __wrap_esp_vfs_fat_sdmmc_mount(const char *base_path,
                                                    const sdmmc_host_t *host_config,
                                                    const void *slot_config,
                                                    const esp_vfs_fat_mount_config_t *mount_config,
                                                    sdmmc_card_t **out_card) {
    if (host_config != nullptr && host_config->deinit_p == sdmmc_host_deinit_slot &&
        (host_config->flags & SDMMC_HOST_FLAG_DEINIT_ARG) == 0) {
        sdmmc_host_t compatible_host = *host_config;
        compatible_host.flags |= SDMMC_HOST_FLAG_DEINIT_ARG;
        return __real_esp_vfs_fat_sdmmc_mount(base_path, &compatible_host, slot_config,
                                              mount_config, out_card);
    }
    return __real_esp_vfs_fat_sdmmc_mount(base_path, host_config, slot_config, mount_config,
                                          out_card);
}
