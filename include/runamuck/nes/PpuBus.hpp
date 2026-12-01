#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace runamuck {

class Cartridge;

class PpuBus {
public:
    void setCartridge(std::shared_ptr<Cartridge> cartridge);

    std::uint8_t read(std::uint16_t address);
    std::uint8_t peek(std::uint16_t address);
    std::optional<std::size_t> peekChrBank(std::uint16_t address);
    void write(std::uint16_t address, std::uint8_t value);
    void clockPpuAddress(std::uint16_t address);
    bool irqPending() const noexcept;

private:
    std::uint16_t mirrorAddress(std::uint16_t address) const;

    std::shared_ptr<Cartridge> cartridge_;
    std::array<std::uint8_t, 2048> nametableRam_{};
    std::array<std::uint8_t, 32> paletteRam_{};
};

} // namespace runamuck