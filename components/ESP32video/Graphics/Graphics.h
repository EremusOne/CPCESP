/*
	Author: bitluni 2019
	License:
	Creative Commons Attribution ShareAlike 4.0
	https://creativecommons.org/licenses/by-sa/4.0/

	For further details check out:
		https://youtube.com/bitlunislab
		https://github.com/bitluni
		http://bitluni.net

	Modified for ESPectrum and the RETROESPMachine emulators:
	Copyright (c) 2023-2026 Víctor Iborra [Eremus]
*/

#pragma once

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "Font.h"

class Graphics {
  public:
    typedef unsigned char Color;
    static const Color RGBAXMask = 0x3f;
    Color SBits;

    int cursorX, cursorY, cursorBaseX;
    long frontColor, backColor;
    Font *font;
    Color **frameBuffer;
    int xres;
    int yres;
    int scanlines;

    Graphics(int xres = 0, int yres = 0, int scanlines = 0) {
        this->xres = xres;
        this->yres = yres;
        this->scanlines = scanlines;
        font = nullptr;
        cursorX = cursorY = cursorBaseX = 0;
        frontColor = 0xff;
        backColor = 0x00;
        frameBuffer = nullptr;
        SBits = 0xc0;
    }

    virtual ~Graphics() {}

    // Color conversion methods (6-bit RGB222 + sync bits)
    inline int R(Color c) const {
        return (((int)c & 3) * 255 + 1) / 3;
    }
    inline int G(Color c) const {
        return (((int)(c >> 2) & 3) * 255 + 1) / 3;
    }
    inline int B(Color c) const {
        return (((int)(c >> 4) & 3) * 255 + 1) / 3;
    }
    inline int A(Color c) const {
        return (((int)(c >> 6) & 3) * 255 + 1) / 3;
    }

    inline Color RGBA(int r, int g, int b, int a = 255) const {
        return (Color)(((r >> 6) & 0b11) | ((g >> 4) & 0b1100) | ((b >> 2) & 0b110000) | (a & 0b11000000));
    }
    inline Color RGB(int r, int g, int b) const {
        return RGBA(r, g, b);
    }
    inline Color RGB(unsigned long rgb) const {
        return RGBA((int)(rgb & 255), (int)((rgb >> 8) & 255), (int)((rgb >> 16) & 255));
    }
    inline Color RGBA(unsigned long rgba) const {
        return RGBA((int)(rgba & 255), (int)((rgba >> 8) & 255), (int)((rgba >> 16) & 255), (int)(rgba >> 24));
    }

    // Fast inline pixel primitives
    inline void dotFast(int x, int y, Color color) {
        frameBuffer[y][x ^ 2] = (color & RGBAXMask) | SBits;
    }

    inline void dot(int x, int y, Color color) {
        if ((unsigned int)x < (unsigned int)xres && (unsigned int)y < (unsigned int)yres)
            frameBuffer[y][x ^ 2] = (color & RGBAXMask) | SBits;
    }

    inline void dotAdd(int x, int y, Color color) {
        if ((unsigned int)x < (unsigned int)xres && (unsigned int)y < (unsigned int)yres) {
            int c0 = frameBuffer[y][x ^ 2];
            int c1 = color;
            int r = (c0 & 0b11) + (c1 & 0b11);
            if (r > 0b11) r = 0b11;
            int g = (c0 & 0b1100) + (c1 & 0b1100);
            if (g > 0b1100) g = 0b1100;
            int b = (c0 & 0b110000) + (c1 & 0b110000);
            if (b > 0b110000) b = 0b110000;
            frameBuffer[y][x ^ 2] = (Color)(r | (g & 0b1100) | (b & 0b110000) | SBits);
        }
    }

    inline void dotMix(int x, int y, Color color) {
        if ((unsigned int)x < (unsigned int)xres && (unsigned int)y < (unsigned int)yres && (color >> 6) != 0) {
            unsigned int ai = (3 - ((int)color >> 6)) * (65536 / 3);
            unsigned int a = 65536 - ai;
            unsigned int co = frameBuffer[y][x ^ 2];
            unsigned int ro = (co & 0b11) * ai;
            unsigned int go = (co & 0b1100) * ai;
            unsigned int bo = (co & 0b110000) * ai;
            unsigned int r = (color & 0b11) * a + ro;
            unsigned int g = ((color & 0b1100) * a + go) & 0b11000000000000000000;
            unsigned int b = ((color & 0b110000) * a + bo) & 0b1100000000000000000000;
            frameBuffer[y][x ^ 2] = (Color)(((r | g | b) >> 16) | SBits);
        }
    }

    inline Color get(int x, int y) const {
        if ((unsigned int)x < (unsigned int)xres && (unsigned int)y < (unsigned int)yres)
            return frameBuffer[y][x ^ 2] & RGBAXMask;
        return 0;
    }

    // Accelerated 2D primitives using 32-bit aligned writes
    inline void clear(Color color = 0) {
        if (!frameBuffer || xres <= 0 || yres <= 0) return;
        uint8_t c = (color & RGBAXMask) | SBits;
        uint32_t c32 = (uint32_t)c * 0x01010101UL;
        int words = xres >> 2;
        int rem = xres & 3;

        for (int y = 0; y < yres; y++) {
            uint32_t *p32 = (uint32_t *)frameBuffer[y];
            for (int i = 0; i < words; i++) {
                p32[i] = c32;
            }
            for (int x = words << 2; x < xres; x++) {
                frameBuffer[y][x ^ 2] = c;
            }
        }
    }

    inline void xLine(int x0, int x1, int y, Color color) {
        if ((unsigned int)y >= (unsigned int)yres)
            return;
        if (x0 > x1) {
            int tmp = x0; x0 = x1; x1 = tmp;
        }
        if (x0 < 0) x0 = 0;
        if (x1 > xres) x1 = xres;
        if (x0 >= x1) return;

        uint8_t c = (color & RGBAXMask) | SBits;
        uint32_t c32 = (uint32_t)c * 0x01010101UL;
        uint8_t *fb = frameBuffer[y];

        int x = x0;
        while (x < x1 && (x & 3) != 0) {
            fb[x ^ 2] = c;
            x++;
        }
        uint32_t *p32 = (uint32_t *)(fb + x);
        int words = (x1 - x) >> 2;
        for (int i = 0; i < words; i++) {
            p32[i] = c32;
        }
        x += (words << 2);
        while (x < x1) {
            fb[x ^ 2] = c;
            x++;
        }
    }

    inline void fillRect(int x, int y, int w, int h, Color color) {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > xres) w = xres - x;
        if (y + h > yres) h = yres - y;
        if (w <= 0 || h <= 0) return;

        int x1 = x + w;
        uint8_t c = (color & RGBAXMask) | SBits;
        uint32_t c32 = (uint32_t)c * 0x01010101UL;

        for (int lineY = y; lineY < y + h; lineY++) {
            uint8_t *fb = frameBuffer[lineY];
            int px = x;
            while (px < x1 && (px & 3) != 0) {
                fb[px ^ 2] = c;
                px++;
            }
            uint32_t *p32 = (uint32_t *)(fb + px);
            int words = (x1 - px) >> 2;
            for (int i = 0; i < words; i++) {
                p32[i] = c32;
            }
            px += (words << 2);
            while (px < x1) {
                fb[px ^ 2] = c;
                px++;
            }
        }
    }

    inline void line(int x1, int y1, int x2, int y2, Color color) {
        int x, y, xe, ye;
        int dx = x2 - x1;
        int dy = y2 - y1;
        int dx1 = labs(dx);
        int dy1 = labs(dy);
        int px = 2 * dy1 - dx1;
        int py = 2 * dx1 - dy1;
        if (dy1 <= dx1) {
            if (dx >= 0) { x = x1; y = y1; xe = x2; }
            else { x = x2; y = y2; xe = x1; }
            dot(x, y, color);
            for (int i = 0; x < xe; i++) {
                x = x + 1;
                if (px < 0) {
                    px = px + 2 * dy1;
                } else {
                    if ((dx < 0 && dy < 0) || (dx > 0 && dy > 0)) y = y + 1;
                    else y = y - 1;
                    px = px + 2 * (dy1 - dx1);
                }
                dot(x, y, color);
            }
        } else {
            if (dy >= 0) { x = x1; y = y1; ye = y2; }
            else { x = x2; y = y2; ye = y1; }
            dot(x, y, color);
            for (int i = 0; y < ye; i++) {
                y = y + 1;
                if (py <= 0) {
                    py = py + 2 * dx1;
                } else {
                    if ((dx < 0 && dy < 0) || (dx > 0 && dy > 0)) x = x + 1;
                    else x = x - 1;
                    py = py + 2 * (dx1 - dy1);
                }
                dot(x, y, color);
            }
        }
    }

    inline void rect(int x, int y, int w, int h, Color color) {
        fillRect(x, y, w, 1, color);
        fillRect(x, y, 1, h, color);
        fillRect(x, y + h - 1, w, 1, color);
        fillRect(x + w - 1, y, 1, h, color);
    }

    inline void circle(int x, int y, int r, Color color) {
        int oxr = r;
        for (int i = 0; i < r + 1; i++) {
            int xr = (int)sqrt(r * r - i * i);
            xLine(x - oxr, x - xr + 1, y + i, color);
            xLine(x + xr, x + oxr + 1, y + i, color);
            if (i) {
                xLine(x - oxr, x - xr + 1, y - i, color);
                xLine(x + xr, x + oxr + 1, y - i, color);
            }
            oxr = xr;
        }
    }

    inline void fillCircle(int x, int y, int r, Color color) {
        for (int i = 0; i < r + 1; i++) {
            int xr = (int)sqrt(r * r - i * i);
            xLine(x - xr, x + xr + 1, y + i, color);
            if (i) xLine(x - xr, x + xr + 1, y - i, color);
        }
    }

    // Framebuffer allocation & lifecycle
    virtual Color **allocateFrameBuffer() = 0;

    virtual bool allocateFrameBuffers() {
        if (yres <= 0 || xres <= 0) return false;
        frameBuffer = allocateFrameBuffer();
        return true;
    }

    virtual void setResolution(int xres, int yres, int scanlines = 0) {
        this->xres = xres;
        this->yres = yres;
        this->scanlines = scanlines;
        allocateFrameBuffers();
    }

    // Typography and text rendering
    inline void setTextColor(long front, long back = 0) {
        frontColor = front;
        backColor = back;
    }

    inline void setFont(Font &f) {
        this->font = &f;
    }

    inline void setCursor(int x, int y) {
        cursorX = cursorBaseX = x;
        cursorY = y;
    }

    inline void drawChar(int x, int y, int ch) {
        if (!font) return;
        const unsigned char *pix = &font->pixels[font->charHeight * ch];
        int fh = font->charHeight;
        int fw = font->charWidth;
        uint8_t fc = (frontColor & RGBAXMask) | SBits;
        uint8_t bc = (backColor & RGBAXMask) | SBits;

        if (fw == 6) {
            for (int py = 0; py < fh; py++) {
                int lineY = y + py;
                if ((unsigned int)lineY >= (unsigned int)yres) continue;
                uint8_t *lineBuf = frameBuffer[lineY];
                unsigned char dotRow = pix[py];
                if (x >= 0 && x + 6 <= xres) {
                    lineBuf[(x + 0) ^ 2] = (dotRow & 0x80) ? fc : bc;
                    lineBuf[(x + 1) ^ 2] = (dotRow & 0x40) ? fc : bc;
                    lineBuf[(x + 2) ^ 2] = (dotRow & 0x20) ? fc : bc;
                    lineBuf[(x + 3) ^ 2] = (dotRow & 0x10) ? fc : bc;
                    lineBuf[(x + 4) ^ 2] = (dotRow & 0x08) ? fc : bc;
                    lineBuf[(x + 5) ^ 2] = (dotRow & 0x04) ? fc : bc;
                } else {
                    for (int px = 0; px < 6; px++) {
                        int pxX = x + px;
                        if ((unsigned int)pxX < (unsigned int)xres)
                            lineBuf[pxX ^ 2] = (dotRow & (0x80 >> px)) ? fc : bc;
                    }
                }
            }
        } else if (fw == 8) {
            for (int py = 0; py < fh; py++) {
                int lineY = y + py;
                if ((unsigned int)lineY >= (unsigned int)yres) continue;
                uint8_t *lineBuf = frameBuffer[lineY];
                unsigned char dotRow = pix[py];
                if (x >= 0 && x + 8 <= xres) {
                    lineBuf[(x + 0) ^ 2] = (dotRow & 0x80) ? fc : bc;
                    lineBuf[(x + 1) ^ 2] = (dotRow & 0x40) ? fc : bc;
                    lineBuf[(x + 2) ^ 2] = (dotRow & 0x20) ? fc : bc;
                    lineBuf[(x + 3) ^ 2] = (dotRow & 0x10) ? fc : bc;
                    lineBuf[(x + 4) ^ 2] = (dotRow & 0x08) ? fc : bc;
                    lineBuf[(x + 5) ^ 2] = (dotRow & 0x04) ? fc : bc;
                    lineBuf[(x + 6) ^ 2] = (dotRow & 0x02) ? fc : bc;
                    lineBuf[(x + 7) ^ 2] = (dotRow & 0x01) ? fc : bc;
                } else {
                    for (int px = 0; px < 8; px++) {
                        int pxX = x + px;
                        if ((unsigned int)pxX < (unsigned int)xres)
                            lineBuf[pxX ^ 2] = (dotRow & (0x80 >> px)) ? fc : bc;
                    }
                }
            }
        } else {
            for (int py = 0; py < fh; py++) {
                int lineY = y + py;
                if ((unsigned int)lineY >= (unsigned int)yres) continue;
                uint8_t *lineBuf = frameBuffer[lineY];
                unsigned char dotRow = pix[py];
                for (int px = 0; px < fw; px++) {
                    int pxX = x + px;
                    if ((unsigned int)pxX < (unsigned int)xres)
                        lineBuf[pxX ^ 2] = (dotRow & (0x80 >> px)) ? fc : bc;
                }
            }
        }
    }

    inline void drawChar_transparent(int x, int y, int ch) {
        if (!font) return;
        const unsigned char *pix = &font->pixels[font->charHeight * ch];
        int fh = font->charHeight;
        int fw = font->charWidth;
        uint8_t fc = (frontColor & RGBAXMask) | SBits;

        for (int py = 0; py < fh; py++) {
            int lineY = y + py;
            if ((unsigned int)lineY >= (unsigned int)yres) continue;
            uint8_t *lineBuf = frameBuffer[lineY];
            unsigned char dotRow = pix[py];
            for (int px = 0; px < fw; px++) {
                if (dotRow & (0x80 >> px)) {
                    int pxX = x + px;
                    if ((unsigned int)pxX < (unsigned int)xres)
                        lineBuf[pxX ^ 2] = fc;
                }
            }
        }
    }

    inline void drawChar_offset(int x, int y, int ch, int offset) {
        if (!font) return;
        const unsigned char *pix = &font->pixels[font->charHeight * ch];
        int fh = font->charHeight;
        int fw = font->charWidth;
        uint8_t fc = (frontColor & RGBAXMask) | SBits;
        uint8_t bc = (backColor & RGBAXMask) | SBits;

        int pyStart = 0;
        int pyEnd = fh;
        if (offset >= 0) {
            pyStart = offset ? offset - 1 : 0;
        } else {
            pyEnd = (offset - 1) * -1;
            if (pyEnd > fh) pyEnd = fh;
        }
        pix += pyStart;

        for (int py = pyStart; py < pyEnd; py++) {
            int lineY = y + py;
            if ((unsigned int)lineY >= (unsigned int)yres) {
                pix++;
                continue;
            }
            uint8_t *lineBuf = frameBuffer[lineY];
            unsigned char dotRow = *(pix++);
            for (int px = 0; px < fw; px++) {
                int pxX = x + px;
                if ((unsigned int)pxX < (unsigned int)xres)
                    lineBuf[pxX ^ 2] = (dotRow & (0x80 >> px)) ? fc : bc;
            }
        }
    }

    // Text printing
    inline void print(const char ch) {
        if (!font) return;
        drawChar(cursorX, cursorY, ch);
        cursorX += font->charWidth;
        if (cursorX + font->charWidth > xres) {
            cursorX = cursorBaseX;
            cursorY += font->charHeight;
        }
    }

    inline void println(const char ch) {
        print(ch);
        print('\n');
    }

    inline void print(const char *str) {
        if (!font || !str) return;
        while (*str) {
            if (*str == '\n') {
                cursorX = cursorBaseX;
                cursorY += font->charHeight;
            } else {
                print(*str);
            }
            str++;
        }
    }

    inline void println(const char *str) {
        print(str);
        print('\n');
    }

    inline void println() {
        print('\n');
    }

    inline void print(long number, int base = 10, int minCharacters = 1) {
        if (minCharacters < 1) minCharacters = 1;
        bool sign = number < 0;
        if (sign) number = -number;
        const char baseChars[] = "0123456789ABCDEF";
        char temp[33];
        temp[32] = 0;
        int i = 31;
        do {
            temp[i--] = baseChars[number % base];
            number /= base;
        } while (number > 0);
        if (sign) temp[i--] = '-';
        for (; i > 31 - minCharacters; i--) temp[i] = ' ';
        print(&temp[i + 1]);
    }

    inline void print(unsigned long number, int base = 10, int minCharacters = 1) {
        if (minCharacters < 1) minCharacters = 1;
        const char baseChars[] = "0123456789ABCDEF";
        char temp[33];
        temp[32] = 0;
        int i = 31;
        do {
            temp[i--] = baseChars[number % base];
            number /= base;
        } while (number > 0);
        for (; i > 31 - minCharacters; i--) temp[i] = ' ';
        print(&temp[i + 1]);
    }

    inline void println(long number, int base = 10, int minCharacters = 1) {
        print(number, base, minCharacters);
        print('\n');
    }
    inline void println(unsigned long number, int base = 10, int minCharacters = 1) {
        print(number, base, minCharacters);
        print('\n');
    }
    inline void print(int number, int base = 10, int minCharacters = 1) {
        print((long)number, base, minCharacters);
    }
    inline void println(int number, int base = 10, int minCharacters = 1) {
        println((long)number, base, minCharacters);
    }
    inline void print(unsigned int number, int base = 10, int minCharacters = 1) {
        print((unsigned long)number, base, minCharacters);
    }
    inline void println(unsigned int number, int base = 10, int minCharacters = 1) {
        println((unsigned long)number, base, minCharacters);
    }
    inline void print(short number, int base = 10, int minCharacters = 1) {
        print((long)number, base, minCharacters);
    }
    inline void println(short number, int base = 10, int minCharacters = 1) {
        println((long)number, base, minCharacters);
    }
    inline void print(unsigned short number, int base = 10, int minCharacters = 1) {
        print((long)number, base, minCharacters);
    }
    inline void println(unsigned short number, int base = 10, int minCharacters = 1) {
        println((long)number, base, minCharacters);
    }
    inline void print(unsigned char number, int base = 10, int minCharacters = 1) {
        print((long)number, base, minCharacters);
    }
    inline void println(unsigned char number, int base = 10, int minCharacters = 1) {
        println((long)number, base, minCharacters);
    }
};
