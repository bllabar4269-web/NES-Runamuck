#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <functional>

namespace runamuck {

    class Apu {
    public:
       using DmcReadCallback = std::function<std::uint8_t(std::uint16_t)>; 

        static constexpr double cpuClockHz = 1789773.0;
        static constexpr int sampleRate = 44100;

        Apu();

        void reset();
        void clock();

        std::uint8_t readStatus();
        void writeRegister(std::uint16_t address, std::uint8_t value);

        void setDmcReadCallback(DmcReadCallback callback);
        [[nodiscard]] std::uint8_t consumeDmcStallCycles() noexcept;


        [[nodiscard]] std::vector<float> consumeSamples();
        [[nodiscard]] bool irqPending() const noexcept { return frameIrq_ || dmc_.irqPending; }

    private:
        struct Envelope {
            bool start = false;
            bool loop = false;
            bool constantVolume = false;
            std::uint8_t volumePeriod = 0;
            std::uint8_t divider = 0;
            std::uint8_t decayLevel = 0;

            void clock();
            [[nodiscard]] std::uint8_t output() const noexcept;
        };

        struct PulseChannel {
            bool isChannel2 = false;
            bool enabled = false;
            std::uint8_t duty = 0;
            std::uint8_t dutyStep = 0;
            std::uint16_t timerPeriod = 0;
            std::uint16_t timerCounter = 0;
            std::uint8_t lengthCounter = 0;
            bool lengthHalt = false;
            Envelope envelope{};

            bool sweepEnabled = false;
            std::uint8_t sweepPeriod = 0;
            bool sweepNegate = false;
            std::uint8_t sweepShift = 0;
            std::uint8_t sweepDivider = 0;
            bool sweepReload = false;

            void clockTimer();
            void clockLengthAndSweep();
            [[nodiscard]] std::uint16_t sweepTargetPeriod() const noexcept;
            [[nodiscard]] bool isMuted() const noexcept;
            [[nodiscard]] std::uint8_t output() const noexcept;
        };


        struct TriangleChannel {
            bool enabled = false;
            bool controlFlag = false;
            std::uint8_t linearReloadValue = 0;
            std::uint8_t linearCounter = 0;
            bool linearReloadFlag = false;
            std::uint16_t timerPeriod = 0;
            std::uint16_t timerCounter = 0;
            std::uint8_t sequenceStep = 0;
            std::uint8_t lengthCounter = 0;

            void clockTimer();
            void clockLinearCounter();
            void clockLengthCounter();
            [[nodiscard]] std::uint8_t output() const noexcept;
        };

        struct NoiseChannel {
            bool enabled = false;
            bool lengthHalt = false;
            bool mode = false;
            std::uint16_t timerPeriod = 4;
            std::uint16_t timerCounter = 0;
            std::uint16_t shiftRegister = 1;
            std::uint8_t lengthCounter = 0;
            Envelope envelope{};

            void clockTimer();
            void clockLengthCounter();
            [[nodiscard]] std::uint8_t output() const noexcept;
        };

        struct DmcChannel {
            bool irqEnabled = false;
            bool loop = false;
            bool irqPending = false;

            std::uint16_t timerPeriod = 428;
            std::uint16_t timerCounter = 0;

            std::uint16_t sampleAddress = 0xC000;
            std::uint16_t sampleLength = 1;
            std::uint16_t currentAddress = 0xC000;
            std::uint16_t bytesRemaining = 0;

            std::uint8_t sampleBuffer = 0;
            bool sampleBufferEmpty = true;

            std::uint8_t shiftRegister = 0;
            std::uint8_t bitsRemaining = 8;
            bool silenceFlag = true;

            std::uint8_t outputLevel = 0;

            void restartSample() noexcept;
            void clockTimer() noexcept;
            [[nodiscard]] std::uint8_t output() const noexcept { return outputLevel; }
        };

        void fillDmcSampleBuffer();
        void clockQuarterFrame();
        void clockHalfFrame();
        [[nodiscard]] float mixOutput() const noexcept;

        PulseChannel pulse1_{};
        PulseChannel pulse2_{};
        TriangleChannel triangle_{};
        NoiseChannel noise_{};
        DmcChannel dmc_{};

        DmcReadCallback dmcReadCallback_{};
        std::uint8_t dmcStallCycles_ = 0;


        bool fiveStepMode_ = false;
        bool irqInhibit_ = false;
        bool frameIrq_ = false;
        std::uint32_t frameCycle_ = 0;
        bool evenCycle_ = false;

        double sampleAccumulator_ = 0.0;
        float highPassPrevIn_ = 0.0f;
        float highPassPrevOut_ = 0.0f;
        float lowPassPrevOut_ = 0.0f;
        std::vector<float> sampleBuffer_{};
};

} // namespace runamuck