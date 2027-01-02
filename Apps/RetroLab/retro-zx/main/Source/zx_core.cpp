// SPDX-License-Identifier: GPL-3.0-only
/* Retro Lab adapter for the ESPectrum 48K CPU and machine timing. */
#include "zx_core.h"

#include "CPU.h"
#include "ESPConfig.h"
#include "ESPectrum.h"
#include "MemESP.h"
#include "Ports.h"
#include "Video.h"
#include "Z80_JLS/z80.h"
#include "open_se_rom.h"
#include <retrolab/hal.h>
#include <tactility/memory.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

uint32_t CPU::tstates = 0;
uint32_t CPU::stFrame = 69856;
uint32_t CPU::statesInFrame = 69888;
uint64_t CPU::global_tstates = 0;
uint8_t CPU::IntStart = 0;
uint8_t CPU::IntEnd = 32;
uint8_t CPU::latetiming = 0;
bool Z80Ops::is48 = true;
bool Z80Ops::is128 = false;
bool Z80Ops::isPentagon = false;
bool Z80Ops::is2a3 = false;
uint8_t (*Z80Ops::fetchOpcode)() = nullptr;
uint8_t (*Z80Ops::peek8)(uint16_t) = nullptr;
void (*Z80Ops::poke8)(uint16_t, uint8_t) = nullptr;
uint16_t (*Z80Ops::peek16)(uint16_t) = nullptr;
void (*Z80Ops::poke16)(uint16_t, RegisterPair) = nullptr;
void (*Z80Ops::addressOnBus)(uint16_t, int32_t) = nullptr;
bool Z80Ops::isActiveINT() { return CPU::tstates < CPU::IntEnd; }

bool ESPectrum::trdos = false;
int Config::DiskCtrl = 0;
uint8_t* MemESP::rom[5] {};
uint8_t* MemESP::ram[8] {};
uint8_t* MemESP::ramCurrent[4] {};
bool MemESP::ramContended[4] {};
uint8_t MemESP::romInUse = 0;
uint8_t MemESP::romLatch = 0;
uint8_t MemESP::bankLatch = 0;
uint8_t MemESP::pagingmode2A3 = 0xFF;
uint8_t MemESP::lastContendedMemReadWrite = 0xFF;
uint8_t MemESP::readbyte(uint16_t address) { return ramCurrent[address >> 14][address & 0x3FFF]; }
uint16_t MemESP::readword(uint16_t address) {
    return static_cast<uint16_t>(readbyte(address) | (static_cast<uint16_t>(readbyte(address + 1)) << 8));
}
void MemESP::writebyte(uint16_t address, uint8_t value) {
    if ((address >> 14) != 0) ramCurrent[address >> 14][address & 0x3FFF] = value;
}
void MemESP::writeword(uint16_t address, uint16_t value) {
    writebyte(address, static_cast<uint8_t>(value));
    writebyte(address + 1, static_cast<uint8_t>(value >> 8));
}

uint8_t Ports::port254 = 0;
uint8_t VIDEO::borderColor = 0;
void (*VIDEO::Draw)(unsigned int, bool) = nullptr;
void (*VIDEO::Draw_Opcode)(bool) = nullptr;

namespace {
constexpr uint32_t kFrameTStates = 69888;
constexpr uint32_t kCpuHz = 3500000;
constexpr uint32_t kAudioHz = 31250;
constexpr uint32_t kAudioCapacity = 640;
constexpr uint8_t kWaitStates[8] = { 6, 5, 4, 3, 2, 1, 0, 0 };

constexpr uint16_t spectrumRgb565(uint8_t color) {
    const uint16_t level = (color & 8) ? 255 : 205;
    return static_cast<uint16_t>(((color & 1 ? level >> 3 : 0) << 11) |
                                 ((color & 2 ? level >> 2 : 0) << 5) |
                                 (color & 4 ? level >> 3 : 0));
}
constexpr std::array<uint16_t, 16> makeSpectrumPalette() {
    std::array<uint16_t, 16> palette {};
    for (uint8_t color = 0; color < palette.size(); color++) palette[color] = spectrumRgb565(color);
    return palette;
}
constexpr auto kSpectrumPalette = makeSpectrumPalette();

constexpr size_t kPageSize = 0x4000;
struct MachineMemory {
    alignas(16) uint8_t rom[kPageSize];
    alignas(16) uint8_t ram5[kPageSize];
    alignas(16) uint8_t ram2[kPageSize];
    alignas(16) uint8_t ram0[kPageSize];
    int16_t audio[kAudioCapacity];
};
MachineMemory* gMachineMemory = nullptr;
uint8_t* gRom = nullptr;
uint8_t* gRam5 = nullptr;
uint8_t* gRam2 = nullptr;
uint8_t* gRam0 = nullptr;
uint8_t gRows[8] {};
uint8_t gKempston = 0;
uint8_t gBeeper = 0;
uint32_t gAudioPhase = 0;
int32_t gAudioDc = 0;
int16_t* gAudio = nullptr;
size_t gAudioFrames = 0;
bool gInitialized = false;
bool gUsingBuiltinRom = false;
bool gShiftEnterLatched = false;
uint8_t gShiftEnterFrames = 0;
struct TapeBlock { size_t offset; size_t size; };
uint8_t* gTapeData = nullptr;
size_t gTapeSize = 0;
size_t gTapeOffset = 0;
bool gTapeIsTzx = false;
uint32_t gTapeBootDelay = 0;
bool gTapeEnabled = false;
size_t gTapeAutoTypeIndex = 0;
uint8_t gTapeAutoTypeFrame = 0;
bool gTapeAutoTypeDone = false;
constexpr uint8_t kTapeKeyHoldFrames = 5;
constexpr uint8_t kTapeKeyGapFrames = 3;
constexpr uint8_t kTapeBootFrames = 100;
constexpr uint32_t kSinclairLoadKeys[] = { 'j', '"', '"', '\n' };
constexpr uint32_t kOpenSeLoadKeys[] = { 'l', 'o', 'a', 'd', ' ', '"', '"', '\n' };

struct KeyCell { uint8_t row; uint8_t bit; char key; };
constexpr KeyCell kKeys[] = {
    {0, 1, 'z'}, {0, 2, 'x'}, {0, 3, 'c'}, {0, 4, 'v'},
    {1, 0, 'a'}, {1, 1, 's'}, {1, 2, 'd'}, {1, 3, 'f'}, {1, 4, 'g'},
    {2, 0, 'q'}, {2, 1, 'w'}, {2, 2, 'e'}, {2, 3, 'r'}, {2, 4, 't'},
    {3, 0, '1'}, {3, 1, '2'}, {3, 2, '3'}, {3, 3, '4'}, {3, 4, '5'},
    {4, 0, '0'}, {4, 1, '9'}, {4, 2, '8'}, {4, 3, '7'}, {4, 4, '6'},
    {5, 0, 'p'}, {5, 1, 'o'}, {5, 2, 'i'}, {5, 3, 'u'}, {5, 4, 'y'},
    {6, 0, '\n'}, {6, 1, 'l'}, {6, 2, 'k'}, {6, 3, 'j'}, {6, 4, 'h'},
    {7, 0, ' '}, {7, 2, 'm'}, {7, 3, 'n'}, {7, 4, 'b'},
};
struct SymbolCell { char symbol; char key; };
constexpr SymbolCell kSymbols[] = {
    {'!', '1'}, {'@', '2'}, {'#', '3'}, {'$', '4'}, {'%', '5'}, {'&', '6'}, {'\'', '7'},
    {'(', '8'}, {')', '9'}, {'_', '0'}, {'<', 'r'}, {'>', 't'}, {'[', 'y'}, {']', 'u'},
    {';', 'o'}, {'"', 'p'}, {'~', 'a'}, {'|', 's'}, {'\\', 'd'}, {'{', 'f'}, {'}', 'g'},
    {'^', 'h'}, {'-', 'j'}, {'+', 'k'}, {'=', 'l'}, {':', 'z'}, {'?', 'c'}, {'/', 'v'},
    {'*', 'b'}, {',', 'n'}, {'.', 'm'},
};

void setSpectrumKey(uint32_t code, uint8_t modifiers, uint8_t hidKeycode);

uint16_t readLe16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

std::string fileExtension(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string extension = path.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

bool validateTapeBlock(const uint8_t* data, size_t size) {
    if (size < 3 || size > 0x10000) return false;
    uint8_t checksum = 0;
    for (size_t i = 0; i < size; i++) checksum ^= data[i];
    return checksum == 0;
}

bool loadTapeData(const std::string& path, bool tzx) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    std::rewind(file);
    if (length <= 0 || length > 256 * 1024) { std::fclose(file); return false; }
    const MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 16 };
    auto* data = static_cast<uint8_t*>(memory_alloc_with_policy(static_cast<size_t>(length), &policy));
    if (data == nullptr) { std::fclose(file); return false; }
    const bool readOk = std::fread(data, 1, static_cast<size_t>(length), file) == static_cast<size_t>(length);
    std::fclose(file);
    if (!readOk) { memory_free(data); return false; }
    const size_t dataSize = static_cast<size_t>(length);
    size_t offset = 0;
    size_t blockCount = 0;
    if (tzx) {
        constexpr uint8_t signature[8] = { 'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1A };
        if (dataSize < 10 || std::memcmp(data, signature, sizeof(signature)) != 0 || data[8] != 1) {
            memory_free(data);
            return false;
        }
        offset = 10;
        while (offset < dataSize) {
            const uint8_t id = data[offset++];
            if (id == 0x10) {
                if (offset + 4 > dataSize) { memory_free(data); return false; }
                const size_t blockSize = readLe16(data + offset + 2);
                offset += 4;
                if (blockSize > dataSize - offset || !validateTapeBlock(data + offset, blockSize)) {
                    memory_free(data);
                    return false;
                }
                offset += blockSize;
                blockCount++;
            } else if (id == 0x20) {
                if (offset + 2 > dataSize) { memory_free(data); return false; }
                offset += 2;
            } else {
                memory_free(data);
                return false;
            }
        }
    } else {
        while (offset + 2 <= dataSize) {
            const size_t blockSize = readLe16(data + offset);
            offset += 2;
            if (blockSize > dataSize - offset || !validateTapeBlock(data + offset, blockSize)) {
                memory_free(data);
                return false;
            }
            offset += blockSize;
            blockCount++;
        }
        if (offset != dataSize) { memory_free(data); return false; }
    }
    if (blockCount == 0) { memory_free(data); return false; }
    gTapeData = data;
    gTapeSize = dataSize;
    gTapeOffset = tzx ? 10 : 0;
    gTapeIsTzx = tzx;
    return true;
}

bool loadTapeFile(const char* path) {
    if (path == nullptr) return false;
    const std::string filePath(path);
    const std::string ext = fileExtension(filePath);
    return ext == ".tap" ? loadTapeData(filePath, false) : ext == ".tzx" ? loadTapeData(filePath, true) : false;
}

TapeBlock nextTapeBlock() {
    if (gTapeData == nullptr) return { 0, 0 };
    while (gTapeOffset < gTapeSize) {
        if (gTapeIsTzx) {
            const uint8_t id = gTapeData[gTapeOffset++];
            if (id == 0x20) {
                gTapeOffset += 2;
                continue;
            }
            const size_t blockSize = readLe16(gTapeData + gTapeOffset + 2);
            gTapeOffset += 4;
            const TapeBlock block { gTapeOffset, blockSize };
            gTapeOffset += blockSize;
            return block;
        }
        const size_t blockSize = readLe16(gTapeData + gTapeOffset);
        gTapeOffset += 2;
        const TapeBlock block { gTapeOffset, blockSize };
        gTapeOffset += blockSize;
        return block;
    }
    return { 0, 0 };
}

bool serviceTapeTrap() {
    if (!gTapeEnabled || Z80::getRegPC() != 0x0556) return false;
    const uint16_t sp = Z80::getRegSP();
    const uint16_t returnPc = MemESP::readword(sp);
    bool loaded = false;
    uint16_t advanced = 0;
    if (gTapeData != nullptr) {
        const TapeBlock block = nextTapeBlock();
        const uint8_t* blockData = gTapeData + block.offset;
        const uint8_t expectedFlag = static_cast<uint8_t>(Z80::getRegAF() >> 8);
        const size_t expectedSize = Z80::getRegDE();
        const bool blockMatched = block.size >= 3 && blockData[0] == expectedFlag && block.size == expectedSize + 2;
        if (blockMatched) {
            const bool load = Z80::isCarryFlag();
            const uint16_t address = Z80::getRegIX();
            loaded = true;
            for (size_t i = 0; i < expectedSize; i++) {
                const uint16_t target = static_cast<uint16_t>(address + i);
                const uint8_t value = blockData[i + 1];
                if (load) {
                    if (target >= 0x4000) MemESP::ramCurrent[target >> 14][target & 0x3FFF] = value;
                } else if (target < 0x4000 || MemESP::ramCurrent[target >> 14][target & 0x3FFF] != value) {
                    loaded = false;
                    break;
                }
            }
            if (loaded) advanced = static_cast<uint16_t>(expectedSize);
        }
    }
    Z80::setRegSP(static_cast<uint16_t>(sp + 2));
    Z80::setRegPC(returnPc);
    Z80::setRegDE(loaded ? 0 : Z80::getRegDE());
    if (loaded) Z80::setRegIX(static_cast<uint16_t>(Z80::getRegIX() + advanced));
    Z80::setRegAF(static_cast<uint16_t>((loaded ? 1u : 0u) << 8));
    Z80::setFlags(loaded ? 0x01 : 0x00); // LD-BYTES returns carry set only on success.
    return true;
}

void executeStep() {
    if (!serviceTapeTrap()) Z80::execute();
}

bool loadRom(const std::string& path) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        std::memcpy(gRom, kOpenSeBasicRom, kPageSize);
        gUsingBuiltinRom = true;
        return true;
    }
    const bool ok = std::fread(gRom, 1, kPageSize, file) == kPageSize && std::fgetc(file) == EOF;
    std::fclose(file);
    gUsingBuiltinRom = false;
    return ok;
}

std::string biosPathFor(const char* sessionPath) {
    std::string path(sessionPath);
    const std::string ext = fileExtension(path);
    const size_t slash = path.find_last_of("/\\");
    const bool snapshot = ext == ".z80" || ext == ".sna" || ext == ".tap" || ext == ".tzx";
    if (snapshot) return slash == std::string::npos ? "48.rom" : path.substr(0, slash + 1) + "48.rom";
    return path + (path.back() == '/' || path.back() == '\\' ? "48.rom" : "/48.rom");
}

void appendAudio(uint32_t tstates) {
    gAudioPhase += tstates * kAudioHz;
    while (gAudioPhase >= kCpuHz && gAudioFrames < kAudioCapacity) {
        gAudioPhase -= kCpuHz;
        const int32_t raw = gBeeper ? 9000 : -9000;
        gAudioDc += (raw - gAudioDc) / 128;
        const int32_t sample = raw - gAudioDc;
        gAudio[gAudioFrames++] = static_cast<int16_t>(sample);
    }
}

void drawStates(unsigned int requested, bool contended) {
    uint32_t remaining = requested;
    uint32_t elapsed = 0;
    while (remaining > 0) {
        const uint32_t t = CPU::tstates % kFrameTStates;
        if (!contended || t < 14335) {
            const uint32_t untilPaper = t < 14335 ? 14335 - t : kFrameTStates - t + 14335;
            const uint32_t run = std::min(remaining, untilPaper);
            CPU::tstates += run;
            remaining -= run;
            elapsed += run;
            continue;
        }

        const uint32_t rel = t - 14335;
        const uint32_t y = rel / 224;
        const uint32_t x = rel % 224;
        if (y >= 192) {
            const uint32_t run = std::min(remaining, kFrameTStates - t);
            CPU::tstates += run;
            remaining -= run;
            elapsed += run;
            continue;
        }
        if (x >= 128) {
            const uint32_t run = std::min(remaining, 224 - x);
            CPU::tstates += run;
            remaining -= run;
            elapsed += run;
            continue;
        }

        const uint32_t wait = kWaitStates[x & 7];
        CPU::tstates += wait + 1;
        remaining--;
        elapsed += wait + 1;
    }
    // The beeper level cannot change during one Draw call, so audio can be advanced in one batch.
    appendAudio(elapsed);
}

void drawOpcode(bool contended) { drawStates(4, contended); }

uint8_t fetchOpcode() {
    const uint16_t pc = Z80::getRegPC();
    drawOpcode(MemESP::ramContended[pc >> 14]);
    return MemESP::ramCurrent[pc >> 14][pc & 0x3FFF];
}

void setMatrixKey(uint8_t row, uint8_t bit) {
    gRows[row] &= static_cast<uint8_t>(~(1u << bit));
}

uint32_t baseKeyFromHid(uint8_t hidKeycode) {
    if (hidKeycode >= 0x04 && hidKeycode <= 0x1D) return 'a' + hidKeycode - 0x04;
    if (hidKeycode >= 0x1E && hidKeycode <= 0x26) return '1' + hidKeycode - 0x1E;
    switch (hidKeycode) {
        case 0x27: return '0';
        case 0x28: return '\n';
        case 0x2A: return 8;
        case 0x2B: return '\t';
        case 0x2C: return ' ';
        case 0x2D: return '-';
        case 0x2E: return '=';
        case 0x2F: return '[';
        case 0x30: return ']';
        case 0x31: return '\\';
        case 0x32: return '#';
        case 0x33: return ';';
        case 0x34: return '\'';
        case 0x35: return '`';
        case 0x36: return ',';
        case 0x37: return '.';
        case 0x38: return '/';
        default: return 0;
    }
}

void setSpectrumKey(uint32_t code, uint8_t modifiers, uint8_t hidKeycode) {
    // Use the physical key code when a USB keyboard supplies a symbol-layer character.
    const uint32_t baseKey = baseKeyFromHid(hidKeycode);
    if ((modifiers & RG_HAL_KEYBOARD_MOD_ALT) != 0 && baseKey != 0) code = baseKey;
    bool capsShift = hidKeycode == 0xE1 || hidKeycode == 0xE5;
    bool symbolShift = hidKeycode == 0xE2 || hidKeycode == 0xE6 || (modifiers & RG_HAL_KEYBOARD_MOD_ALT) != 0;
    if (hidKeycode == 0 && (modifiers & RG_HAL_KEYBOARD_MOD_SHIFT) != 0 &&
        (modifiers & (RG_HAL_KEYBOARD_MOD_ALT | RG_HAL_KEYBOARD_MOD_CTRL)) == 0 &&
        code >= '0' && code <= '9') {
        capsShift = true;
    }
    if (code >= 'A' && code <= 'Z') {
        capsShift = true;
        code = code - 'A' + 'a';
    } else if (code >= 'a' && code <= 'z' && (modifiers & RG_HAL_KEYBOARD_MOD_SHIFT) != 0) {
        capsShift = true;
    }

    switch (code) {
        case 8: // Backspace -> CAPS SHIFT + 0 (DELETE)
        case 127:
            capsShift = true;
            code = '0';
            break;
        case 0x2190: // left arrow -> CAPS SHIFT + 5
            capsShift = true;
            code = '5';
            break;
        case 0x2191: // up arrow -> CAPS SHIFT + 7
            capsShift = true;
            code = '7';
            break;
        case 0x2192: // right arrow -> CAPS SHIFT + 8
            capsShift = true;
            code = '8';
            break;
        case 0x2193: // down arrow -> CAPS SHIFT + 6
            capsShift = true;
            code = '6';
            break;
        case '\r':
        case '\n':
            setMatrixKey(6, 0);
            break;
        default:
            break;
    }

    if (hidKeycode == 0xE1 || hidKeycode == 0xE5) {
        setMatrixKey(0, 0);
        return;
    }
    if (hidKeycode == 0xE2 || hidKeycode == 0xE6) {
        setMatrixKey(7, 1);
        return;
    }
    if (code == ' ' || code == '\r' || code == '\n') {
        if (code == ' ') setMatrixKey(7, 0);
        return;
    }

    for (const auto& symbol : kSymbols) {
        if (code == static_cast<uint32_t>(symbol.symbol)) {
            code = static_cast<uint32_t>(symbol.key);
            symbolShift = true;
            break;
        }
    }

    for (const auto& key : kKeys) {
        if (code == static_cast<uint32_t>(key.key)) {
            if (capsShift) setMatrixKey(0, 0);
            if (symbolShift) setMatrixKey(7, 1);
            setMatrixKey(key.row, key.bit);
            return;
        }
    }
    if (symbolShift) setMatrixKey(7, 1);
}

uint8_t peek8(uint16_t address) {
    const uint8_t page = address >> 14;
    drawStates(3, MemESP::ramContended[page]);
    return MemESP::ramCurrent[page][address & 0x3FFF];
}

void poke8(uint16_t address, uint8_t value) {
    const uint8_t page = address >> 14;
    drawStates(3, MemESP::ramContended[page]);
    if (page != 0) MemESP::ramCurrent[page][address & 0x3FFF] = value;
}

uint16_t peek16(uint16_t address) {
    return static_cast<uint16_t>(peek8(address) | (static_cast<uint16_t>(peek8(address + 1)) << 8));
}

void poke16(uint16_t address, RegisterPair word) {
    poke8(address, word.byte8.lo);
    poke8(address + 1, word.byte8.hi);
}

void addressOnBus(uint16_t address, int32_t states) {
    const bool contended = MemESP::ramContended[address >> 14];
    if (states > 0) drawStates(static_cast<uint32_t>(states), contended);
}

void render(uint16_t* framebuffer) {
    if (framebuffer == nullptr) return;
    const uint8_t* ram = MemESP::ram[5];
    const bool blinkPhase = ((CPU::global_tstates / (kFrameTStates * 16)) & 1) != 0;
    for (int y = 0; y < 192; y++) {
        const uint16_t bitmap = static_cast<uint16_t>(((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2));
        const uint16_t attrs = static_cast<uint16_t>(0x1800 + ((y >> 3) << 5));
        for (int cell = 0; cell < 32; cell++) {
            const uint8_t bits = ram[bitmap + cell];
            const uint8_t attr = ram[attrs + cell];
            uint8_t ink = static_cast<uint8_t>((attr & 7) | ((attr >> 3) & 8));
            uint8_t paper = static_cast<uint8_t>(((attr >> 3) & 7) | ((attr >> 3) & 8));
            if ((attr & 0x80) && blinkPhase) std::swap(ink, paper);
            const uint16_t inkRgb = kSpectrumPalette[ink];
            const uint16_t paperRgb = kSpectrumPalette[paper];
            uint16_t* pixels = framebuffer + y * 256 + cell * 8;
            uint8_t bit = 0x80;
            for (int x = 0; x < 8; x++, bit >>= 1) {
                pixels[x] = (bits & bit) ? inkRgb : paperRgb;
            }
        }
    }
}

bool loadSna(const uint8_t* data, size_t size) {
    if (size != 27 + 49152) return false;
    Z80::setRegI(data[0]);
    Z80::setRegHLx(static_cast<uint16_t>(data[1] | (data[2] << 8)));
    Z80::setRegDEx(static_cast<uint16_t>(data[3] | (data[4] << 8)));
    Z80::setRegBCx(static_cast<uint16_t>(data[5] | (data[6] << 8)));
    Z80::setRegAFx(static_cast<uint16_t>(data[7] | (data[8] << 8)));
    Z80::setRegHL(static_cast<uint16_t>(data[9] | (data[10] << 8)));
    Z80::setRegDE(static_cast<uint16_t>(data[11] | (data[12] << 8)));
    Z80::setRegBC(static_cast<uint16_t>(data[13] | (data[14] << 8)));
    Z80::setRegIY(static_cast<uint16_t>(data[15] | (data[16] << 8)));
    Z80::setRegIX(static_cast<uint16_t>(data[17] | (data[18] << 8)));
    Z80::setIFF2((data[19] & 0x04) != 0);
    Z80::setIFF1((data[19] & 0x04) != 0);
    Z80::setRegR(data[20]);
    Z80::setRegAF(static_cast<uint16_t>(data[21] | (data[22] << 8)));
    const uint16_t sp = static_cast<uint16_t>(data[23] | (data[24] << 8));
    Z80::setRegSP(static_cast<uint16_t>(sp + 2));
    Z80::setIM(static_cast<Z80::IntMode>(std::min<uint8_t>(data[25] & 3, 2)));
    VIDEO::borderColor = data[26] & 7;
    for (size_t i = 0; i < 0x4000; i++) {
        MemESP::ram[5][i] = data[27 + i];
        MemESP::ram[2][i] = data[27 + 0x4000 + i];
        MemESP::ram[0][i] = data[27 + 0x8000 + i];
    }
    Z80::setRegPC(static_cast<uint16_t>(MemESP::readbyte(sp) |
                    (MemESP::readbyte(static_cast<uint16_t>(sp + 1)) << 8)));
    return true;
}

bool loadZ80v1(const uint8_t* data, size_t size) {
    if (size < 30 || (data[6] == 0 && data[7] == 0)) return false;
    uint8_t* dst[3] = { MemESP::ram[5], MemESP::ram[2], MemESP::ram[0] };
    size_t src = 30;
    size_t page = 0;
    size_t written = 0;
    const bool compressed = (data[12] & 0x20) != 0;
    while (src < size && page < 3) {
        if (!compressed) {
            const size_t count = std::min<size_t>(0x4000 - written, size - src);
            std::memcpy(dst[page] + written, data + src, count);
            src += count;
            written += count;
        } else {
            if (src + 3 < size && data[src] == 0 && data[src + 1] == 0xED && data[src + 2] == 0xED && data[src + 3] == 0) break;
            if (src + 3 < size && data[src] == 0xED && data[src + 1] == 0xED) {
                const size_t count = data[src + 2];
                const uint8_t value = data[src + 3];
                if (count == 0 || written + count > 0x4000) return false;
                std::memset(dst[page] + written, value, count);
                src += 4;
                written += count;
            } else {
                if (written >= 0x4000) return false;
                dst[page][written++] = data[src++];
            }
        }
        if (written == 0x4000) { page++; written = 0; }
    }
    if (page != 3) return false;
    Z80::setRegAF(static_cast<uint16_t>((data[0] << 8) | data[1]));
    Z80::setRegBC(static_cast<uint16_t>((data[3] << 8) | data[2]));
    Z80::setRegHL(static_cast<uint16_t>((data[5] << 8) | data[4]));
    Z80::setRegPC(static_cast<uint16_t>((data[7] << 8) | data[6]));
    Z80::setRegSP(static_cast<uint16_t>((data[9] << 8) | data[8]));
    Z80::setRegI(data[10]);
    Z80::setRegR(static_cast<uint8_t>((data[11] & 0x7F) | ((data[12] & 1) << 7)));
    Z80::setRegDE(static_cast<uint16_t>((data[14] << 8) | data[13]));
    Z80::setRegBCx(static_cast<uint16_t>((data[16] << 8) | data[15]));
    Z80::setRegDEx(static_cast<uint16_t>((data[18] << 8) | data[17]));
    Z80::setRegHLx(static_cast<uint16_t>((data[20] << 8) | data[19]));
    Z80::setRegAFx(static_cast<uint16_t>((data[22] << 8) | data[21]));
    Z80::setRegIY(static_cast<uint16_t>((data[24] << 8) | data[23]));
    Z80::setRegIX(static_cast<uint16_t>((data[26] << 8) | data[25]));
    Z80::setIFF1(data[27] != 0);
    Z80::setIFF2(data[28] != 0);
    Z80::setIM(static_cast<Z80::IntMode>(std::min<uint8_t>(data[29] & 3, 2)));
    VIDEO::borderColor = (data[12] >> 1) & 7;
    return true;
}
}

uint8_t Ports::input(uint16_t address) {
    if ((address & 1) == 0) {
        drawStates(1, true);
        uint8_t value = 0xFF;
        const uint8_t select = static_cast<uint8_t>(address >> 8);
        for (int row = 0; row < 8; row++) {
            if ((select & (1u << row)) == 0) value &= gRows[row] | 0xE0;
        }
        drawStates(3, true);
        return static_cast<uint8_t>((value & 0xBF) | (gBeeper ? 0x40 : 0));
    }
    if ((address & 0x00E0) == 0) return gKempston;
    drawStates(4, false);
    return 0xFF;
}

void Ports::output(uint16_t address, uint8_t value) {
    drawStates(1, true);
    if ((address & 1) == 0) {
        VIDEO::borderColor = value & 7;
        gBeeper = (value >> 4) & 1;
        port254 = value;
    }
    drawStates(3, true);
}

void zx_core_set_input(uint32_t controller_buttons, const rg_hal_keyboard_key_t* keys, size_t key_count) {
    std::memset(gRows, 0x1F, sizeof(gRows));
    bool shiftEnter = false;
    for (size_t i = 0; keys != nullptr && i < key_count; i++) {
        const bool isEnter = keys[i].hid_keycode == 0x28 || keys[i].code == '\n' || keys[i].code == '\r';
        shiftEnter |= isEnter &&
            (keys[i].modifiers & (RG_HAL_KEYBOARD_MOD_SHIFT | RG_HAL_KEYBOARD_MOD_ALT | RG_HAL_KEYBOARD_MOD_CTRL)) ==
                RG_HAL_KEYBOARD_MOD_SHIFT;
    }
    if (shiftEnter) {
        if (!gShiftEnterLatched) {
            gShiftEnterLatched = true;
            gShiftEnterFrames = 2;
        }
        if (gShiftEnterFrames > 0) {
            setMatrixKey(0, 0); // CAPS SHIFT
            setMatrixKey(7, 1); // SYMBOL SHIFT
            gShiftEnterFrames--;
        }
    } else {
        gShiftEnterLatched = false;
        gShiftEnterFrames = 0;
        for (size_t i = 0; keys != nullptr && i < key_count; i++) {
            setSpectrumKey(keys[i].code, keys[i].modifiers, keys[i].hid_keycode);
        }
    }
    gKempston = 0;
    if (controller_buttons & RG_KEY_RIGHT) gKempston |= 0x01;
    if (controller_buttons & RG_KEY_LEFT) gKempston |= 0x02;
    if (controller_buttons & RG_KEY_DOWN) gKempston |= 0x04;
    if (controller_buttons & RG_KEY_UP) gKempston |= 0x08;
    if (controller_buttons & (RG_KEY_A | RG_KEY_B | RG_KEY_START)) gKempston |= 0x10;
}

void zx_core_set_trackball_input(uint32_t directions, bool enter) {
    if (directions & RG_KEY_LEFT) setSpectrumKey(0x2190, 0, 0);
    if (directions & RG_KEY_DOWN) setSpectrumKey(0x2193, 0, 0);
    if (directions & RG_KEY_UP) setSpectrumKey(0x2191, 0, 0);
    if (directions & RG_KEY_RIGHT) setSpectrumKey(0x2192, 0, 0);
    if (enter) setSpectrumKey('\n', 0, 0);
}

bool zx_core_init(const char* session_path) {
    zx_core_shutdown();
    const MemoryPolicy machinePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = alignof(MachineMemory) };
    gMachineMemory = static_cast<MachineMemory*>(memory_alloc_with_policy(sizeof(MachineMemory), &machinePolicy));
    if (gMachineMemory == nullptr) return false;
    gRom = gMachineMemory->rom;
    gRam5 = gMachineMemory->ram5;
    gRam2 = gMachineMemory->ram2;
    gRam0 = gMachineMemory->ram0;
    gAudio = gMachineMemory->audio;

    gTapeEnabled = false;
    gTapeBootDelay = kTapeBootFrames;
    gTapeAutoTypeIndex = 0;
    gTapeAutoTypeFrame = 0;
    gTapeAutoTypeDone = false;
    bool tapeMode = false;
    bool snapshotMode = false;
    if (session_path != nullptr) {
        const std::string ext = fileExtension(session_path);
        tapeMode = ext == ".tap" || ext == ".tzx";
        snapshotMode = tapeMode || ext == ".z80" || ext == ".sna";
    }
    if (tapeMode && !loadTapeFile(session_path)) { zx_core_shutdown(); return false; }
    gTapeEnabled = tapeMode;
    const std::string biosPath = biosPathFor(session_path);
    if (!loadRom(biosPath)) { zx_core_shutdown(); return false; }

    MemESP::rom[0] = gRom;
    MemESP::ram[0] = gRam0;
    MemESP::ram[2] = gRam2;
    MemESP::ram[5] = gRam5;
    MemESP::ramCurrent[0] = gRom;
    MemESP::ramCurrent[1] = gRam5;
    MemESP::ramCurrent[2] = gRam2;
    MemESP::ramCurrent[3] = gRam0;
    MemESP::ramContended[0] = false;
    MemESP::ramContended[1] = true;
    MemESP::ramContended[2] = false;
    MemESP::ramContended[3] = false;
    std::memset(gRam0, 0, kPageSize);
    std::memset(gRam2, 0, kPageSize);
    std::memset(gRam5, 0, kPageSize);
    std::memset(gRows, 0x1F, sizeof(gRows));
    Ports::port254 = 0;
    gBeeper = 0;
    gAudioPhase = 0;
    gAudioFrames = 0;
    gAudioDc = 0;
    gShiftEnterLatched = false;
    gShiftEnterFrames = 0;
    CPU::tstates = 0;
    CPU::global_tstates = 0;
    CPU::statesInFrame = kFrameTStates;
    CPU::stFrame = kFrameTStates - CPU::IntEnd;
    Z80Ops::fetchOpcode = fetchOpcode;
    Z80Ops::peek8 = peek8;
    Z80Ops::poke8 = poke8;
    Z80Ops::peek16 = peek16;
    Z80Ops::poke16 = poke16;
    Z80Ops::addressOnBus = addressOnBus;
    Z80Ops::is48 = true;
    Z80Ops::is128 = Z80Ops::isPentagon = Z80Ops::is2a3 = false;
    VIDEO::Draw = drawStates;
    VIDEO::Draw_Opcode = drawOpcode;
    Z80::create();
    Z80::reset();

    if (snapshotMode && !tapeMode) {
        FILE* file = std::fopen(session_path, "rb");
        if (file == nullptr) { zx_core_shutdown(); return false; }
        std::fseek(file, 0, SEEK_END);
        const long length = std::ftell(file);
        std::rewind(file);
        bool loaded = false;
        if (length > 0 && length < 256 * 1024) {
            const MemoryPolicy snapshotPolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 16 };
            auto* data = static_cast<uint8_t*>(memory_alloc_with_policy(static_cast<size_t>(length), &snapshotPolicy));
            if (data != nullptr) {
                if (std::fread(data, 1, static_cast<size_t>(length), file) == static_cast<size_t>(length)) {
                    loaded = loadSna(data, static_cast<size_t>(length)) || loadZ80v1(data, static_cast<size_t>(length));
                }
                memory_free(data);
            }
        }
        std::fclose(file);
        if (!loaded) { zx_core_shutdown(); return false; }
    }

    gInitialized = true;
    return true;
}

void zx_core_shutdown(void) {
    gInitialized = false;
    gTapeEnabled = false;
    if (gTapeData != nullptr) memory_free(gTapeData);
    gTapeData = nullptr;
    gTapeSize = 0;
    gTapeOffset = 0;
    gTapeIsTzx = false;
    if (gMachineMemory != nullptr) memory_free(gMachineMemory);
    gMachineMemory = nullptr;
    gRom = nullptr;
    gRam5 = nullptr;
    gRam2 = nullptr;
    gRam0 = nullptr;
    gAudio = nullptr;
    for (auto& page : MemESP::rom) page = nullptr;
    for (auto& page : MemESP::ram) page = nullptr;
    for (auto& page : MemESP::ramCurrent) page = nullptr;
    std::memset(MemESP::ramContended, 0, sizeof(MemESP::ramContended));
}

const char* zx_core_rom_source(void) { return gUsingBuiltinRom ? "OpenSE BASIC 3.2.1" : "user 48.rom"; }

void zx_core_run_frame(uint16_t* framebuffer) {
    if (!gInitialized) return;
    if (gTapeEnabled && !gTapeAutoTypeDone) {
        if (gTapeBootDelay > 0) {
            --gTapeBootDelay;
        } else {
            const uint32_t* keys = gUsingBuiltinRom ? kOpenSeLoadKeys : kSinclairLoadKeys;
            const size_t keyCount = gUsingBuiltinRom
                ? sizeof(kOpenSeLoadKeys) / sizeof(kOpenSeLoadKeys[0])
                : sizeof(kSinclairLoadKeys) / sizeof(kSinclairLoadKeys[0]);
            if (gTapeAutoTypeIndex >= keyCount) {
                gTapeAutoTypeDone = true;
            } else if (gTapeAutoTypeFrame < kTapeKeyHoldFrames) {
                setSpectrumKey(keys[gTapeAutoTypeIndex], 0, 0);
                ++gTapeAutoTypeFrame;
            } else if (gTapeAutoTypeFrame < kTapeKeyHoldFrames + kTapeKeyGapFrames) {
                ++gTapeAutoTypeFrame;
            } else {
                ++gTapeAutoTypeIndex;
                gTapeAutoTypeFrame = 0;
            }
        }
    }
    gAudioFrames = 0;
    while (CPU::tstates < CPU::IntEnd) executeStep();
    if (!Z80::isHalted()) {
        CPU::stFrame = CPU::statesInFrame - CPU::IntEnd;
        executeStep();
    }
    while (CPU::tstates < CPU::statesInFrame) executeStep();
    CPU::global_tstates += CPU::statesInFrame;
    CPU::tstates -= CPU::statesInFrame;
    render(framebuffer);
}

const int16_t* zx_core_audio(size_t* frames) {
    if (frames != nullptr) *frames = gAudioFrames;
    return gAudio;
}
