idf_component_register(INCLUDE_DIRS . lib SRC_DIRS lib)

# Size: build the vendored FSP protocol library for size. The firmware sdkconfig selects
# CONFIG_COMPILER_OPTIMIZATION_DEBUG, so debug and release builds compile fsplib with
# -Og; -Os overrides it per target (see compile_commands.json).
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
