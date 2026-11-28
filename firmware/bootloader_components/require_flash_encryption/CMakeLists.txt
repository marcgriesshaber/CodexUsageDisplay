idf_component_register(REQUIRES bootloader_support)

if(CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE)
    # ESP-IDF 5.5.5 implements this guard, but Kconfig exposes it only in development mode.
    idf_component_get_property(bootloader_support_lib bootloader_support COMPONENT_LIB)
    target_compile_definitions(${bootloader_support_lib} PRIVATE CONFIG_SECURE_FLASH_REQUIRE_ALREADY_ENABLED=1)
endif()