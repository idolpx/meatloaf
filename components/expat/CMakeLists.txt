idf_component_register(SRCS "expat/expat/lib/xmlparse.c"
                            "expat/expat/lib/xmlrole.c"
                            "expat/expat/lib/xmltok.c"
                            "expat/expat/lib/xmltok_impl.c"
                            "expat/expat/lib/xmltok_ns.c"
                    INCLUDE_DIRS expat/expat/lib port/include)

target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_EXPAT_CONFIG_H)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_GETRANDOM)

# Temporary suppress "fallthrough" warnings until they are fixed in expat repo
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-implicit-fallthrough)

# Size: compile expat for size instead of -Og (the firmware sdkconfig selects
# CONFIG_COMPILER_OPTIMIZATION_DEBUG in every build type), and use expat's
# XML_MIN_SIZE option so all encodings share one generic tokenizer instead of
# a separate 1-byte and two 2-byte copies. The same documents parse the same
# way; XML parsing is slower because byte classification is a call per byte.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
target_compile_definitions(${COMPONENT_LIB} PRIVATE XML_MIN_SIZE)
