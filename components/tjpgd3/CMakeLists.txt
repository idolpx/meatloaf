
idf_component_register( SRCS "src/tjpgd.c"
                        INCLUDE_DIRS "src"
                        PRIV_REQUIRES driver
)

# Size: the firmware sdkconfig selects -Og; compile the JPEG decoder for size.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
