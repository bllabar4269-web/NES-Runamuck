#pragma once

#include "runamuck/nes/Mapper.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace runamuck {

class CnromMapper final : public Mapper {
public:
    CnromMapper(
        std::size_t prgRomSize,
        std::size_t chrRomSize,
        NametableMirroring mirroring);

    MapperMapping mapCpuRead(std::uint16_t address) override;
    MapperMapping mapCpuWrite(std::uint16_t address, std::uint8_t value) override;
    MapperMapping mapPpuRead(std::uint16_t address) override;
    MapperMapping mapPpuWrite(std::uint16_t address, std::uint8_t value) override;

    NametableMirroring mirroring() const noexcept override;
    void reset() override;

private:
    std::size_t prgRomSize_ = 0;
    std::size_t chrBankCount_ = 1;
    std::size_t selectedChrBank_ = 0;
    NametableMirroring mirroring_ = NametableMirroring::horizontal;
};

class Mmc3Mapper final : public Mapper {
public:
    Mmc3Mapper(
        std::size_t prgRomSize,
        std::size_t chrDataSize,
        NametableMirroring defaultMirroring);

    MapperMapping mapCpuRead(std::uint16_t address) override;
    MapperMapping mapCpuWrite(std::uint16_t address, std::uint8_t value) override;
    MapperMapping mapPpuRead(std::uint16_t address) override;
    MapperMapping mapPpuPeek(std::uint16_t address) override;
    MapperMapping mapPpuWrite(std::uint16_t address, std::uint8_t value) override;

    NametableMirroring mirroring() const noexcept override;
    void reset() override;

    void clockCpuCycle() override;
    void clockPpuAddress(std::uint16_t address) override;
    bool irqPending() const noexcept override;

private:
    MapperMapping mapChrAddress(std::uint16_t address) const;

    std::size_t prg8kBankCount_ = 2;
    std::size_t chr1kBankCount_ = 8;
    NametableMirroring defaultMirroring_ = NametableMirroring::horizontal;
    NametableMirroring mirroring_ = NametableMirroring::horizontal;

    std::uint8_t bankSelect_ = 0;
    std::array<std::uint8_t, 8> bankRegisters_{};
    bool prgRamEnabled_ = true;
    bool prgRamWriteProtect_ = false;

    std::uint8_t irqLatch_ = 0;
    std::uint8_t irqCounter_ = 0;
    bool irqReload_ = false;
    bool irqEnabled_ = false;
    bool irqPending_ = false;

    bool lastA12_ = false;
    unsigned a12LowReads_ = 0;
    unsigned scanlineCooldownReads_ = 0;
};

} // namespace runamuck