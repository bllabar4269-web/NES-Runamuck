#include "runamuck/cpu/Cpu6502.hpp"
#include "runamuck/nes/Apu.hpp"
#include "runamuck/nes/Cartridge.hpp"
#include "runamuck/nes/NesBus.hpp"
#include "runamuck/nes/Ppu.hpp"

#include <SDL3/SDL.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

enum MenuCommandId : UINT {
    IDM_FILE_OPEN = 1001,
    IDM_FILE_EXIT = 1002,

    IDM_EMU_PAUSE = 2001,
    IDM_EMU_RESET = 2002,
    IDM_EMU_TURBO = 2003,

    IDM_GFX_SCALE_1X = 3001,
    IDM_GFX_SCALE_2X = 3002,
    IDM_GFX_SCALE_3X = 3003,
    IDM_GFX_SCALE_4X = 3004,
    IDM_GFX_DOT_RENDERER = 3010,
    IDM_GFX_FULLSCREEN = 3011,

    IDM_AUDIO_MUTE = 4001,
    IDM_AUDIO_VOL_100 = 4010,
    IDM_AUDIO_VOL_75 = 4011,
    IDM_AUDIO_VOL_50 = 4012,
    IDM_AUDIO_VOL_25 = 4013,

    IDM_DEBUG_READER = 5001,
    IDM_DEBUG_OAM = 5002,
    IDM_DEBUG_VRAM = 5003
};

struct EmulatorState {
    runamuck::NesBus bus{};
    std::shared_ptr<runamuck::Cartridge> cartridge{};
    std::shared_ptr<runamuck::Ppu> ppu{};
    std::shared_ptr<runamuck::Apu> apu{};
    std::unique_ptr<runamuck::Cpu6502> cpu{};

    std::filesystem::path currentRomPath{};
    bool romLoaded = false;
    bool scanlineTestMode = false;
    bool paused = false;
    bool turbo = false;
    bool dotRendererEnabled = true;
    bool traceMmc1 = false;
    bool tracePpuFetch = false;
    std::ofstream traceFile{};
    std::ofstream ppuFetchTraceFile{};

    int windowScale = 3;
    bool fullscreen = false;
    WINDOWPLACEMENT savedPlacement{sizeof(WINDOWPLACEMENT)};

    bool muted = false;
    float volume = 1.0f;
    SDL_AudioStream* audioStream = nullptr;
};

HWND windowHandle = nullptr;
HMENU mainMenuBar = nullptr;
HDC bitmapDc = nullptr;
HBITMAP bitmap = nullptr;
std::uint32_t* pixels = nullptr;
EmulatorState* activeState = nullptr;
std::array<SDL_Gamepad*, 2> gamepads{};
bool debugReaderVisible = false;
bool debugReaderOamView = true;
std::uint16_t debugVramBase = 0;

void updateAudioGain(EmulatorState& state) {
    if (!state.audioStream) {
        return;
    }
    SDL_SetAudioStreamGain(state.audioStream, state.muted ? 0.0f : state.volume);
}

void syncMenuCheckmarks(const EmulatorState& state) {
    if (!mainMenuBar) {
        return;
    }
    CheckMenuItem(mainMenuBar, IDM_EMU_PAUSE, MF_BYCOMMAND | (state.paused ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_EMU_TURBO, MF_BYCOMMAND | (state.turbo ? MF_CHECKED : MF_UNCHECKED));

    CheckMenuItem(mainMenuBar, IDM_GFX_SCALE_1X, MF_BYCOMMAND | (state.windowScale == 1 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_GFX_SCALE_2X, MF_BYCOMMAND | (state.windowScale == 2 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_GFX_SCALE_3X, MF_BYCOMMAND | (state.windowScale == 3 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_GFX_SCALE_4X, MF_BYCOMMAND | (state.windowScale == 4 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_GFX_DOT_RENDERER, MF_BYCOMMAND | (state.dotRendererEnabled ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_GFX_FULLSCREEN, MF_BYCOMMAND | (state.fullscreen ? MF_CHECKED : MF_UNCHECKED));

    CheckMenuItem(mainMenuBar, IDM_AUDIO_MUTE, MF_BYCOMMAND | (state.muted ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_AUDIO_VOL_100, MF_BYCOMMAND | (state.volume > 0.9f ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_AUDIO_VOL_75, MF_BYCOMMAND | (state.volume > 0.6f && state.volume <= 0.9f ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_AUDIO_VOL_50, MF_BYCOMMAND | (state.volume > 0.35f && state.volume <= 0.6f ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_AUDIO_VOL_25, MF_BYCOMMAND | (state.volume <= 0.35f ? MF_CHECKED : MF_UNCHECKED));

    CheckMenuItem(mainMenuBar, IDM_DEBUG_READER, MF_BYCOMMAND | (debugReaderVisible ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_DEBUG_OAM, MF_BYCOMMAND | (debugReaderOamView ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(mainMenuBar, IDM_DEBUG_VRAM, MF_BYCOMMAND | (!debugReaderOamView ? MF_CHECKED : MF_UNCHECKED));
}

void setWindowScale(EmulatorState& state, int scale) {
    state.windowScale = scale;
    if (state.fullscreen || !windowHandle) {
        syncMenuCheckmarks(state);
        return;
    }

    RECT bounds{0, 0, runamuck::Ppu::width * scale, runamuck::Ppu::height * scale};
    AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, TRUE);
    SetWindowPos(
        windowHandle,
        nullptr,
        0,
        0,
        bounds.right - bounds.left,
        bounds.bottom - bounds.top,
        SWP_NOMOVE | SWP_NOZORDER);
    syncMenuCheckmarks(state);
}

void toggleFullscreen(EmulatorState& state) {
    if (!windowHandle) {
        return;
    }
    const DWORD style = static_cast<DWORD>(GetWindowLongW(windowHandle, GWL_STYLE));
    if (!state.fullscreen) {
        MONITORINFO monitorInfo{sizeof(MONITORINFO)};
        if (GetWindowPlacement(windowHandle, &state.savedPlacement) &&
            GetMonitorInfoW(MonitorFromWindow(windowHandle, MONITOR_DEFAULTTOPRIMARY), &monitorInfo)) {
            SetMenu(windowHandle, nullptr);
            SetWindowLongW(windowHandle, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(
                windowHandle,
                HWND_TOP,
                monitorInfo.rcMonitor.left,
                monitorInfo.rcMonitor.top,
                monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left,
                monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            state.fullscreen = true;
        }
    } else {
        SetWindowLongW(windowHandle, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetMenu(windowHandle, mainMenuBar);
        SetWindowPlacement(windowHandle, &state.savedPlacement);
        SetWindowPos(
            windowHandle,
            nullptr,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        state.fullscreen = false;
    }
    syncMenuCheckmarks(state);
}

class TemporaryScanlineRom {
public:
    TemporaryScanlineRom()
        : path_(std::filesystem::temp_directory_path() /
                ("runamuck-scanline-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()) +
                 ".nes")) {}

    ~TemporaryScanlineRom() {
        std::error_code error;
        std::filesystem::remove(path_, error);
    }

    const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

std::shared_ptr<runamuck::Cartridge> createScanlineTestCartridge() {
    TemporaryScanlineRom rom;
    std::array<std::uint8_t, 16 + 16 * 1024> bytes{};
    bytes[0] = 'N';
    bytes[1] = 'E';
    bytes[2] = 'S';
    bytes[3] = 0x1a;
    bytes[4] = 1;
    bytes[6] = 1;

    std::ofstream file(rom.path(), std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not create temporary scanline ROM.");
    }
    file.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        throw std::runtime_error("Could not write temporary scanline ROM.");
    }
    file.close();

    return std::make_shared<runamuck::Cartridge>(
        runamuck::Cartridge::load(rom.path()));
}

void setPpuAddress(runamuck::Ppu& ppu, std::uint16_t address) {
    ppu.writeRegister(0x2006, static_cast<std::uint8_t>(address >> 8));
    ppu.writeRegister(0x2006, static_cast<std::uint8_t>(address));
}

void prepareScanlinePattern(runamuck::Ppu& ppu) {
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

void renderScanlineTestFrame(runamuck::Ppu& ppu) {
    ppu.clock(262u * 341u);
}

void startScanlineTest(EmulatorState& state) {
    state.cartridge = createScanlineTestCartridge();
    state.ppu = std::make_shared<runamuck::Ppu>();
    state.ppu->setCartridge(state.cartridge);
    state.ppu->setDotRendererEnabled(state.dotRendererEnabled);
    state.bus.setCartridge(state.cartridge);
    state.bus.setPpu(state.ppu);

    prepareScanlinePattern(*state.ppu);
    state.ppu->clock(262u * 341u + 240u * 341u);
    state.scanlineTestMode = true;
    state.romLoaded = false;
    state.paused = false;
    syncMenuCheckmarks(state);
    InvalidateRect(windowHandle, nullptr, FALSE);
}

    bool loadRomIntoState(EmulatorState& state, const std::filesystem::path& romPath) {
    std::shared_ptr<runamuck::Cartridge> loadedCartridge;
    try {
        loadedCartridge = std::make_shared<runamuck::Cartridge>(
            runamuck::Cartridge::load(romPath));
    } catch (const std::exception& error) {
        MessageBoxA(windowHandle, error.what(), "Could not load ROM", MB_OK | MB_ICONERROR);
        return false;
    }

    if (state.tracePpuFetch) {
        if (state.ppuFetchTraceFile.is_open()) {
            state.ppuFetchTraceFile.close();
        }
        const auto tracePath = std::filesystem::current_path() /
            (romPath.stem().string() + "-ppu-fetch-trace.log");
        state.ppuFetchTraceFile.open(tracePath, std::ios::out | std::ios::trunc);
        if (!state.ppuFetchTraceFile) {
            MessageBoxA(
                windowHandle,
                tracePath.string().c_str(),
                "Could not open PPU fetch trace",
                MB_OK | MB_ICONERROR);
            return false;
        }
        state.ppuFetchTraceFile << "ROM=" << romPath.string()
                                << " mapper=" << loadedCartridge->mapperId()
                                << " CHR bytes=" << loadedCartridge->chrData().size()
                                << '\n';
    }

    if (state.audioStream) {
        SDL_ClearAudioStream(state.audioStream);
    }

    state.cartridge = std::move(loadedCartridge);
    state.scanlineTestMode = false;
    state.currentRomPath = romPath;
    state.bus.setCartridge(state.cartridge);

    if (state.traceMmc1) {
        if (state.traceFile.is_open()) {
            state.traceFile.close();
        }
        const auto tracePath = std::filesystem::current_path() /
            (romPath.stem().string() + "-mmc1-ppu-trace.log");
        state.traceFile.open(tracePath, std::ios::out | std::ios::trunc);
        if (state.traceFile) {
            state.traceFile << "ROM=" << romPath.string()
                            << " mapper=" << state.cartridge->mapperId()
                            << " PRG bytes=" << state.cartridge->prgRom().size()
                            << " CHR bytes=" << state.cartridge->chrData().size() << '\n';
            state.cartridge->setMmc1TraceStream(&state.traceFile);
        }
    }

    state.ppu = std::make_shared<runamuck::Ppu>();
    state.ppu->setCartridge(state.cartridge);
    state.ppu->setDotRendererEnabled(state.dotRendererEnabled);
    if (state.tracePpuFetch && state.ppuFetchTraceFile) {
        state.ppu->setTraceStream(&state.ppuFetchTraceFile);
    } else if (state.traceMmc1 && state.traceFile) {
        state.ppu->setTraceStream(&state.traceFile);
    }
    state.bus.setPpu(state.ppu);

    state.apu = std::make_shared<runamuck::Apu>();
    state.bus.setApu(state.apu);

    state.cpu = std::make_unique<runamuck::Cpu6502>(state.bus);
    if (state.traceMmc1 && state.traceFile) {
        state.cpu->setTraceStream(&state.traceFile);
    }
    if (state.tracePpuFetch && state.ppuFetchTraceFile) {
        state.cpu->setDiagnosticTraceStream(&state.ppuFetchTraceFile);
    }
    auto* cpuPtr = state.cpu.get();
    state.ppu->setVblankCallback([cpuPtr]() { cpuPtr->nmi(); });
    state.cpu->reset();

    state.romLoaded = true;
    state.paused = false;
    syncMenuCheckmarks(state);
    InvalidateRect(windowHandle, nullptr, FALSE);
    return true;
}

void resetEmulation(EmulatorState& state) {
    if (!state.romLoaded) {
        return;
    }
    if (state.audioStream) {
        SDL_ClearAudioStream(state.audioStream);
    }
    state.ppu->reset();
    state.apu->reset();
    state.cpu->reset();
    state.paused = false;
    syncMenuCheckmarks(state);
}

void openRomDialog(EmulatorState& state) {
    wchar_t fileBuffer[MAX_PATH] = {};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(OPENFILENAMEW);
    dialog.hwndOwner = windowHandle;
    dialog.lpstrFilter = L"NES ROMs (*.nes)\0*.nes\0All Files (*.*)\0*.*\0";
    dialog.lpstrFile = fileBuffer;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    dialog.lpstrDefExt = L"nes";

    if (GetOpenFileNameW(&dialog)) {
        loadRomIntoState(state, std::filesystem::path(fileBuffer));
    } else {
        const DWORD err = CommDlgExtendedError();
        if (err != 0) {
            MessageBoxA(windowHandle, ("File dialog error code: " + std::to_string(err)).c_str(),
                        "Open ROM Error", MB_OK | MB_ICONERROR);
        }
    }
}

HMENU buildMenuBar() {
    HMENU menuBar = CreateMenu();

    HMENU fileMenu = CreatePopupMenu();
    AppendMenuW(fileMenu, MF_STRING, IDM_FILE_OPEN, L"&Open ROM...\tCtrl+O");
    AppendMenuW(fileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(fileMenu, MF_STRING, IDM_FILE_EXIT, L"E&xit");
    AppendMenuW(menuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), L"&File");

    HMENU emuMenu = CreatePopupMenu();
    AppendMenuW(emuMenu, MF_STRING, IDM_EMU_PAUSE, L"&Pause / Resume\tP");
    AppendMenuW(emuMenu, MF_STRING, IDM_EMU_RESET, L"&Reset\tCtrl+R");
    AppendMenuW(emuMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(emuMenu, MF_STRING, IDM_EMU_TURBO, L"&Turbo Speed (2x)");
    AppendMenuW(menuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(emuMenu), L"&Emulation");

    HMENU gfxMenu = CreatePopupMenu();
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_SCALE_1X, L"Window Size &1x (256x240)");
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_SCALE_2X, L"Window Size &2x (512x480)");
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_SCALE_3X, L"Window Size &3x (768x720)");
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_SCALE_4X, L"Window Size &4x (1024x960)");
    AppendMenuW(gfxMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_DOT_RENDERER, L"&Dot-Accurate Renderer");
    AppendMenuW(gfxMenu, MF_STRING, IDM_GFX_FULLSCREEN, L"&Fullscreen\tAlt+Enter");
    AppendMenuW(menuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(gfxMenu), L"&Graphics");

    HMENU audioMenu = CreatePopupMenu();
    AppendMenuW(audioMenu, MF_STRING, IDM_AUDIO_MUTE, L"&Mute\tM");
    AppendMenuW(audioMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(audioMenu, MF_STRING, IDM_AUDIO_VOL_100, L"Volume &100%");
    AppendMenuW(audioMenu, MF_STRING, IDM_AUDIO_VOL_75, L"Volume &75%");
    AppendMenuW(audioMenu, MF_STRING, IDM_AUDIO_VOL_50, L"Volume &50%");
    AppendMenuW(audioMenu, MF_STRING, IDM_AUDIO_VOL_25, L"Volume &25%");
    AppendMenuW(menuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(audioMenu), L"&Audio");

    HMENU debugMenu = CreatePopupMenu();
    AppendMenuW(debugMenu, MF_STRING, IDM_DEBUG_READER, L"Toggle PPU &Debug Viewer\tTab");
    AppendMenuW(debugMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(debugMenu, MF_STRING, IDM_DEBUG_OAM, L"View &OAM Sprites\t1");
    AppendMenuW(debugMenu, MF_STRING, IDM_DEBUG_VRAM, L"View &VRAM / CHR Banks\t2");
    AppendMenuW(menuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(debugMenu), L"&Debug");

    return menuBar;
}

void setControllerState(
    runamuck::NesBus& bus,
    std::uint8_t port,
    SDL_Gamepad* gamepad,
    bool keyboard) {
    using runamuck::ControllerButton;
    const auto pressed = [gamepad](SDL_GamepadButton button) {
        return gamepad && SDL_GetGamepadButton(gamepad, button);
    };
    const auto keyDown = [](int key) {
        return (GetAsyncKeyState(key) & 0x8000) != 0;
    };

    bus.setControllerButton(
        port, ControllerButton::a,
        pressed(SDL_GAMEPAD_BUTTON_SOUTH) || (keyboard && keyDown('Z')));
    bus.setControllerButton(
        port, ControllerButton::b,
        pressed(SDL_GAMEPAD_BUTTON_EAST) || (keyboard && keyDown('X')));
    bus.setControllerButton(
        port, ControllerButton::select,
        pressed(SDL_GAMEPAD_BUTTON_BACK) || (keyboard && keyDown(VK_RSHIFT)));
    bus.setControllerButton(
        port, ControllerButton::start,
        pressed(SDL_GAMEPAD_BUTTON_START) || (keyboard && keyDown(VK_RETURN)));
    bus.setControllerButton(
        port, ControllerButton::up,
        pressed(SDL_GAMEPAD_BUTTON_DPAD_UP) || (keyboard && keyDown(VK_UP)));
    bus.setControllerButton(
        port, ControllerButton::down,
        pressed(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || (keyboard && keyDown(VK_DOWN)));
    bus.setControllerButton(
        port, ControllerButton::left,
        pressed(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || (keyboard && keyDown(VK_LEFT)));
    bus.setControllerButton(
        port, ControllerButton::right,
        pressed(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || (keyboard && keyDown(VK_RIGHT)));
}

bool openGamepad(SDL_JoystickID id) {
    for (auto* gamepad : gamepads) {
        if (gamepad && SDL_GetGamepadID(gamepad) == id) {
            return true;
        }
    }

    for (auto& gamepad : gamepads) {
        if (!gamepad) {
            gamepad = SDL_OpenGamepad(id);
            if (!gamepad) {
                MessageBoxA(
                    windowHandle,
                    SDL_GetError(),
                    "Could not open game controller",
                    MB_OK | MB_ICONERROR);
                return false;
            }
            return true;
        }
    }
    return true;
}

void closeGamepad(SDL_JoystickID id) {
    for (auto& gamepad : gamepads) {
        if (gamepad && SDL_GetGamepadID(gamepad) == id) {
            SDL_CloseGamepad(gamepad);
            gamepad = nullptr;
            return;
        }
    }
}

void pollGamepads() {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            if (!openGamepad(event.gdevice.which)) {
                PostQuitMessage(1);
            }
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            closeGamepad(event.gdevice.which);
        }
    }
}

void createFramebuffer() {
    bitmapDc = CreateCompatibleDC(nullptr);

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = runamuck::Ppu::width;
    info.bmiHeader.biHeight = -runamuck::Ppu::height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    bitmap = CreateDIBSection(
        bitmapDc,
        &info,
        DIB_RGB_COLORS,
        reinterpret_cast<void**>(&pixels),
        nullptr,
        0);
    SelectObject(bitmapDc, bitmap);
}
    std::wstring hexByte(std::uint8_t value) {
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring text(2, L'0');
    text.at(0) = digits[(value >> 4) & 0x0f];
    text.at(1) = digits[value & 0x0f];
    return text;
}

std::wstring hexAddress(std::uint16_t value) {
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring text(4, L'0');
    for (int index = 3; index >= 0; --index) {
        text.at(static_cast<std::size_t>(index)) = digits[value & 0x0f];
        value >>= 4;
    }
    return text;
}

void drawDebugReader(HDC dc, const RECT& client) {
    HBRUSH background = CreateSolidBrush(RGB(12, 16, 24));
    FillRect(dc, &client, background);
    DeleteObject(background);

    if (!activeState || !activeState->ppu) {
        return;
    }
    auto* activePpu = activeState->ppu.get();

    HFONT font = CreateFontW(
        -16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, L"Consolas");
    HGDIOBJ previousFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(220, 232, 245));

    const auto writeLine = [dc](int x, int y, const std::wstring& line) {
        TextOutW(dc, x, y, line.c_str(), static_cast<int>(line.size()));
    };

    if (debugReaderOamView) {
        writeLine(24, 20, L"LIVE PPU OAM READER  |  64 entries, 4 bytes each");
        writeLine(24, 44, L"ID   Y   TILE ATTR  X");
        writeLine(390, 44, L"ID   Y   TILE ATTR  X");
        for (std::size_t row = 0; row < 32; ++row) {
            for (std::size_t column = 0; column < 2; ++column) {
                const std::size_t index = row + column * 32;
                const std::size_t base = index * 4;
                std::wstring line = hexByte(static_cast<std::uint8_t>(index));
                line += L"   ";
                line += hexByte(activePpu->debugOamByte(base));
                line += L"   ";
                line += hexByte(activePpu->debugOamByte(base + 1));
                line += L"   ";
                line += hexByte(activePpu->debugOamByte(base + 2));
                line += L"   ";
                line += hexByte(activePpu->debugOamByte(base + 3));
                writeLine(column == 0 ? 24 : 390, 68 + static_cast<int>(row) * 18, line);
            }
        }
        writeLine(24, 662, L"Tab: game view    2: VRAM view");
    } else {
        const std::uint16_t lastAddress = static_cast<std::uint16_t>(debugVramBase + 0xff);
        writeLine(24, 20, L"LIVE PPU VRAM READER  |  $" + hexAddress(debugVramBase) +
            L"-$" + hexAddress(lastAddress));

        const auto bank0 = activePpu->debugChrBank(0x0000);
        const auto bank1 = activePpu->debugChrBank(0x1000);
        std::wstring bankLine = L"CHR 4 KB windows: PPU $0000 -> ";
        bankLine += bank0 ? L"bank $" + hexByte(static_cast<std::uint8_t>(*bank0)) : L"unmapped";
        bankLine += L"    PPU $1000 -> ";
        bankLine += bank1 ? L"bank $" + hexByte(static_cast<std::uint8_t>(*bank1)) : L"unmapped";
        writeLine(24, 44, bankLine);

        const std::uint8_t control = activePpu->control();
        const std::wstring controlLine = L"PPUCTRL=$" + hexByte(control) +
            L"  background table=$" + hexAddress((control & 0x10u) ? 0x1000 : 0x0000) +
            L"  8x8 sprite table=$" + hexAddress((control & 0x08u) ? 0x1000 : 0x0000);
        writeLine(24, 68, controlLine);

        for (std::uint16_t row = 0; row < 16; ++row) {
            const std::uint16_t address = static_cast<std::uint16_t>(debugVramBase + row * 16);
            std::wstring line = L"$" + hexAddress(address) + L": ";
            for (std::uint16_t column = 0; column < 16; ++column) {
                const auto value = activePpu->debugPeekPpuMemory(
                    static_cast<std::uint16_t>(address + column));
                line += hexByte(value);
                line += L' ';
            }
            writeLine(24, 106 + static_cast<int>(row) * 28, line);
        }
        writeLine(24, 662, L"Tab: game view    1: OAM view    PgUp/PgDn: previous/next $0100 block");
    }

    SelectObject(dc, previousFont);
    DeleteObject(font);
}

void handleMenuCommand(UINT commandId) {
    if (!activeState) {
        return;
    }
    EmulatorState& state = *activeState;

    switch (commandId) {
    case IDM_FILE_OPEN:
        openRomDialog(state);
        break;
    case IDM_FILE_EXIT:
        PostQuitMessage(0);
        break;

    case IDM_EMU_PAUSE:
        state.paused = !state.paused;
        if (state.audioStream) {
            if (state.paused) {
                SDL_PauseAudioStreamDevice(state.audioStream);
            } else {
                SDL_ResumeAudioStreamDevice(state.audioStream);
            }
        }
        syncMenuCheckmarks(state);
        break;
    case IDM_EMU_RESET:
        resetEmulation(state);
        break;
    case IDM_EMU_TURBO:
        state.turbo = !state.turbo;
        syncMenuCheckmarks(state);
        break;

    case IDM_GFX_SCALE_1X:
        setWindowScale(state, 1);
        break;
    case IDM_GFX_SCALE_2X:
        setWindowScale(state, 2);
        break;
    case IDM_GFX_SCALE_3X:
        setWindowScale(state, 3);
        break;
    case IDM_GFX_SCALE_4X:
        setWindowScale(state, 4);
        break;
    case IDM_GFX_DOT_RENDERER:
        state.dotRendererEnabled = !state.dotRendererEnabled;
        if (state.ppu) {
            state.ppu->setDotRendererEnabled(state.dotRendererEnabled);
            if (state.scanlineTestMode) {
                renderScanlineTestFrame(*state.ppu);
                InvalidateRect(windowHandle, nullptr, FALSE);
            }
        }
        syncMenuCheckmarks(state);
        break;
    case IDM_GFX_FULLSCREEN:
        toggleFullscreen(state);
        break;

    case IDM_AUDIO_MUTE:
        state.muted = !state.muted;
        updateAudioGain(state);
        syncMenuCheckmarks(state);
        break;
    case IDM_AUDIO_VOL_100:
        state.volume = 1.0f;
        state.muted = false;
        updateAudioGain(state);
        syncMenuCheckmarks(state);
        break;
    case IDM_AUDIO_VOL_75:
        state.volume = 0.75f;
        state.muted = false;
        updateAudioGain(state);
        syncMenuCheckmarks(state);
        break;
    case IDM_AUDIO_VOL_50:
        state.volume = 0.50f;
        state.muted = false;
        updateAudioGain(state);
        syncMenuCheckmarks(state);
        break;
    case IDM_AUDIO_VOL_25:
        state.volume = 0.25f;
        state.muted = false;
        updateAudioGain(state);
        syncMenuCheckmarks(state);
        break;

    case IDM_DEBUG_READER:
        debugReaderVisible = !debugReaderVisible;
        syncMenuCheckmarks(state);
        InvalidateRect(windowHandle, nullptr, FALSE);
        break;
    case IDM_DEBUG_OAM:
        debugReaderVisible = true;
        debugReaderOamView = true;
        syncMenuCheckmarks(state);
        InvalidateRect(windowHandle, nullptr, FALSE);
        break;
    case IDM_DEBUG_VRAM:
        debugReaderVisible = true;
        debugReaderOamView = false;
        syncMenuCheckmarks(state);
        InvalidateRect(windowHandle, nullptr, FALSE);
        break;
    default:
        break;
    }
}

LRESULT CALLBACK windowProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_COMMAND) {
        handleMenuCommand(LOWORD(wParam));
        return 0;
    }
    if (message == WM_SYSKEYDOWN && wParam == VK_RETURN && (lParam & (1u << 29)) != 0) {
        handleMenuCommand(IDM_GFX_FULLSCREEN);
        return 0;
    }
    if (message == WM_KEYDOWN && (lParam & (1u << 30)) == 0) {
        const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrlDown && wParam == 'O') {
            handleMenuCommand(IDM_FILE_OPEN);
            return 0;
        }
        if (ctrlDown && wParam == 'R') {
            handleMenuCommand(IDM_EMU_RESET);
            return 0;
        }
        if (wParam == 'P') {
            handleMenuCommand(IDM_EMU_PAUSE);
            return 0;
        }
        if (wParam == 'M') {
            handleMenuCommand(IDM_AUDIO_MUTE);
            return 0;
        }
        if (wParam == VK_F1 || wParam == VK_TAB) {
            handleMenuCommand(IDM_DEBUG_READER);
            return 0;
        }
        if (debugReaderVisible && (wParam == VK_F2 || wParam == '1' || wParam == '2')) {
            debugReaderOamView = (wParam == '1') ? true : (wParam == '2' ? false : !debugReaderOamView);
            if (activeState) {
                syncMenuCheckmarks(*activeState);
            }
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        if (debugReaderVisible && !debugReaderOamView && wParam == VK_NEXT) {
            debugVramBase = static_cast<std::uint16_t>((debugVramBase + 0x0100) & 0x3f00);
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        if (debugReaderVisible && !debugReaderOamView && wParam == VK_PRIOR) {
            debugVramBase = static_cast<std::uint16_t>((debugVramBase - 0x0100) & 0x3f00);
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        if (debugReaderVisible && activeState && activeState->ppu) {
            drawDebugReader(dc, client);
        } else if (pixels && activeState && activeState->ppu) {
            const auto& framebuffer = activeState->ppu->framebuffer();
            for (std::size_t index = 0; index < framebuffer.size(); ++index) {
                pixels[index] = framebuffer[index];
            }
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchBlt(
                dc,
                0,
                0,
                client.right - client.left,
                client.bottom - client.top,
                  bitmapDc,
                0,
                0,
                runamuck::Ppu::width,
                runamuck::Ppu::height,
                SRCCOPY);
        } else {
            HBRUSH emptyBrush = CreateSolidBrush(RGB(18, 22, 30));
            FillRect(dc, &client, emptyBrush);
            DeleteObject(emptyBrush);
        }
        EndPaint(window, &paint);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int) {
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        MessageBoxA(nullptr, SDL_GetError(), "SDL initialization failed",
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    int gamepadCount = 0;
    SDL_JoystickID* gamepadIds = SDL_GetGamepads(&gamepadCount);
    if (!gamepadIds && gamepadCount > 0) {
        MessageBoxA(
            nullptr,
            SDL_GetError(),
            "Could not enumerate game controllers",
            MB_OK | MB_ICONERROR);
        SDL_Quit();
        return 1;
    }
    if (gamepadIds) {
        for (int i = 0; i < gamepadCount; ++i) {
            if (!openGamepad(gamepadIds[i])) {
                SDL_free(gamepadIds);
                SDL_Quit();
                return 1;
            }
        }
        SDL_free(gamepadIds);
    }

    EmulatorState state;
    activeState = &state;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path initialRomPath{};
    bool scanlineTestRequested = false;
    if (argv) {
        for (int argument = 1; argument < argc; ++argument) {
            if (std::wstring_view(argv[argument]) == L"--dot-renderer") {
                state.dotRendererEnabled = true;
            } else if (std::wstring_view(argv[argument]) == L"--scanline-test") {
                scanlineTestRequested = true;
            } else if (std::wstring_view(argv[argument]) == L"--trace-mmc1") {
                state.traceMmc1 = true;
            } else if (std::wstring_view(argv[argument]) == L"--trace-ppu-fetch") {
                state.tracePpuFetch = true;
            } else {
                initialRomPath = argv[argument];
            }
        }
        LocalFree(argv);
    }

    if (scanlineTestRequested && !initialRomPath.empty()) {
        MessageBoxA(
            nullptr,
            "--scanline-test cannot be combined with a ROM path.",
            "Invalid command line",
            MB_OK | MB_ICONERROR);
        for (auto* gamepad : gamepads) {
            if (gamepad) {
                SDL_CloseGamepad(gamepad);
            }
        }
        SDL_Quit();
        return 1;
    }

    SDL_AudioSpec audioSpec{};
    audioSpec.format = SDL_AUDIO_F32;
    audioSpec.channels = 1;
    audioSpec.freq = runamuck::Apu::sampleRate;
    state.audioStream = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &audioSpec,
        nullptr,
        nullptr);
    if (state.audioStream) {
        SDL_ResumeAudioStreamDevice(state.audioStream);
    }

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.lpszClassName = L"RunamuckVisualRunner";
    RegisterClassW(&windowClass);

    mainMenuBar = buildMenuBar();
    RECT bounds{0, 0, runamuck::Ppu::width * state.windowScale, runamuck::Ppu::height * state.windowScale};
    AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, TRUE);
    windowHandle = CreateWindowW(
        windowClass.lpszClassName,
        L"Runamuck NES Emulator",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        bounds.right - bounds.left,
        bounds.bottom - bounds.top,
        nullptr,
        mainMenuBar,
        instance,
        nullptr);
    if (!windowHandle) {
        return 1;
    }

    createFramebuffer();
    syncMenuCheckmarks(state);
    ShowWindow(windowHandle, SW_SHOWNORMAL);
    UpdateWindow(windowHandle);

    if (!initialRomPath.empty()) {
        loadRomIntoState(state, initialRomPath);
    }
    if (scanlineTestRequested) {
        try {
            startScanlineTest(state);
        } catch (const std::exception& error) {
            MessageBoxA(windowHandle, error.what(), "Could not start scanline test",
                        MB_OK | MB_ICONERROR);
            PostQuitMessage(1);
        }
    }

    MSG message{};
    auto fpsWindowStart = std::chrono::steady_clock::now();
    std::uint32_t framesInFpsWindow = 0;
    std::uint32_t loopFpsTenths = 0;
    double frameWorkMilliseconds = 0.0;

    while (message.message != WM_QUIT) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        pollGamepads();

        if (!state.romLoaded || state.paused) {
            std::wstring title;
            if (state.scanlineTestMode) {
                title = L"Runamuck - Scanline Pattern Test | ";
                title += state.dotRendererEnabled ? L"Dot renderer" : L"Scanline renderer";
            } else if (!state.romLoaded) {
                title = L"Runamuck NES Emulator - File -> Open ROM... (Ctrl+O)";
            } else {
                title = L"Runamuck NES Emulator - [PAUSED] " +
                    state.currentRomPath.filename().wstring();
            }
            SetWindowTextW(windowHandle, title.c_str());
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        setControllerState(state.bus, 0, gamepads.at(0), true);
        setControllerState(state.bus, 1, gamepads.at(1), false);

        const auto frameWorkStart = std::chrono::steady_clock::now();
        state.ppu->acknowledgeFrame();
        std::uint32_t cpuCycles = 0;

    while (!state.ppu->frameComplete() && cpuCycles < 30000) {
           const std::uint8_t stepCycles = state.cpu->step();
           const std::uint8_t dmcStall = state.apu->consumeDmcStallCycles();
           const std::uint32_t cycles = static_cast<std::uint32_t>(stepCycles) + dmcStall;
           if (dmcStall > 0) {
               state.ppu->clock(static_cast<std::uint32_t>(dmcStall) * 3u);
           }
            
        cpuCycles += cycles;
        for (std::uint32_t c = 0; c < cycles; ++c) {
            state.apu->clock();
            if (state.cartridge) {
                state.cartridge->clockCpuCycle();
                }
            }

            state.cpu->setIrqLine(
                state.apu->irqPending() ||
                (state.cartridge && state.cartridge->irqPending()));
        }  

        const auto audioSamples = state.apu->consumeSamples();
        if (state.audioStream && !audioSamples.empty()) {
            SDL_PutAudioStreamData(
                state.audioStream,
                audioSamples.data(),
                static_cast<int>(audioSamples.size() * sizeof(float)));
        }

        const auto frameWorkEnd = std::chrono::steady_clock::now();
        frameWorkMilliseconds = std::chrono::duration<double, std::milli>(
            frameWorkEnd - frameWorkStart).count();
        ++framesInFpsWindow;
        const double fpsWindowSeconds = std::chrono::duration<double>(
            frameWorkEnd - fpsWindowStart).count();
        if (fpsWindowSeconds >= 1.0) {
            loopFpsTenths = static_cast<std::uint32_t>(
                framesInFpsWindow * 10.0 / fpsWindowSeconds + 0.5);
            framesInFpsWindow = 0;
            fpsWindowStart = frameWorkEnd;
        }

        const auto frameWorkTenths = static_cast<std::uint32_t>(
            frameWorkMilliseconds * 10.0 + 0.5);

        const std::wstring diagnosticTitle =
            L"Runamuck - " + state.currentRomPath.filename().wstring() +
            L" | FPS: " + std::to_wstring(loopFpsTenths / 10) + L"." +
            std::to_wstring(loopFpsTenths % 10) +
            L" | Work: " + std::to_wstring(frameWorkTenths / 10) +
            L"." + std::to_wstring(frameWorkTenths % 10) + L" ms";
        SetWindowTextW(windowHandle, diagnosticTitle.c_str());

        InvalidateRect(windowHandle, nullptr, FALSE);

        if (state.audioStream) {
            const int targetBufferedBytes = state.turbo
                ? (runamuck::Apu::sampleRate / 60) * static_cast<int>(sizeof(float))
                : (runamuck::Apu::sampleRate / 20) * static_cast<int>(sizeof(float));
            while (SDL_GetAudioStreamQueued(state.audioStream) > targetBufferedBytes) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(state.turbo ? 8 : 16));
        }
    }

    if (state.audioStream) {
        SDL_DestroyAudioStream(state.audioStream);
    }
    DeleteObject(bitmap);
    DeleteDC(bitmapDc);
    for (auto* gamepad : gamepads) {
        if (gamepad) {
            SDL_CloseGamepad(gamepad);
        }
    }
    SDL_Quit();
    return 0;
}