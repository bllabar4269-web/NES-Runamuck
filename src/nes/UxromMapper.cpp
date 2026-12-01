#include "runamuck/nes/UxromMapper.hpp"

#include <algorithm>
#include <stdexcept>

namespace {
constexpr std::size_t kPrgBankSize = 16 * 1024;
constexpr std::size_t kChrBankSize = 8 * 1024;
} // namespace

namespace runamuck {

UxromMapper::UxromMapper(
    std::size_t prgRomSize,
    NametableMirroring mirroring)
    : prgBankCount_(std::max<std::size_t>(1, prgRomSize / kPrgBankSize)),
      mirroring_(mirroring) {
    if (prgRomSize < kPrgBankSize || (prgRomSize % kPrgBankSize) != 0) {
        throw std::invalid_argument("UxROM PRG ROM size must be a positive multiple of 16 KB.");
    }
}

MapperMapping UxromMapper::mapCpuRead(std::uint16_t address) {
    if (address >= 0x6000 && address < 0x8000) {
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address >= 0x8000 && address < 0xc000) {
        const std::size_t bank = selectedBank_ % prgBankCount_;
        return {
            MemoryRegion::prgRom,
            bank * kPrgBankSize + static_cast<std::size_t>(address - 0x8000)};
    }
    if (address >= 0xc000) {
        const std::size_t lastBank = prgBankCount_ - 1;
        return {
            MemoryRegion::prgRom,
            lastBank * kPrgBankSize + static_cast<std::size_t>(address - 0xc000)};
    }
    return {};
}

MapperMapping UxromMapper::mapCpuWrite(std::uint16_t address, std::uint8_t value) {
    if (address >= 0x6000 && address < 0x8000) {
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address >= 0x8000) {
        selectedBank_ = static_cast<std::size_t>(value) % prgBankCount_;
    }
    return {};
}

MapperMapping UxromMapper::mapPpuRead(std::uint16_t address) {
    if (address < kChrBankSize) {
        return {MemoryRegion::chr, static_cast<std::size_t>(address)};
    }
    return {};
}

MapperMapping UxromMapper::mapPpuWrite(std::uint16_t address, std::uint8_t) {
    if (address < kChrBankSize) {
        return {MemoryRegion::chr, static_cast<std::size_t>(address)};
    }
    return {};
}

NametableMirroring UxromMapper::mirroring() const noexcept {
    return mirroring_;
}

void UxromMapper::reset() {
    selectedBank_ = 0;
}

} // namespace runamuck