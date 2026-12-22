set(pkg "${DENTAKU_PACKAGE_DIR}")
file(GLOB_RECURSE portable "${pkg}/libraries/DentakuPortable/src/*.cpp")
file(GLOB_RECURSE giac "${pkg}/libraries/Giac/src/*.cpp")
file(GLOB tommath "${pkg}/libraries/LibTomMath/src/*.c")
file(GLOB adapter "${pkg}/libraries/DentakuGiac/src/*.cpp")
file(GLOB gfx "${ADAFRUIT_GFX_DIR}/*.cpp")
file(GLOB busio "${ADAFRUIT_BUSIO_DIR}/*.cpp")
set(app_sources "app_main.cpp" "sd_mount_compat.cpp" "usb_msc_sync_compat.cpp" "${pkg}/dentaku/app.cpp")
if(IDF_TARGET STREQUAL "esp32p4")
    list(APPEND app_sources "long_double_math.cpp")
endif()
if(EXISTS "${pkg}/dentaku_config.hpp")
idf_build_set_property(LINK_OPTIONS "-Wl,--wrap=esp_vfs_fat_sdmmc_mount" APPEND)
idf_build_set_property(LINK_OPTIONS "-Wl,--undefined=__wrap_esp_vfs_fat_sdmmc_mount" APPEND)
idf_build_set_property(LINK_OPTIONS "-Wl,--wrap=tud_msc_scsi_cb" APPEND)
idf_build_set_property(LINK_OPTIONS "-Wl,--undefined=__wrap_tud_msc_scsi_cb" APPEND)
file(READ "${pkg}/dentaku_config.hpp" dentaku_build_config)
if(IDF_TARGET STREQUAL "esp32p4")
idf_build_set_property(LINK_OPTIONS "-Wl,--wrap=logl" APPEND)
endif()
if(IDF_TARGET STREQUAL "esp32p4" AND dentaku_build_config MATCHES "#define DENTAKU_USB_DEV_REBOOT 1")
    list(APPEND app_sources "panic_capture.cpp")
    # Arduino provides __wrap_esp_panic_handler; its callback is reached only
    # when the IDF project's linker enables the wrapper explicitly.
    idf_build_set_property(LINK_OPTIONS "-Wl,--wrap=esp_panic_handler" APPEND)
endif()
endif()
idf_component_register(SRCS ${app_sources} ${portable} ${giac} ${tommath} ${adapter} ${gfx} ${busio}
    "${ADAFRUIT_ILI9341_DIR}/Adafruit_ILI9341.cpp"
    INCLUDE_DIRS "." "${pkg}/dentaku" "${pkg}/libraries/DentakuPortable/src"
    "${pkg}/libraries/Giac/src" "${pkg}/libraries/LibTomMath/src" "${pkg}/libraries/DentakuGiac/src"
    "${ADAFRUIT_GFX_DIR}" "${ADAFRUIT_BUSIO_DIR}" "${ADAFRUIT_ILI9341_DIR}"
    REQUIRES arduino arduino_tinyusb esp_timer esp_driver_gpio esp_netif fatfs nvs_flash)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_CONFIG_H DOUBLEVAL
    GIAC_KHICAS NO_GUI GIAC_GENERIC EMBEDDED USE_GMP_REPLACEMENTS UMAP)
target_compile_options(${COMPONENT_LIB} PRIVATE -fexceptions -Wno-error -Wno-error=all -Wno-error=unknown-pragmas -Wno-error=reorder -Wno-error=misleading-indentation -O2 "$<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>")

# Giac retains the Arduino vendor warning policy; application diagnostics remain enabled.
set_source_files_properties(${giac} ${adapter} PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing;-w")
# Arduino 3.3.12 USBMSC warns about its unused >3-LUN construction path.
# Dentaku constructs exactly one LUN; keep the vendor diagnostic visible.
idf_component_get_property(arduino_lib arduino COMPONENT_LIB)
target_compile_options(${arduino_lib} PRIVATE -Wno-error=maybe-uninitialized)
