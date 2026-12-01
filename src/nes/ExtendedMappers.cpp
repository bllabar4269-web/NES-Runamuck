#include "runamuck/nes/ExtendedMappers.hpp"

#include <algorithm>
#include <stdexcept>

namespace {
constexpr std::size_t kPrg16kSize = 16 * 1024;
constexpr std::size_t kPrg8kSize = 8 * 1024;
constexpr std::size_t kChr8kSize = 8 * 1024;
constexpr std::size_t kChr1kSize = 1024;
} // namespace

namespace runamuck {

// ============================================================================
// Mapper 3: CNROM
// ============================================================================

CnromMapper::CnromMapper(
    std::size_t prgRomSize,
    std::size_t chrRomSize,
    NametableMirroring mirroring)
    : prgRomSize_(prgRomSize),
      chrBankCount_(std::max<std::size_t>(1, chrRomSize / kChr8kSize)),
      mirroring_(mirroring) {
    if (prgRomSize != kPrg16kSize && prgRomSize != 2 * kPrg16kSize) {
        throw std::invalid_argument("CNROM PRG ROM size must be 16 KB or 32 KB.");
    }
}

MapperMapping CnromMapper::mapCpuRead(std::uint16_t address) {
    if (address >= 0x6000 && address < 0x8000) {
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address >= 0x8000) {
        const std::size_t offset = static_cast<std::size_t>(address - 0x8000) % prgRomSize_;
        return {MemoryRegion::prgRom, offset};
    }
    return {};
}

MapperMapping CnromMapper::mapCpuWrite(std::uint16_t address, std::uint8_t value) {
    if (address >= 0x6000 && address < 0x8000) {
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address >= 0x8000) {
        selectedChrBank_ = static_cast<std::size_t>(value) % chrBankCount_;
    }
    return {};
}

MapperMapping CnromMapper::mapPpuRead(std::uint16_t address) {
    if (address < kChr8kSize) {
        const std::size_t bank = selectedChrBank_ % chrBankCount_;
        return {
            MemoryRegion::chr,
            bank * kChr8kSize + static_cast<std::size_t>(address)};
    }
    return {};
}

MapperMapping CnromMapper::mapPpuWrite(std::uint16_t address, std::uint8_t) {
    if (address < kChr8kSize) {
        const std::size_t bank = selectedChrBank_ % chrBankCount_;
        return {
            MemoryRegion::chr,
            bank * kChr8kSize + static_cast<std::size_t>(address)};
    }
    return {};
}

NametableMirroring CnromMapper::mirroring() const noexcept {
    return mirroring_;
}

void CnromMapper::reset() {
    selectedChrBank_ = 0;
}

// ============================================================================
// Mapper 4: MMC3
// ============================================================================

Mmc3Mapper::Mmc3Mapper(
    std::size_t prgRomSize,
    std::size_t chrDataSize,
    NametableMirroring defaultMirroring)
    : prg8kBankCount_(std::max<std::size_t>(2, prgRomSize / kPrg8kSize)),
      chr1kBankCount_(std::max<std::size_t>(8, chrDataSize / kChr1kSize)),
      defaultMirroring_(defaultMirroring),
      mirroring_(defaultMirroring) {
    if (prgRomSize < kPrg16kSize || (prgRomSize % kPrg8kSize) != 0) {
        throw std::invalid_argument("MMC3 PRG ROM size must be a positive multiple of 8 KB.");
    }
    reset();
}

MapperMapping Mmc3Mapper::mapCpuRead(std::uint16_t address) {
    if (address >= 0x6000 && address < 0x8000) {
        if (!prgRamEnabled_) {
            return {};
        }
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address < 0x8000) {
        return {};
    }

    const bool prgMode1 = (bankSelect_ & 0x40u) != 0;
    const std::size_t secondLastBank = prg8kBankCount_ - 2;
    const std::size_t lastBank = prg8kBankCount_ - 1;
    const std::size_t r6 = static_cast<std::size_t>(bankRegisters_.at(6)) % prg8kBankCount_;
    const std::size_t r7 = static_cast<std::size_t>(bankRegisters_.at(7)) % prg8kBankCount_;

    std::size_t bank = 0;
    if (address < 0xa000) {
        bank = prgMode1 ? secondLastBank : r6;
    } else if (address < 0xc000) {
        bank = r7;
    } else if (address < 0xe000) {
        bank = prgMode1 ? r6 : secondLastBank;
    } else {
        bank = lastBank;
    }

    return {
        MemoryRegion::prgRom,
        bank * kPrg8kSize + static_cast<std::size_t>(address & 0x1fffu)};
}

MapperMapping Mmc3Mapper::mapCpuWrite(std::uint16_t address, std::uint8_t value) {
    if (address >= 0x6000 && address < 0x8000) {
        if (!prgRamEnabled_ || prgRamWriteProtect_) {
            return {};
        }
        return {MemoryRegion::prgRam, static_cast<std::size_t>(address - 0x6000)};
    }
    if (address < 0x8000) {
        return {};
    }

    const bool even = (address & 0x0001u) == 0;
    if (address < 0xa000) {
        if (even) {
            bankSelect_ = value;
        } else {
            const std::size_t reg = bankSelect_ & 0x07u;
            bankRegisters_.at(reg) = value;
        }
    } else if (address < 0xc000) {
        if (even) {
            if (defaultMirroring_ != NametableMirroring::fourScreen) {
                mirroring_ = (value & 0x01u) != 0
                    ? NametableMirroring::horizontal
                    : NametableMirroring::vertical;
            }
        } else {
            prgRamEnabled_ = (value & 0x80u) != 0;
            prgRamWriteProtect_ = (value & 0x40u) != 0;
        }
    } else if (address < 0xe000) {
        if (even) {
            irqLatch_ = value;
        } else {
            irqCounter_ = 0;
            irqReload_ = true;
        }
    } else {
        if (even) {
            irqEnabled_ = false;
            irqPending_ = false;
        } else {
            irqEnabled_ = true;
        }
    }

    return {};
}

MapperMapping Mmc3Mapper::mapChrAddress(std::uint16_t address) const {
    if (address >= 0x2000) {
        return {};
    }

    const std::uint16_t effectiveAddress =
        ((bankSelect_ & 0x80u) != 0)
            ? static_cast<std::uint16_t>(address ^ 0x1000u)
            : address;

    std::size_t bank1k = 0;
    if (effectiveAddress < 0x0800) {
        const std::size_t base = static_cast<std::size_t>(bankRegisters_.at(0) & 0xfeu);
        bank1k = base + ((effectiveAddress >> 10) & 0x01u);
    } else if (effectiveAddress < 0x1000) {
        const std::size_t base = static_cast<std::size_t>(bankRegisters_.at(1) & 0xfeu);
        bank1k = base + ((effectiveAddress >> 10) & 0x01u);
    } else if (effectiveAddress < 0x1400) {
        bank1k = bankRegisters_.at(2);
    } else if (effectiveAddress < 0x1800) {
        bank1k = bankRegisters_.at(3);
    } else if (effectiveAddress < 0x1c00) {
        bank1k = bankRegisters_.at(4);
    } else {
        bank1k = bankRegisters_.at(5);
    }

    bank1k %= chr1kBankCount_;
    return {
        MemoryRegion::chr,
        bank1k * kChr1kSize + static_cast<std::size_t>(address & 0x03ffu)};
}

MapperMapping Mmc3Mapper::mapPpuRead(std::uint16_t address) {
    return mapChrAddress(address);
}

MapperMapping Mmc3Mapper::mapPpuPeek(std::uint16_t address) {
    return mapChrAddress(address);
}

MapperMapping Mmc3Mapper::mapPpuWrite(std::uint16_t address, std::uint8_t) {
    return mapChrAddress(address);
}

void Mmc3Mapper::clockCpuCycle() {}

void Mmc3Mapper::clockPpuAddress(std::uint16_t address) {
    const bool a12 = (address & 0x1000u) != 0;
    if (!a12) {
        a12LowReads_ = std::min(a12LowReads_ + 1u, 8u);
        lastA12_ = false;
        return;
    }

    if (!lastA12_ && a12LowReads_ >= 8u) {
        if (irqCounter_ == 0 || irqReload_) {
            irqCounter_ = irqLatch_;
            irqReload_ = false;
        } else {
            --irqCounter_;
        }
        if (irqCounter_ == 0 && irqEnabled_) {
            irqPending_ = true;
        }
    }
    a12LowReads_ = 0;
    lastA12_ = a12;
}

bool Mmc3Mapper::irqPending() const noexcept {
    return irqPending_;
}

NametableMirroring Mmc3Mapper::mirroring() const noexcept {
    return mirroring_;
}

void Mmc3Mapper::reset() {
    mirroring_ = defaultMirroring_;
    bankSelect_ = 0;
    bankRegisters_ = {0, 2, 4, 5, 6, 7, 0, 1};
    prgRamEnabled_ = true;
    prgRamWriteProtect_ = false;
    irqLatch_ = 0;
    irqCounter_ = 0;
    irqReload_ = false;
    irqEnabled_ = false;
    irqPending_ = false;
    lastA12_ = false;
    a12LowReads_ = 0;
    scanlineCooldownReads_ = 0;
}

} // namespace runamuck