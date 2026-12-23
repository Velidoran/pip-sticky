idf_component_register(
    SRCS "storage.cpp" "record_file.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES log vfs esp_partition
)
