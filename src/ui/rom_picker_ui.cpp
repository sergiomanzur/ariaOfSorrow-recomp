#include "ui/rom_picker_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <vector>

#include <SDL.h>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#include "config/config_system.hpp"
#include "platform/accessibility_deck.hpp"
#include "platform/rom_picker.hpp"
#include "ui/settings_rows.hpp"

namespace aria::ui {
namespace {

namespace fs = std::filesystem;
using aria::platform::NativePickerResult;
using aria::platform::NativePickerStatus;
using aria::platform::RomBrowserEntry;
using aria::platform::RomPicker;
using aria::platform::RomSearchRoot;

std::string LowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool HasArchiveExtension(const std::string& filename) {
    const std::string ext = LowerAscii(fs::path(filename).extension().string());
    return ext == ".zip" || ext == ".7z" || ext == ".rar" || ext == ".gz" || ext == ".xz";
}

void ApplyGothicTheme(ImGuiStyle& style, float uiScale) {
    ImGui::StyleColorsDark(&style);
    style.WindowRounding = 0.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 4.0f;
    style.ScrollbarRounding = 6.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.WindowPadding = ImVec2(18.0f, 16.0f);
    style.FramePadding = ImVec2(10.0f, 7.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ScrollbarSize = 18.0f;
#if defined(__ANDROID__)
    style.TouchExtraPadding = ImVec2(6.0f, 6.0f);
    style.ScrollbarSize = 26.0f;
#endif

    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg]         = ImVec4(0.055f, 0.059f, 0.086f, 1.00f);
    c[ImGuiCol_ChildBg]          = ImVec4(0.082f, 0.086f, 0.125f, 1.00f);
    c[ImGuiCol_PopupBg]          = ImVec4(0.085f, 0.090f, 0.135f, 0.98f);
    c[ImGuiCol_Border]           = ImVec4(0.28f,  0.22f,  0.26f,  0.90f);
    c[ImGuiCol_FrameBg]          = ImVec4(0.115f, 0.120f, 0.175f, 1.00f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(0.17f,  0.16f,  0.24f,  1.00f);
    c[ImGuiCol_FrameBgActive]    = ImVec4(0.24f,  0.17f,  0.22f,  1.00f);
    c[ImGuiCol_Button]           = ImVec4(0.165f, 0.165f, 0.235f, 1.00f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(0.27f,  0.22f,  0.30f,  1.00f);
    c[ImGuiCol_ButtonActive]     = ImVec4(0.55f,  0.16f,  0.20f,  1.00f);
    c[ImGuiCol_Header]           = ImVec4(0.26f,  0.16f,  0.22f,  0.95f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.36f,  0.19f,  0.25f,  1.00f);
    c[ImGuiCol_HeaderActive]     = ImVec4(0.58f,  0.18f,  0.22f,  1.00f);
    c[ImGuiCol_CheckMark]        = ImVec4(0.89f,  0.73f,  0.36f,  1.00f);
    c[ImGuiCol_Text]             = ImVec4(0.95f,  0.94f,  0.92f,  1.00f);
    c[ImGuiCol_TextDisabled]     = ImVec4(0.60f,  0.61f,  0.68f,  1.00f);
    c[ImGuiCol_Separator]        = ImVec4(0.28f,  0.22f,  0.26f,  0.75f);
    c[ImGuiCol_ScrollbarBg]      = ImVec4(0.06f,  0.06f,  0.09f,  0.90f);
    c[ImGuiCol_ScrollbarGrab]    = ImVec4(0.34f,  0.24f,  0.29f,  0.90f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.50f, 0.28f, 0.34f, 1.00f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.66f, 0.22f, 0.26f, 1.00f);
#if defined(IMGUI_VERSION_NUM) && IMGUI_VERSION_NUM >= 19140
    c[ImGuiCol_NavCursor]        = ImVec4(0.92f,  0.76f,  0.34f,  1.00f);
#else
    c[ImGuiCol_NavHighlight]     = ImVec4(0.92f,  0.76f,  0.34f,  1.00f);
#endif

    style.ScaleAllSizes(uiScale);
}

struct InGameRomPickerState {
    bool waitingAsync = false;
    bool lastIsError = false;
    std::string statusMessage;
};

InGameRomPickerState& GetInGameState() {
    static InGameRomPickerState s;
    return s;
}

void ApplyInGamePickedResult(const NativePickerResult& res, const fs::path& storageDir) {
    auto& st = GetInGameState();
    st.waitingAsync = false;

    if (res.status == NativePickerStatus::Cancelled) {
        st.lastIsError = false;
        st.statusMessage = "ROM selection cancelled.";
        return;
    }
    if (res.status == NativePickerStatus::Unavailable) {
        st.lastIsError = true;
        st.statusMessage = "No native file picker available. Use 'Prompt ROM Picker on Next Launch' to use the built-in browser.";
        return;
    }
    if (res.status == NativePickerStatus::Error) {
        st.lastIsError = true;
        st.statusMessage = res.errorMessage.empty() ? "Failed to pick ROM file." : res.errorMessage;
        return;
    }
    if (res.status != NativePickerStatus::Selected || res.path.empty()) {
        return;
    }

    const std::string displayName = res.displayName.empty()
        ? fs::path(res.path).filename().string()
        : res.displayName;

    const auto val = aria::core::RomValidator::ValidateFile(res.path);
    if (!val.isValid) {
        RomPicker::CleanupTemporaryImport(res.path, res.isTemporaryImport);
        st.lastIsError = true;
        st.statusMessage = FormatRomValidationFeedback(displayName, val);
        return;
    }

    std::string finalPath;
    std::string finalizeErr;
    if (!RomPicker::FinalizePickedRom(res.path, res.isTemporaryImport, storageDir, finalPath, finalizeErr)) {
        RomPicker::CleanupTemporaryImport(res.path, res.isTemporaryImport);
        st.lastIsError = true;
        st.statusMessage = finalizeErr;
        return;
    }

    aria::config::ConfigSystem::Get().GetConfig().paths.romPath = finalPath;
    aria::ui::SaveAndPushConfig();
    st.lastIsError = false;
    st.statusMessage = "Verified USA ROM saved (" + fs::path(finalPath).filename().string() +
                       "). Restart AriaRecomp to boot it.";
}

} // namespace

std::string FormatRomValidationFeedback(const std::string& displayName,
                                        const aria::core::RomValidationResult& validation) {
    const std::string label = displayName.empty() ? "Selected file" : ("'" + displayName + "'");
    if (validation.isValid) {
        return label + " verified as Castlevania: Aria of Sorrow (USA v1.0).";
    }

    std::ostringstream ss;
    if (HasArchiveExtension(displayName)) {
        ss << label << " appears to be a compressed archive. "
           << "Please unzip/extract the 8 MB .gba ROM file first and select the .gba file.";
        return ss.str();
    }

    if (validation.gameCode == "A2CP") {
        ss << label << " is the European release (game code A2CP). "
           << "AriaRecomp requires the USA v1.0 ROM (game code A2CE, SHA-1 "
           << aria::core::RomValidator::USA_SHA1 << ").";
        return ss.str();
    }
    if (validation.gameCode == "A2CJ") {
        ss << label << " is the Japanese release (game code A2CJ). "
           << "AriaRecomp requires the USA v1.0 ROM (game code A2CE, SHA-1 "
           << aria::core::RomValidator::USA_SHA1 << ").";
        return ss.str();
    }

    if (validation.sizeBytes == 0) {
        ss << validation.errorMessage;
        return ss.str();
    }

    ss << label << " is not a matching Castlevania: Aria of Sorrow (USA v1.0) ROM.";
    if (!validation.title.empty() || !validation.gameCode.empty()) {
        ss << "\nDetected GBA header: "
           << (validation.title.empty() ? "(unknown)" : validation.title);
        if (!validation.gameCode.empty()) {
            ss << " [" << validation.gameCode << "]";
        }
    }
    ss << "\nSize: " << RomPicker::FormatByteSize(validation.sizeBytes)
       << " (expected " << RomPicker::FormatByteSize(aria::core::RomValidator::EXPECTED_ROM_SIZE) << ")";
    if (!validation.sha1.empty()) {
        ss << "\nSHA-1: " << validation.sha1
           << "\nExpected: " << aria::core::RomValidator::USA_SHA1;
    }
    return ss.str();
}

bool TriggerInGameRomPicker(const fs::path& storageDir) {
    auto& st = GetInGameState();
    if (st.waitingAsync) return false;

    const fs::path staging = storageDir / RomPicker::kAndroidStagingName;
    if (RomPicker::UsesAsyncNativePicker()) {
        std::string err;
        if (RomPicker::StartAsyncNativePicker(staging, &err)) {
            st.waitingAsync = true;
            st.lastIsError = false;
            st.statusMessage = "Waiting for Android file picker...";
            return true;
        }
        st.lastIsError = true;
        st.statusMessage = err.empty() ? "Could not open Android file picker." : err;
        return false;
    }

    const auto res = RomPicker::PickRomNativeBlocking(
        "Select Castlevania: Aria of Sorrow (USA) GBA ROM", storageDir, staging);
    ApplyInGamePickedResult(res, storageDir);
    return !st.lastIsError;
}

void PollInGameRomPicker(const fs::path& storageDir) {
    auto& st = GetInGameState();
    if (!st.waitingAsync) return;

    const auto res = RomPicker::PollAsyncNativePicker();
    if (res.status == NativePickerStatus::InProgress) {
        st.statusMessage = "Waiting for Android file picker...";
        return;
    }
    if (res.status == NativePickerStatus::Importing) {
        st.statusMessage = "Importing selected ROM into app storage...";
        return;
    }
    if (res.status == NativePickerStatus::Idle) {
        st.waitingAsync = false;
        return;
    }
    ApplyInGamePickedResult(res, storageDir);
}

bool IsInGameRomPickerBusy() {
    return GetInGameState().waitingAsync;
}

std::string GetInGameRomPickerStatusMessage() {
    return GetInGameState().statusMessage;
}

bool InGameRomPickerStatusIsError() {
    return GetInGameState().lastIsError;
}

RomPickerUiResult RunInteractiveRomPickerWindow(const RomPickerUiOptions& options) {
    RomPickerUiResult out;

    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
            std::cerr << "[WARN] ROM Picker UI: SDL_InitSubSystem(VIDEO) failed: "
                      << SDL_GetError() << "\n";
            out.uiUnavailable = true;
            return out;
        }
    }
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER) == 0) {
        (void)SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    }

    const auto deckInfo = aria::platform::AccessibilityAndDeck::DetectSteamDeck(960, 640);
    Uint32 winFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    int winW = 900;
    int winH = 600;
#if defined(__ANDROID__)
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    winFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_BORDERLESS;
#else
    if (deckInfo.isSteamDeck) {
        winFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP;
        winW = 1280;
        winH = 800;
    }
#endif

    const std::string title = "AriaRecomp" +
        (options.versionString.empty() ? std::string() : (" v" + options.versionString)) +
        " — Select Castlevania: Aria of Sorrow (USA) ROM";

    SDL_Window* window = SDL_CreateWindow(
        title.c_str(),
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        winW, winH,
        winFlags);
    if (!window) {
        std::cerr << "[WARN] ROM Picker UI: SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        out.uiUnavailable = true;
        return out;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    }
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer) {
        std::cerr << "[WARN] ROM Picker UI: SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        out.uiUnavailable = true;
        return out;
    }

    // Open any connected gamepads so Steam Deck / Xbox / DualSense / Android
    // controllers can drive the picker immediately.
    std::vector<SDL_GameController*> openPads;
    auto openControllerIndex = [&](int joyIndex) {
        if (SDL_IsGameController(joyIndex)) {
            if (SDL_GameController* pad = SDL_GameControllerOpen(joyIndex)) {
                openPads.push_back(pad);
            }
        }
    };
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        openControllerIndex(i);
    }

    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

    int drawW = 0, drawH = 0;
    SDL_GetRendererOutputSize(renderer, &drawW, &drawH);
    float uiScale = 1.0f;
#if defined(__ANDROID__)
    io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
    if (drawW > 0 && drawH > 0) {
        uiScale = std::clamp(std::min(drawW / 860.0f, drawH / 520.0f), 1.35f, 2.5f);
    } else {
        uiScale = 1.75f;
    }
    io.FontGlobalScale = uiScale;
#else
    if (deckInfo.isSteamDeck) {
        uiScale = 1.25f;
        io.FontGlobalScale = 1.25f;
    } else {
        int logicalW = 0, logicalH = 0;
        SDL_GetWindowSize(window, &logicalW, &logicalH);
        if (logicalW > 0 && drawW > logicalW) {
            // HiDPI framebuffer scaling handled by ImGui DisplayFramebufferScale,
            // keep logical scale comfortable.
            uiScale = 1.05f;
        }
        io.FontGlobalScale = 1.10f;
    }
#endif
    ApplyGothicTheme(ImGui::GetStyle(), uiScale);

    if (!ImGui_ImplSDL2_InitForSDLRenderer(window, renderer) ||
        !ImGui_ImplSDLRenderer2_Init(renderer)) {
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext(ctx);
        for (SDL_GameController* pad : openPads) SDL_GameControllerClose(pad);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        out.uiUnavailable = true;
        return out;
    }

    const fs::path storageDir = options.exeDir.empty() ? fs::current_path() : options.exeDir;
    const fs::path stagingPath = storageDir / RomPicker::kAndroidStagingName;
    const std::vector<RomSearchRoot> quickRoots = RomPicker::GetQuickAccessRoots(storageDir);
    const bool nativeAvailable = RomPicker::IsNativeFilePickerAvailable();
    const bool usesAsyncNative = RomPicker::UsesAsyncNativePicker();

    bool showBrowser = RomPicker::PreferInAppFileBrowser();
    bool showAllFiles = false;
    bool browserDirty = true;
    bool asyncPickerActive = false;
    bool appBackgrounded = false;
    bool done = false;

    fs::path currentDir = options.initialDir;
    {
        std::error_code ec;
        if (currentDir.empty() || !fs::is_directory(currentDir, ec) || ec) {
            if (!quickRoots.empty()) {
                currentDir = quickRoots.front().path;
            } else {
                currentDir = storageDir;
            }
        }
    }

    char dirInput[1024] = {};
    char manualPath[1024] = {};
    std::snprintf(dirInput, sizeof(dirInput), "%s", currentDir.string().c_str());
    if (!options.initialPath.empty()) {
        std::snprintf(manualPath, sizeof(manualPath), "%s", options.initialPath.c_str());
    }

    std::vector<RomBrowserEntry> entries;
    std::string browserError;
    int selectedEntryIdx = -1;

    std::string statusBanner = options.initialNotice;
    bool statusIsError = false;
    bool statusIsBusy = false;

    auto setStatus = [&](const std::string& msg, bool isErr, bool isBusy = false) {
        statusBanner = msg;
        statusIsError = isErr;
        statusIsBusy = isBusy;
    };

    auto navigateToDir = [&](const fs::path& target) {
        std::error_code ec;
        if (!fs::exists(target, ec) || ec || !fs::is_directory(target, ec) || ec) {
            browserError = "Cannot open folder: " + target.string();
            return;
        }
        fs::path norm = fs::weakly_canonical(target, ec);
        currentDir = ec ? target : norm;
        std::snprintf(dirInput, sizeof(dirInput), "%s", currentDir.string().c_str());
        selectedEntryIdx = -1;
        browserDirty = true;
    };

    auto refreshBrowser = [&]() {
        entries = RomPicker::ListDirectoryEntries(currentDir, showAllFiles, &browserError);
        selectedEntryIdx = -1;
        browserDirty = false;
    };

    auto evaluateCandidate = [&](const std::string& path,
                                 const std::string& displayName,
                                 bool isTemporaryImport) -> bool {
        if (path.empty()) {
            setStatus("Please choose a .gba ROM file.", true);
            return false;
        }
        const std::string name = displayName.empty() ? fs::path(path).filename().string() : displayName;
        const auto validation = aria::core::RomValidator::ValidateFile(path);
        if (!validation.isValid) {
            RomPicker::CleanupTemporaryImport(path, isTemporaryImport);
            setStatus(FormatRomValidationFeedback(name, validation), true);
            return false;
        }

        std::string finalPath;
        std::string finalizeErr;
        if (!RomPicker::FinalizePickedRom(path, isTemporaryImport, storageDir, finalPath, finalizeErr)) {
            RomPicker::CleanupTemporaryImport(path, isTemporaryImport);
            setStatus(finalizeErr, true);
            return false;
        }

        out.selected = true;
        out.cancelled = false;
        out.romPath = finalPath;
        out.validation = validation;
        done = true;
        return true;
    };

    auto triggerBrowse = [&]() {
        if (asyncPickerActive) return;
        if (usesAsyncNative) {
            std::string startErr;
            if (RomPicker::StartAsyncNativePicker(stagingPath, &startErr)) {
                asyncPickerActive = true;
                setStatus("Opening Android file picker... Select your Castlevania: Aria of Sorrow (USA) .gba ROM.", false, true);
            } else {
                showBrowser = true;
                setStatus(startErr.empty()
                              ? "Android file picker unavailable. Use the built-in browser below."
                              : startErr,
                          true);
            }
            return;
        }

        const NativePickerResult picked = RomPicker::PickRomNativeBlocking(
            "Select Castlevania: Aria of Sorrow (USA) GBA ROM",
            currentDir,
            stagingPath);
        if (picked.status == NativePickerStatus::Selected) {
            std::snprintf(manualPath, sizeof(manualPath), "%s", picked.path.c_str());
            evaluateCandidate(picked.path, picked.displayName, picked.isTemporaryImport);
        } else if (picked.status == NativePickerStatus::Cancelled) {
            setStatus("File selection cancelled. Choose a ROM or click Exit.", false);
        } else if (picked.status == NativePickerStatus::Unavailable) {
            showBrowser = true;
            setStatus("No desktop file dialog service detected. Use the built-in file browser below.", false);
        } else if (picked.status == NativePickerStatus::Error) {
            showBrowser = true;
            setStatus(picked.errorMessage.empty()
                          ? "Native file dialog failed. Use the built-in browser below."
                          : picked.errorMessage,
                      true);
        }
    };

    auto scanCommonFolders = [&]() {
        const auto candidates = RomPicker::AutoDiscoverRomCandidates(storageDir);
        if (candidates.empty()) {
            setStatus("No matching 8 MB .gba ROM found automatically in standard folders. Use Browse or the Built-in Browser.", false);
            return;
        }
        std::string lastFailure;
        for (const auto& cand : candidates) {
            const auto val = aria::core::RomValidator::ValidateFile(cand.string());
            if (val.isValid) {
                evaluateCandidate(cand.string(), cand.filename().string(), false);
                return;
            }
            lastFailure = FormatRomValidationFeedback(cand.filename().string(), val);
        }
        setStatus(lastFailure.empty()
                      ? "Scanned standard folders, but none matched USA v1.0 SHA-1."
                      : lastFailure,
                  true);
    };

    // Enable drag-and-drop on desktop platforms.
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);

    while (!done) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);

            if (ev.type == SDL_QUIT) {
                out.cancelled = true;
                done = true;
            } else if (ev.type == SDL_APP_WILLENTERBACKGROUND || ev.type == SDL_APP_DIDENTERBACKGROUND) {
                appBackgrounded = true;
            } else if (ev.type == SDL_APP_WILLENTERFOREGROUND || ev.type == SDL_APP_DIDENTERFOREGROUND) {
                appBackgrounded = false;
            } else if (ev.type == SDL_RENDER_DEVICE_RESET || ev.type == SDL_RENDER_TARGETS_RESET) {
                ImGui_ImplSDLRenderer2_DestroyDeviceObjects();
                ImGui_ImplSDLRenderer2_CreateDeviceObjects();
            } else if (ev.type == SDL_DROPFILE && ev.drop.file) {
                const std::string dropped = ev.drop.file;
                SDL_free(ev.drop.file);
                std::snprintf(manualPath, sizeof(manualPath), "%s", dropped.c_str());
                evaluateCandidate(dropped, fs::path(dropped).filename().string(), false);
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                openControllerIndex(ev.cdevice.which);
            } else if (ev.type == SDL_KEYDOWN) {
                if (ev.key.keysym.scancode == SDL_SCANCODE_AC_BACK ||
                    ev.key.keysym.sym == SDLK_AC_BACK) {
                    if (showBrowser) {
                        const fs::path parent = currentDir.parent_path();
                        if (!parent.empty() && parent != currentDir) {
                            navigateToDir(parent);
                        } else {
                            showBrowser = false;
                        }
                    } else {
                        out.cancelled = true;
                        done = true;
                    }
                } else if (ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE && !io.WantTextInput) {
                    out.cancelled = true;
                    done = true;
                }
            }
        }

        if (asyncPickerActive) {
            const NativePickerResult polled = RomPicker::PollAsyncNativePicker();
            if (polled.status == NativePickerStatus::InProgress) {
                setStatus("Waiting for Android file picker...", false, true);
            } else if (polled.status == NativePickerStatus::Importing) {
                setStatus("Importing selected ROM into private app storage...", false, true);
            } else if (polled.status == NativePickerStatus::Selected) {
                asyncPickerActive = false;
                std::snprintf(manualPath, sizeof(manualPath), "%s", polled.path.c_str());
                evaluateCandidate(polled.path, polled.displayName, polled.isTemporaryImport);
            } else if (polled.status == NativePickerStatus::Cancelled) {
                asyncPickerActive = false;
                setStatus("ROM selection cancelled. Tap 'Browse Device Files' to try again.", false);
            } else if (polled.status == NativePickerStatus::Unavailable) {
                asyncPickerActive = false;
                showBrowser = true;
                setStatus("Android system file picker unavailable on this device. Use the built-in browser below.", true);
            } else if (polled.status == NativePickerStatus::Error) {
                asyncPickerActive = false;
                setStatus(polled.errorMessage.empty()
                              ? "Failed to import selected ROM file."
                              : polled.errorMessage,
                          true);
            } else if (polled.status == NativePickerStatus::Idle) {
                asyncPickerActive = false;
            }
        }

        if (done) break;
        if (appBackgrounded) {
            SDL_Delay(50);
            continue;
        }

        if (showBrowser && browserDirty) {
            refreshBrowser();
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        const ImVec2 displaySize = io.DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(displaySize, ImGuiCond_Always);
        const ImGuiWindowFlags rootFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoBringToFrontOnFocus;

        if (ImGui::Begin("##AriaRomPickerRoot", nullptr, rootFlags)) {
            const float btnHeight = 36.0f * uiScale;

            // ---- Title & ROM Requirements Header ----------------------------
            ImGui::TextColored(ImVec4(0.92f, 0.76f, 0.36f, 1.0f),
                               "ARIARECOMP — SELECT GBA ROM");
            ImGui::TextColored(ImVec4(0.84f, 0.84f, 0.88f, 1.0f),
                               "Castlevania: Aria of Sorrow (USA v1.0)  |  8 MB (.gba)  |  SHA-1: %s",
                               aria::core::RomValidator::USA_SHA1);
            ImGui::TextWrapped(
                "Supply your own legally dumped USA Game Boy Advance ROM. "
                "Your ROM is verified cryptographically once and remembered for future launches.");
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Status / Error / Busy Banner -------------------------------
            if (!statusBanner.empty()) {
                const ImVec4 borderCol = statusIsError
                    ? ImVec4(0.92f, 0.30f, 0.30f, 1.0f)
                    : (statusIsBusy ? ImVec4(0.92f, 0.76f, 0.34f, 1.0f)
                                    : ImVec4(0.36f, 0.72f, 0.92f, 0.95f));
                const ImVec4 bgCol = statusIsError
                    ? ImVec4(0.24f, 0.07f, 0.08f, 0.95f)
                    : (statusIsBusy ? ImVec4(0.20f, 0.16f, 0.06f, 0.95f)
                                    : ImVec4(0.08f, 0.14f, 0.22f, 0.95f));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, bgCol);
                ImGui::PushStyleColor(ImGuiCol_Border, borderCol);
                if (ImGui::BeginChild("##RomPickerStatus", ImVec2(-1.0f, 0.0f),
                                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
                    ImGui::PushStyleColor(ImGuiCol_Text, statusIsError
                                              ? ImVec4(1.0f, 0.82f, 0.82f, 1.0f)
                                              : ImVec4(0.96f, 0.95f, 0.90f, 1.0f));
                    ImGui::TextWrapped("%s", statusBanner.c_str());
                    ImGui::PopStyleColor();
                }
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
                ImGui::Spacing();
            }

            // ---- Primary Action Buttons -------------------------------------
            ImGui::BeginDisabled(asyncPickerActive);
            if (nativeAvailable) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.15f, 0.19f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.76f, 0.20f, 0.24f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.86f, 0.24f, 0.28f, 1.0f));
#if defined(__ANDROID__)
                const char* browseLabel = "Browse Device Files...";
#else
                const char* browseLabel = "Browse for ROM...";
#endif
                if (ImGui::Button(browseLabel, ImVec2(220.0f * uiScale, btnHeight))) {
                    triggerBrowse();
                }
                ImGui::PopStyleColor(3);
                ImGui::SameLine();
            }

            if (ImGui::Button(showBrowser ? "Hide Built-in Browser" : "Built-in Browser",
                              ImVec2(190.0f * uiScale, btnHeight))) {
                showBrowser = !showBrowser;
                if (showBrowser) browserDirty = true;
            }
            ImGui::SameLine();

            if (ImGui::Button("Scan Folders", ImVec2(140.0f * uiScale, btnHeight))) {
                scanCommonFolders();
            }
            ImGui::SameLine();

            if (ImGui::Button("Exit", ImVec2(95.0f * uiScale, btnHeight))) {
                out.cancelled = true;
                done = true;
            }
            ImGui::EndDisabled();

            ImGui::Spacing();
#if defined(__ANDROID__)
            ImGui::TextColored(ImVec4(0.68f, 0.72f, 0.82f, 1.0f),
                               "Tip: Tap 'Browse Device Files...' to pick your .gba ROM from Downloads or SD card.");
#else
            ImGui::TextColored(ImVec4(0.68f, 0.72f, 0.82f, 1.0f),
                               "Tip: Drag & drop your .gba ROM onto this window, click Browse, or use the Built-in Browser (gamepad friendly).");
#endif
            ImGui::Spacing();

            // Reserve space for the bottom manual path bar
            const float footerHeight = 52.0f * uiScale;
            const float availH = std::max(120.0f, ImGui::GetContentRegionAvail().y - footerHeight);

            // ---- Built-in Cross-Platform File Browser -----------------------
            if (showBrowser) {
                if (ImGui::BeginChild("##BuiltinRomBrowser", ImVec2(-1.0f, availH),
                                      ImGuiChildFlags_Borders)) {
                    // Quick-access root chips
                    if (!quickRoots.empty()) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextDisabled("Places:");
                        for (size_t i = 0; i < quickRoots.size(); ++i) {
                            ImGui::SameLine();
                            // Wrap if near right edge
                            if (i > 0 && ImGui::GetContentRegionAvail().x < 100.0f * uiScale) {
                                ImGui::NewLine();
                            }
                            const std::string btnId = quickRoots[i].label + "##root" + std::to_string(i);
                            if (ImGui::SmallButton(btnId.c_str())) {
                                navigateToDir(quickRoots[i].path);
                            }
                        }
                    }

                    // Folder bar: Up + editable path + Show all files
                    if (ImGui::Button("Up")) {
                        const fs::path parent = currentDir.parent_path();
                        if (!parent.empty() && parent != currentDir) {
                            navigateToDir(parent);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Refresh")) {
                        browserDirty = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Checkbox("All files", &showAllFiles)) {
                        browserDirty = true;
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(-1.0f);
                    if (ImGui::InputText("##DirInput", dirInput, sizeof(dirInput),
                                         ImGuiInputTextFlags_EnterReturnsTrue)) {
                        navigateToDir(fs::path(dirInput));
                    }

                    if (!browserError.empty()) {
                        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s", browserError.c_str());
                    }

                    const float actionBarH = 38.0f * uiScale;
                    const float listH = std::max(70.0f, ImGui::GetContentRegionAvail().y - actionBarH);
                    if (ImGui::BeginChild("##FileList", ImVec2(-1.0f, listH), ImGuiChildFlags_Borders)) {
                        if (entries.empty()) {
                            ImGui::TextDisabled("No folders or .gba files found in this directory.");
                        }
                        for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
                            const auto& e = entries[static_cast<size_t>(i)];
                            std::string rowLabel;
                            if (e.isDirectory) {
                                rowLabel = "[DIR]  " + e.name + "##row" + std::to_string(i);
                            } else {
                                rowLabel = "       " + e.name + "   (" +
                                           RomPicker::FormatByteSize(e.sizeBytes) + ")##row" + std::to_string(i);
                            }
                            const bool isSel = (i == selectedEntryIdx);
                            const bool highlightMatch =
                                !e.isDirectory && e.sizeBytes == aria::core::RomValidator::EXPECTED_ROM_SIZE;
                            if (highlightMatch) {
                                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.48f, 0.94f, 0.62f, 1.0f));
                            } else if (e.isDirectory) {
                                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.82f, 0.48f, 1.0f));
                            }

                            const bool clicked = ImGui::Selectable(
                                rowLabel.c_str(), isSel,
                                ImGuiSelectableFlags_AllowDoubleClick,
                                ImVec2(0.0f, 24.0f * uiScale));

                            if (highlightMatch || e.isDirectory) {
                                ImGui::PopStyleColor();
                            }

                            if (clicked) {
                                selectedEntryIdx = i;
                                if (!e.isDirectory) {
                                    std::snprintf(manualPath, sizeof(manualPath), "%s",
                                                  e.path.string().c_str());
                                }
                                const bool doubleClicked = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
#if defined(__ANDROID__)
                                // Single tap enters directories immediately on touchscreen.
                                if (e.isDirectory) {
                                    navigateToDir(e.path);
                                    break;
                                }
#endif
                                if (doubleClicked) {
                                    if (e.isDirectory) {
                                        navigateToDir(e.path);
                                        break;
                                    } else {
                                        evaluateCandidate(e.path.string(), e.name, false);
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    ImGui::EndChild();

                    // Selected item action button (keyboard/gamepad/touch friendly)
                    const bool hasSelection =
                        selectedEntryIdx >= 0 && selectedEntryIdx < static_cast<int>(entries.size());
                    ImGui::BeginDisabled(!hasSelection || asyncPickerActive);
                    const char* openBtnText =
                        (hasSelection && entries[static_cast<size_t>(selectedEntryIdx)].isDirectory)
                            ? "Open Folder"
                            : "Verify & Launch Selected ROM";
                    if (ImGui::Button(openBtnText, ImVec2(-1.0f, 30.0f * uiScale)) && hasSelection) {
                        const auto& sel = entries[static_cast<size_t>(selectedEntryIdx)];
                        if (sel.isDirectory) {
                            navigateToDir(sel.path);
                        } else {
                            evaluateCandidate(sel.path.string(), sel.name, false);
                        }
                    }
                    ImGui::EndDisabled();
                }
                ImGui::EndChild();
            } else {
                // Spacious welcome card when built-in browser is collapsed
                if (ImGui::BeginChild("##WelcomeCard", ImVec2(-1.0f, availH), ImGuiChildFlags_Borders)) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.92f, 0.76f, 0.36f, 1.0f), "Expected ROM Details");
                    ImGui::BulletText("Title:     Castlevania: Aria of Sorrow (USA)");
                    ImGui::BulletText("Game Code: A2CE  |  Exact Size: 8,388,608 bytes (8.00 MB)");
                    ImGui::BulletText("SHA-1:     %s", aria::core::RomValidator::USA_SHA1);
                    ImGui::BulletText("MD5:       %s", aria::core::RomValidator::USA_MD5);
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.75f, 0.85f, 0.96f, 1.0f), "How to Select Your ROM:");
#if defined(__ANDROID__)
                    ImGui::BulletText("Tap 'Browse Device Files...' to pick your .gba file via Android's system file picker.");
                    ImGui::BulletText("Works with Downloads, internal storage, SD card, and cloud providers (Android 8-15+).");
                    ImGui::BulletText("Alternatively, tap 'Built-in Browser' to browse storage folders directly.");
#else
                    ImGui::BulletText("Click 'Browse for ROM...' to open your system's native file dialog.");
                    ImGui::BulletText("Or drag and drop your .gba ROM file directly onto this window.");
                    ImGui::BulletText("Or click 'Built-in Browser' for full keyboard/gamepad navigation.");
#endif
                }
                ImGui::EndChild();
            }

            // ---- Bottom Manual Path Entry -----------------------------------
            ImGui::Spacing();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("ROM Path:");
            ImGui::SameLine();
            const float launchBtnW = 150.0f * uiScale;
            ImGui::SetNextItemWidth(std::max(120.0f, ImGui::GetContentRegionAvail().x - launchBtnW - 12.0f));
            const bool enterPath = ImGui::InputTextWithHint(
                "##ManualRomPath",
                "Path to Castlevania - Aria of Sorrow (USA).gba",
                manualPath, sizeof(manualPath),
                ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            ImGui::BeginDisabled(asyncPickerActive || manualPath[0] == '\0');
            if (ImGui::Button("Verify & Launch", ImVec2(launchBtnW, 0.0f)) || enterPath) {
                if (manualPath[0] != '\0') {
                    evaluateCandidate(manualPath, fs::path(manualPath).filename().string(), false);
                }
            }
            ImGui::EndDisabled();
        }
        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 14, 15, 22, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    if (asyncPickerActive) {
        RomPicker::ResetAsyncNativePicker();
    }

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext(ctx);
    for (SDL_GameController* pad : openPads) {
        SDL_GameControllerClose(pad);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);

    return out;
}

} // namespace aria::ui
