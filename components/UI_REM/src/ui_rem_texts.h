/*

UI_REM, the interface shared by the RETROESPMachine emulators, from ESPectrum's OSD

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Inspired by Pete Todd's Awful Spectrum Emulator
https://github.com/retrogubbins/paseVGA

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

*/

// Texts of UI_REM's own generic controls (the file browser and its indexer).
// CP850, the codepage of every emulator's interface font. Languages in the
// order the emulators number them: English, Spanish, Portuguese, Italian,
// French. An emulator without some of them never asks for those.

#pragma once

#include "fabgl.h"

#define UI_NLANGS 5

static inline uint8_t uiLang(uint8_t lang) { return lang < UI_NLANGS ? lang : 0; }

// File dialog status bar: '&' marks the hot key letter
static const char *FD_NEW[UI_NLANGS] = { "&New" , "&Nuevo" , "&Novo", "&Nuovo", "&Nouv." };
static const char *FD_MKDIR[UI_NLANGS] = { "&Mkdir" , "&Mkdir" , "&Mkdir", "&Mkdir", "&Mkdir" };
static const char *FD_FIND[UI_NLANGS] = { "&Find" , "B&\xA3sq." , "&Proc.", "&Cerca", "R&ech." };
static const char *FD_RENAME[UI_NLANGS] = { "&Ren" , "&Ren." , "&Ren.", "&Rin.", "&Ren." };
static const char *FD_DELETE[UI_NLANGS] = { "&Del" , "&Borr." , "&Del.", "&Elim.", "&Suppr." };
static const char *FD_TYPE[UI_NLANGS] = { "&Type" , "&Tipo" , "&Tipo", "&Tipo", "&Type" };
static const char *FD_INPUT[UI_NLANGS] = { "Name: " , "Nomb: " , "Nome: ", "Nome: ", "Nom: " };
static const char *FD_FINDPROMPT[UI_NLANGS] = { "&Find: " , "B&\xA3sq: " , "&Proc: ", "&Cerca: ", "R&ech: " };

// Hot keys, with SHIFT: new, mkdir, find, rename, delete (upper and lower case)
static const fabgl::VirtualKey FD_KEYS[UI_NLANGS][10] = {
    {fabgl::VK_N, fabgl::VK_n, fabgl::VK_M, fabgl::VK_m, fabgl::VK_F, fabgl::VK_f, fabgl::VK_R, fabgl::VK_r, fabgl::VK_D, fabgl::VK_d},
    {fabgl::VK_N, fabgl::VK_n, fabgl::VK_M, fabgl::VK_m, fabgl::VK_U, fabgl::VK_u, fabgl::VK_R, fabgl::VK_r, fabgl::VK_B, fabgl::VK_b},
    {fabgl::VK_N, fabgl::VK_n, fabgl::VK_M, fabgl::VK_m, fabgl::VK_P, fabgl::VK_p, fabgl::VK_R, fabgl::VK_r, fabgl::VK_D, fabgl::VK_d},
    {fabgl::VK_N, fabgl::VK_n, fabgl::VK_M, fabgl::VK_m, fabgl::VK_C, fabgl::VK_c, fabgl::VK_R, fabgl::VK_r, fabgl::VK_E, fabgl::VK_e},
    {fabgl::VK_N, fabgl::VK_n, fabgl::VK_M, fabgl::VK_m, fabgl::VK_E, fabgl::VK_e, fabgl::VK_R, fabgl::VK_r, fabgl::VK_S, fabgl::VK_s}
};

// File info popup
static const char *FD_INFO_NAME[UI_NLANGS] = { "Name ", "Nombre ", "Nome ", "Nome ", "Nom " };
static const char *FD_INFO_TYPE[UI_NLANGS] = { "Type ", "Tipo ", "Tipo ", "Tipo ", "Type " };
static const char *FD_INFO_FILE[UI_NLANGS] = { " file", "", "", "", "" };
static const char *FD_INFO_SIZE[UI_NLANGS] = { " Size ", " Tama\xA4o ", " Tamanho ", " Dimensione ", " Taille " };
static const char *FD_INFO_DATE[UI_NLANGS] = { "Date ", "Fecha ", "Data ", "Data ", "Date " };
static const char *FD_INFO_FOLDER[UI_NLANGS] = { "Folder ", "Carpeta ", "Pasta ", "Cartella ", "Dossier " };
static const char *FD_INFO_ITEMS[UI_NLANGS] = { " items", " elementos", " itens", " elementi", " \x82l\x82ments" };
static const char *FD_INFO_NOINDEX[UI_NLANGS] = { "Not indexed", "No indexada", "N\xC6o indexada", "Non indicizzata", "Non index\x82" "e" };
static const char *FD_INFO_READONLY[UI_NLANGS] = { "  Read only", "  Solo lectura", "  Somente leitura", "  Sola lettura", "  Lecture seule" };
static const char *FD_INFO_ENTRIES[UI_NLANGS] = { "Contents ", "Contiene ", "Cont\x82m ", "Contiene ", "Contient " };
static const char *FD_INFO_FILES[UI_NLANGS] = { " files", " ficheros", " arquivos", " file", " fichiers" };
static const char *FD_INFO_PACKED[UI_NLANGS] = { "Packed ", "Comprimido ", "Compactado ", "Compresso ", "Compress\x82 " };
static const char DECIMAL_POINT[UI_NLANGS] = { '.', ',', ',', ',', ',' };

// Messages
static const char *FD_ZIPERROR[UI_NLANGS] = { "ZIP file error: ", "Error de archivo ZIP: ", "Erro de arquivo ZIP: ", "Errore nel file ZIP: ", "Erreur de fichier ZIP: " };
static const char *FD_FILEERROR[UI_NLANGS] = { "File error: ", "Error de archivo: ", "Erro de arquivo: ", "Errore nel file: ", "Erreur de fichier: " };
static const char *FD_FILEEXISTS[UI_NLANGS] = { "File exists", "El archivo ya existe", "Arquivo existe", "Il file \x8A gi\x85 presente", "Le fichier existe d\x82j\x85" };
static const char *FD_DIREXISTS[UI_NLANGS] = { "Directory exists", "El directorio ya existe", "Diret\xA2rio existe", "Cartella gi\x85 presente", "Le dossier existe d\x82j\x85" };
static const char *FD_DIRNOTEMPTY[UI_NLANGS] = { "Directory not empty", "Directorio no vacio", "Diret\xA2rio n\xC6o est\xA0 vazio", "La cartella non \x8A vuota", "Dossier non vide" };
static const char *FD_READONLY[UI_NLANGS] = { "Read only file", "Archivo de solo lectura", "Arquivo de somente leitura", "File in sola lettura", "Fichier en lecture seule" };
static const char *FD_DELETE_FILE[UI_NLANGS] = { "Delete file", "Borrar archivo", "Excluir arquivo", "Elimino il file", "Supprimer le fichier" };
static const char *FD_DELETE_DIR[UI_NLANGS] = { "Delete directory", "Borrar directorio", "Excluir diret\xA2rio", "Elimino la cartella", "Supprimer le dossier" };
static const char *FD_SURE[UI_NLANGS] = { "Are you sure?", "\xA8" "Desea continuar?", "Quer continuar?", "Sei sicuro?", "\xD2tes-vous s\x96r ?" };

// Indexing progress
static const char *FD_INDEXING[UI_NLANGS] = { "Indexing", "Indexando", "Indexa\x87\xC6o", "Creo l'indice", "Indexation" };
static const char *FD_INDEXING_SORT[UI_NLANGS] = { "  Sorting   ", "   Ordenando   ", "   Ordena\x87\xC6o   ", "  Riordino   ", "    Tri     " };
static const char *FD_INDEXING_CLEAN[UI_NLANGS] = { "  Cleaning  ", "   Limpiando   ", "   Limpando    ", "  Eliminazione  ", " Nettoyage  " };
