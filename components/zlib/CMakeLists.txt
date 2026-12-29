idf_component_register(INCLUDE_DIRS zlib SRC_DIRS zlib)

target_compile_definitions(${COMPONENT_LIB} PRIVATE PPM_SUPPORTED)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_MATH_H)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_CTYPE_H)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_UNISTD_H)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_ERRNO_H)

target_compile_options(${COMPONENT_LIB} PRIVATE  
    -Wno-unused-function
    -Wno-implicit-int
    -Wno-return-type
    -Wno-format-extra-args
    -Wno-unused-parameter
    -Wno-unused-const-variable
    -Wno-implicit-fallthrough
)

# Size: the firmware sdkconfig compiles zlib with -Og in both debug and release builds.
# Build this component for size instead (compression and decompression may run a little
# slower).
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)

# Size: compute CRC-32 byte by byte instead of with the braided tables. The result is
# the same, but the braided tables and code are not built (CRC-32 of large buffers is
# slower).
target_compile_definitions(${COMPONENT_LIB} PRIVATE Z_TESTW=0)