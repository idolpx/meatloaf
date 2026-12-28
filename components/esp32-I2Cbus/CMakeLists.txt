set(COMPONENT_SRCS
    "src/I2Cbus.cpp")
set(COMPONENT_ADD_INCLUDEDIRS "include")
set(COMPONENT_REQUIRES
    driver
)

register_component()

component_compile_options(PUBLIC "-DI2CBUS_COMPONENT_TRUE=1")

# Size: the firmware sdkconfig selects -Og; compile the I2C bus helper for size when linked.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
