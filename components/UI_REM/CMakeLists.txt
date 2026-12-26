idf_component_register(
    SRCS "src/ui_rem.cpp" "src/ui_rem_menu.cpp" "src/ui_rem_dialogs.cpp" "src/ui_rem_text.cpp" "src/ui_rem_files.cpp" "src/ui_rem_filedialog.cpp" "src/ui_rem_icons.cpp" "src/ui_rem_list.cpp" "src/ui_rem_shortcuts.cpp" "src/ui_rem_joy.cpp" "src/ui_rem_credits.cpp" "src/ui_rem_credits_engine.cpp" "src/ui_rem_welcome.cpp" "src/ui_rem_panel.cpp"
    INCLUDE_DIRS "include"
    REQUIRES ESP32video fabgl esp_timer vfs fatfs
)
