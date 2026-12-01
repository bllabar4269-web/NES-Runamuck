#include "runamuck/nes/Cartridge.hpp"
#include "runamuck/nes/Ppu.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace {

using runamuck::Ppu;

constexpr std::array<std::uint32_t, 3> scanlineColors = {
    0xff001e74, 0xff081090, 0xff301088
};

class TemporaryRom {
public:
    TemporaryRom()
        : path_(std::filesystem::temp_directory_path() /
                ("runamuck-scanline-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()) +
                 ".nes")) {
        std::vector<std::uint8_t> bytes(16 + 16 * 1024);
        bytes[0] = 'N';
        bytes[1] = 'E';
        bytes[2] = 'S';
        bytes[3] = 0x1a;
        bytes[4] = 1;
        bytes[6] = 1;

        std::ofstream file(path_, std::ios::binary);
        if (!file) {
            throw std::runtime_error("Could not create temporary scanline ROM.");
        }
        file.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            throw std::runtime_error("Could not write temporary scanline ROM.");
        }
    }

    ~TemporaryRom() {
        std::error_code error;
        std::filesystem::remove(path_, error);
    }

    const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void setPpuAddress(Ppu& ppu, std::uint16_t address) {
    ppu.writeRegister(0x2006, static_cast<std::uint8_t>(address >> 8));
    ppu.writeRegister(0x2006, static_cast<std::uint8_t>(address));
}

void prepareScanlinePattern(Ppu& ppu) {
    setPpuAddress(ppu, 0x0000);
    for (std::uint8_t tile = 0; tile < 30; ++tile) {
        std::array<std::uint8_t, 8> lowPlane{};
        std::array<std::uint8_t, 8> highPlane{};
        for (std::uint8_t fineY = 0; fineY < 8; ++fineY) {
            const std::uint8_t pixel =
                static_cast<std::uint8_t>(((tile * 8u + fineY) % 3u) + 1u);
            lowPlane[fineY] = (pixel & 0x01u) != 0 ? 0xff : 0x00;
            highPlane[fineY] = (pixel & 0x02u) != 0 ? 0xff : 0x00;
        }
        for (const auto value : lowPlane) {
            ppu.writeRegister(0x2007, value);
        }
        for (const auto value : highPlane) {
            ppu.writeRegister(0x2007, value);
        }
    }

    setPpuAddress(ppu, 0x2000);
    for (std::uint8_t tileY = 0; tileY < 30; ++tileY) {
        for (int tileX = 0; tileX < 32; ++tileX) {
            ppu.writeRegister(0x2007, tileY);
        }
    }

    setPpuAddress(ppu, 0x3f00);
    ppu.writeRegister(0x2007, 0x0f);
    ppu.writeRegister(0x2007, 0x01);
    ppu.writeRegister(0x2007, 0x02);
    ppu.writeRegister(0x2007, 0x03);

    ppu.writeRegister(0x2000, 0x00);
    ppu.writeRegister(0x2001, 0x0a);
}

void checkScanlineColors(bool dotRenderer, const std::shared_ptr<runamuck::Cartridge>& cartridge) {
    Ppu ppu;
    ppu.setCartridge(cartridge);
    ppu.setDotRendererEnabled(dotRenderer);
    prepareScanlinePattern(ppu);

    constexpr std::uint32_t cyclesPerFrame = 262u * 341u;
    ppu.clock(cyclesPerFrame + 240u * 341u);

    for (int scanline = 0; scanline < Ppu::height; ++scanline) {
        const auto expected = scanlineColors[static_cast<std::size_t>(scanline % 3)];
        const std::size_t row = static_cast<std::size_t>(scanline) * Ppu::width;
        for (int x = 0; x < Ppu::width; ++x) {
            const auto actual = ppu.framebuffer()[row + static_cast<std::size_t>(x)];
            if (actual != expected) {
                std::cerr << "FAIL: "
                          << (dotRenderer ? "dot" : "scanline")
                          << " renderer pixel mismatch at scanline " << scanline
                          << ", x=" << x << ": expected 0x" << std::hex
                          << expected << ", got 0x" << actual << std::dec << '\n';
                std::exit(1);
            }
        }
    }
}

} // namespace

int main() {
    TemporaryRom rom;
    auto cartridge = std::make_shared<runamuck::Cartridge>(
        runamuck::Cartridge::load(rom.path()));

    checkScanlineColors(false, cartridge);
    checkScanlineColors(true, cartridge);

    std::cout << "ALL SCANLINE Tests Passed.\n";
    return 0;
}
