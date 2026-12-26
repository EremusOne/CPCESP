# Lista explicita de fuentes.
#
# Antes esto era un FILE(GLOB_RECURSE src/*.*), lo que hacia que cualquier
# directorio abandonado bajo src/ entrase en el binario sin que nadie lo
# notase. Asi entraba src/765disk/ (la emulacion de FDC anterior a
# src/disk/upd765*), y con ella un <iostream> que arrastraba toda la cadena
# de iostreams y locales de libstdc++.
#
# Al anadir un fuente nuevo hay que anadirlo aqui.

set(app_sources
    main.cpp
    CPCESP.cpp
    CPU.cpp
    Z80_JLS.cpp
    MemESP.cpp
    Ports.cpp
    gate_array.cpp
    CRTC.cpp
    Video.cpp
    Font.cpp
    Tape.cpp
    Snapshot.cpp
    Cartridge.cpp
    Config.cpp
    FileUtils.cpp
    ZXKeyb.cpp
    MCPKeyb.cpp
    CaptureBMP.cpp
    CPCMouse.cpp

    OSDMain.cpp
    CreditsInflate.cpp
    cpc_icons.cpp

    miniz/miniz.c
)

idf_component_register(SRCS ${app_sources})
