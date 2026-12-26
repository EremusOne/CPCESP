/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC: the ESPectrum+
board's keyboard (MCP23017 over I2C), from ESPectrum's MCPKeyb.

ESPectrum, a Sinclair ZX Spectrum emulator for Espressif ESP32 SoC

Copyright (c) 2023, 2025 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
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

#include "MCPKeyb.h"
#include "CPCESP.h"
#include "Config.h"
#include "ZXKeyb.h"
#include "AudioIn.h"
#include "esp_timer.h"
#include "driver/i2c.h"


//=======================================================================================
// MCP23017 - I2C via i2c_master_cmd_begin
//=======================================================================================

#define I2C_TIMEOUT pdMS_TO_TICKS(10) // Tiempo de espera para operaciones I2C en ticks (10 ms)

static void mcp_write(uint8_t reg, uint8_t val) {
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (MCP23017_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, reg, true);
    i2c_master_write_byte(cmd, val, true);
    i2c_master_stop(cmd);
    i2c_master_cmd_begin(I2C_MASTER_NUM, cmd, I2C_TIMEOUT);
    i2c_cmd_link_delete(cmd);
}

// Escribe un byte en GPIOA y lee un byte de GPIOB en una sola transacción I2C.
// Aprovecha el auto-incremento de dirección del MCP23017 (GPIOA 0x12 → GPIOB 0x13):
// START → ADDR+W → REG_GPIOA → valor → RSTART → ADDR+R → leer GPIOB → NACK → STOP
// Devuelve false si la transacción falla (error de bus o timeout). En ese caso *read_val no es fiable.
static bool mcp_write_then_read(uint8_t write_val, uint8_t *read_val) {
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (MCP23017_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, REG_GPIOA, true);
    i2c_master_write_byte(cmd, write_val, true);
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (MCP23017_I2C_ADDR << 1) | I2C_MASTER_READ, true);
    i2c_master_read_byte(cmd, read_val, I2C_MASTER_NACK);
    i2c_master_stop(cmd);
    esp_err_t ret = i2c_master_cmd_begin(I2C_MASTER_NUM, cmd, I2C_TIMEOUT);
    i2c_cmd_link_delete(cmd);
    return ret == ESP_OK;
}

void MCPKeyb::setup() {

    // Inicializar driver I2C directamente con ESP-IDF
    i2c_config_t conf = {};
    conf.mode = I2C_MODE_MASTER;
    conf.sda_io_num = I2C_MASTER_SDA_IO;
    conf.scl_io_num = I2C_MASTER_SCL_IO;
    conf.sda_pullup_en = GPIO_PULLUP_ENABLE;
    conf.scl_pullup_en = GPIO_PULLUP_ENABLE;
    conf.master.clk_speed = 100000 * (Config::McpClkRate + 1);
    conf.clk_flags = 0;

    i2c_param_config(I2C_MASTER_NUM, &conf);

    // Nota: la ISR de este driver queda en el núcleo desde el que se instala, o sea el 0, porque setup()
    // se llama desde app_main. Con la entrada de audio a 100-125 kHz y su ISR también en el núcleo 0
    // (caso BT activo, ver AudioIn::Play()) se vieron lecturas erróneas del MCP23017 (F4 en vez de FF)
    // que el driver daba por buenas. No se pudo reproducir después, así que no se cambia de núcleo.
    i2c_driver_install(I2C_MASTER_NUM, I2C_MODE_MASTER, 0, 0, 0);

    // Detectar presencia del MCP23017 en el bus I2C.
    // Enviamos solo la dirección y comprobamos si responde con ACK.
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (MCP23017_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t ret = i2c_master_cmd_begin(I2C_MASTER_NUM, cmd, pdMS_TO_TICKS(50));
    i2c_cmd_link_delete(cmd);

    if (ret != ESP_OK) {
        printf("MCPKeyb: MCP23017 not found at address 0x%02X\n", MCP23017_I2C_ADDR);
        // Liberar driver I2C si no se encontró el dispositivo
        i2c_driver_delete(I2C_MASTER_NUM);
        // El driver no devuelve los pines: siguen conectados a la I2C en la matriz GPIO y un
        // gpio_set_level posterior no llegaría al pin. En la placa ESPectrum son SR_CLK y SR_DATA
        // del registro de desplazamiento del teclado ZX, que se configura después de esta prueba.
        gpio_reset_pin((gpio_num_t)I2C_MASTER_SCL_IO);
        gpio_reset_pin((gpio_num_t)I2C_MASTER_SDA_IO);
        return;
    }

    printf("MCPKeyb: MCP23017 detected at address 0x%02X\n", MCP23017_I2C_ADDR);

    // Configurar MCP23017:
    // Puerto A = salidas (filas del teclado)
    // Puerto B = entradas con pull-up (columnas del teclado)
    mcp_write(REG_IODIRA, 0x00);  // Puerto A todo salidas
    mcp_write(REG_IODIRB, 0xFF);  // Puerto B todo entradas
    mcp_write(REG_GPPUA,  0x00);  // Sin pull-up en puerto A
    mcp_write(REG_GPPUB,  0xFF);  // Pull-up en todo puerto B

    ZXKeyb::Exists = 2;

    printf("MCPKeyb: MCP23017 initialized (direct I2C)\n");

}

// PB7 -> B,N,M,SS,SPACE
// PB6 -> H,J,K,L,ENTER
// PB5 -> CS,Z,X,C,V
// PB4 -> Y,U,I,O,P
// PB3 -> 6,7,8,9,0
// PB2 -> A,S,D,F,G
// PB1 -> Q,W,E,R,T
// PB0 -> 1,2,3,4,5

// PA0 -> 1,Q,A,0,P,CS,ENTER,SPACE
// PA1 -> 2,W,S,9,O,Z,L,SS
// PA2 -> 3,E,D,8,I,X,K,M
// PA3 -> 4,R,F,7,U,C,J,N
// PA4 -> 5,T,G,6,Y,V,H,B

void MCPKeyb::process() {


    // Se escanea sobre una copia local y solo se publica en ZXKeyb::ZXcols si todas las transacciones
    // I2C han ido bien. Si alguna falla se conserva el estado anterior: tomar el fallo como "ninguna
    // tecla" haría que una tecla mantenida pareciese soltada y vuelta a pulsar (pulsación fantasma).
    uint8_t cols[8];
    for (int i = 0; i < 8; i++) cols[i] = 0xff;

    uint8_t keypress = 0xff;

    // Detección rápida con una sola función combinada
    bool ok = mcp_write_then_read(0x00, &keypress);


    if (ok && keypress != 0xff) {

        static const uint8_t row_patterns[5] = {0b00011110, 0b00011101, 0b00011011, 0b00010111, 0b00001111};

        for (int row = 0; row < 5; row++) {

            uint8_t row_data = 0xff;

            if (!mcp_write_then_read(row_patterns[row], &row_data)) {
                ok = false;
                break;
            }


            if (row_data != 0xff) {
                bitWrite(cols[0], row, row_data & 0x20);
                bitWrite(cols[1], row, row_data & 0x04);
                bitWrite(cols[2], row, row_data & 0x02);
                bitWrite(cols[3], row, row_data & 0x01);
                bitWrite(cols[4], row, row_data & 0x08);
                bitWrite(cols[5], row, row_data & 0x10);
                bitWrite(cols[6], row, row_data & 0x40);
                bitWrite(cols[7], row, row_data & 0x80);
            }

        }

    }

    if (ok) {
        for (int i = 0; i < 8; i++) ZXKeyb::ZXcols[i] = cols[i];
    }


}