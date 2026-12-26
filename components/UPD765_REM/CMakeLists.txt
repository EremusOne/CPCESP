idf_component_register(SRCS "src/upd765.cpp" "src/disk.cpp" "src/dsk_loader.cpp" "src/upd765Controller.cpp" "src/upd765Drive.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES vfs heap esp_timer)
