/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-2026 Víctor Iborra [Eremus]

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

#pragma once

/////////////////////////////////////////////////////////////////////////////////////////////////
// CODEPAGE 850 (Latin-1 Western European) string literals
/////////////////////////////////////////////////////////////////////////////////////////////////
// Acute accents
#define aacute "\xA0" // á
#define eacute "\x82" // é
#define iacute "\xA1" // í
#define oacute "\xA2" // ó
#define uacute "\xA3" // ú
#define Aacute "\xB5" // Á
#define Eacute "\x90" // É
#define Iacute "\xD6" // Í
#define Oacute "\xE0" // Ó
#define Uacute "\xE9" // Ú
// Grave accents
#define agrave "\x85" // à
#define egrave "\x8A" // è
#define igrave "\x8D" // ì
#define ograve "\x95" // ò
#define ugrave "\x97" // ù
#define Agrave "\xB7" // À
#define Egrave "\xD4" // È
#define Igrave "\xDE" // Ì
#define Ograve "\xE3" // Ò
#define Ugrave "\xEB" // Ù
// Circumflex accents
#define acirc  "\x83" // â
#define ecirc  "\x88" // ê
#define icirc  "\x8C" // î
#define ocirc  "\x93" // ô
#define ucirc  "\x96" // û
#define Acirc  "\xB6" // Â
#define Ecirc  "\xD2" // Ê
#define Icirc  "\xD7" // Î
#define Ocirc  "\xE2" // Ô
#define Ucirc  "\xEA" // Û
// Umlauts and other diacritics
#define euml   "\x89" // ë
#define iuml   "\x8B" // ï
#define uuml   "\x81" // ü
#define yuml   "\x98" // ÿ
#define Euml   "\xD3" // Ë
#define Iuml   "\xD8" // Ï
#define Uuml   "\x9A" // Ü
// Ñ tildes and Ç cedilla
#define ntilde "\xA4" // ñ
#define Ntilde "\xA5" // Ñ
#define atilde "\xC6" // ã
#define otilde "\xE4" // õ
#define Atilde "\xC7" // Ã
#define Otilde "\xE5" // Õ
#define ccedil "\x87" // ç
#define Ccedil "\x80" // Ç
// The ligatures 'œ' and 'Œ' (oelig/OElig) do not natively exist in the CP850 table.
#define aelig  "\x91" // æ
#define AElig  "\x92" // Æ
// Punctuation and symbols
#define iexcl  "\xAD" // ¡
#define iquest "\xA8" // ¿
/////////////////////////////////////////////////////////////////////////////////////////////////