idf_component_register(SRC_DIRS "."
                       INCLUDE_DIRS "include"
                       REQUIRES tcp_transport esp_http_client json)

include(package_manager)
cu_pkg_define_version(${CMAKE_CURRENT_LIST_DIR})

# Size: the firmware sdkconfig selects -Og; compile the OpenAI client for size.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
