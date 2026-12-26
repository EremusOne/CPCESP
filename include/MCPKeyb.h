/*

ESPectrum, a Sinclair ZX Spectrum emulator for Espressif ESP32 SoC

Copyright (c) 2023, 2024 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ZX-ESPectrum-IDF

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020, 2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Original project by Pete Todd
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

To Contact the dev team you can write to zxespectrum@gmail.com or
visit https://zxespectrum.speccy.org/contacto

*/

#ifndef MCPKEYB_h
#define MCPKEYB_h

#include <inttypes.h>

#define I2C_MASTER_SCL_IO           0           /*!< gpio number for I2C master clock IO0*/
#define I2C_MASTER_SDA_IO           27          /*!< gpio number for I2C master data  IO27*/
#define I2C_MASTER_NUM              I2C_NUM_1   /*!< I2C port number for master dev */
#define I2C_MASTER_TX_BUF_DISABLE   0           /*!< I2C master do not need buffer */
#define I2C_MASTER_RX_BUF_DISABLE   0           /*!< I2C master do not need buffer */
#define I2C_MASTER_FREQ_FASTER      400000      /*!< I2C master clock frequency */
#define I2C_MASTER_FREQ_FAST        300000      /*!< I2C master clock frequency */
#define I2C_MASTER_FREQ_MEDIUM      200000      /*!< I2C master clock frequency */
#define I2C_MASTER_FREQ_SLOW        100000      /*!< I2C master clock frequency */

// Dirección I2C del MCP23017
#define MCP23017_I2C_ADDR 0x20

// Registros de configuración del MCP23017
#define REG_IODIRA  0x00  // Dirección puerto A (1=input, 0=output)
#define REG_IODIRB  0x01  // Dirección puerto B
#define REG_GPPUA   0x0C  // Pull-up puerto A
#define REG_GPPUB   0x0D  // Pull-up puerto B
#define REG_GPIOA   0x12  // GPIO puerto A
#define REG_GPIOB   0x13  // GPIO puerto B

class MCPKeyb {

public:


    static void setup();
    static void process();

};

#endif // MCPKEYB_h
