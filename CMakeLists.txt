cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The tape's per read code in IRAM (tape_rem.h)
idf_build_set_property(COMPILE_OPTIONS "-DTAPE_REM_IRAM" APPEND)
# The CPC's uPD765 (UPD765_REM upd765.h): a byte of the disk is 128 T-states at 4 MHz, and a
# byte the Z80 does not take in time is an overrun, as on the real machine
idf_build_set_property(COMPILE_OPTIONS "-DUPD765_REM_STEPSTATES=128" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-DUPD765_REM_HOLD_READ=0" APPEND)
# Its code of each port access and each byte of the disk in IRAM, as the uPD765 of
# src/disk had it before UPD765_REM
idf_build_set_property(COMPILE_OPTIONS "-DUPD765_REM_IRAM" APPEND)
project(CPCESP)
