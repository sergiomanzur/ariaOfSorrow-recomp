#include "platform/rom_picker.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <unordered_set>

#include "core/rom_validator.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#elif defined(__ANDROID__)
#include <SDL_messagebox.h>
#include <SDL_system.h>
#include <android/log.h>
#include <jni.h>
#elif defined(__APPLE__)
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#elif defined(__linux__)
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace aria::platform {
namespace {

namespace fs = std::filesystem;

std::string LowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool EnvTruthy(const char* name) {
    const char* val = std::getenv(name);
    if (!val || !*val) return false;
    const std::string lower = LowerAscii(val);
    return lower != "0" && lower != "false" && lower != "off" && lower != "no";
}

void AddRootIfUnique(std::vector<RomSearchRoot>& roots,
                     std::unordered_set<std::string>& seen,
                     const std::string& label,
                     const fs::path& dir,
                     bool requireExists = true) {
    if (dir.empty()) return;
    std::error_code ec;
    if (requireExists && (!fs::exists(dir, ec) || ec || !fs::is_directory(dir, ec) || ec)) {
        return;
    }
    fs::path norm = fs::weakly_canonical(dir, ec);
    if (ec) norm = dir.lexically_normal();
    const std::string key = LowerAscii(norm.string());
    if (seen.insert(key).second) {
        roots.push_back({label, norm});
    }
}

void AddCandidateIfUnique(std::vector<fs::path>& out,
                          std::unordered_set<std::string>& seen,
                          const fs::path& candidate) {
    if (candidate.empty()) return;
    std::error_code ec;
    if (!fs::exists(candidate, ec) || ec || !fs::is_regular_file(candidate, ec) || ec) {
        return;
    }
    fs::path norm = fs::weakly_canonical(candidate, ec);
    if (ec) norm = candidate.lexically_normal();
    const std::string key = LowerAscii(norm.string());
    if (seen.insert(key).second) {
        out.push_back(norm);
    }
}

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string WideToNarrowForStdio(const std::wstring& wide) {
    if (wide.empty()) return {};

    // First try active ANSI codepage so narrow C APIs (std::fopen inside
    // gbarecomp) open the exact path without losing characters.
    BOOL usedDefault = FALSE;
    const int acpLen = WideCharToMultiByte(
        CP_ACP, WC_NO_BEST_FIT_CHARS,
        wide.data(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, &usedDefault);
    if (acpLen > 0 && !usedDefault) {
        std::string acp(static_cast<size_t>(acpLen), '\0');
        WideCharToMultiByte(
            CP_ACP, WC_NO_BEST_FIT_CHARS,
            wide.data(), static_cast<int>(wide.size()),
            acp.data(), acpLen, nullptr, nullptr);
        return acp;
    }

    // If the path contains characters outside CP_ACP (e.g., CJK/Cyrillic on
    // an English locale), fall back to the 8.3 short path so std::fopen works.
    const DWORD shortLen = GetShortPathNameW(wide.c_str(), nullptr, 0);
    if (shortLen > 0) {
        std::wstring shortBuf(shortLen, L'\0');
        const DWORD copied = GetShortPathNameW(wide.c_str(), shortBuf.data(), shortLen);
        if (copied > 0 && copied < shortLen) {
            shortBuf.resize(copied);
            const int narrowLen = WideCharToMultiByte(
                CP_ACP, 0, shortBuf.data(), static_cast<int>(shortBuf.size()),
                nullptr, 0, nullptr, nullptr);
            if (narrowLen > 0) {
                std::string out(static_cast<size_t>(narrowLen), '\0');
                WideCharToMultiByte(
                    CP_ACP, 0, shortBuf.data(), static_cast<int>(shortBuf.size()),
                    out.data(), narrowLen, nullptr, nullptr);
                return out;
            }
        }
    }

    // Final fallback: UTF-8.
    const int utf8Len = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) return {};
    std::string utf8(static_cast<size_t>(utf8Len), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
        utf8.data(), utf8Len, nullptr, nullptr);
    return utf8;
}
#endif

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__)
bool HaveExecutableInPath(const char* name) {
    if (!name || !*name) return false;
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv || !*pathEnv) return false;
    std::string paths(pathEnv);
    size_t start = 0;
    while (start <= paths.size()) {
        size_t sep = paths.find(':', start);
        if (sep == std::string::npos) sep = paths.size();
        const std::string dir = paths.substr(start, sep - start);
        if (!dir.empty()) {
            const std::string candidate = dir + "/" + name;
            if (access(candidate.c_str(), X_OK) == 0) {
                return true;
            }
        }
        if (sep == paths.size()) break;
        start = sep + 1;
    }
    return false;
}

// Safely spawns an external command without popen()/vfork() (which SIGSEGV in
// multithreaded SDL processes on Linux).
// Returns: 1 = exit 0 with non-empty line, 0 = ran & cancelled/empty, -1 = spawn fail.
int SpawnCaptureLine(const std::vector<std::string>& args, std::string& outLine) {
    outLine.clear();
    if (args.empty()) return -1;

    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) return -1;

    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }
    posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&actions, pipefd[0]);
    posix_spawn_file_actions_addclose(&actions, pipefd[1]);

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);

    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipefd[1]);

    if (rc != 0) {
        close(pipefd[0]);
        return -1;
    }

    char buf[512];
    std::string raw;
    for (;;) {
        const ssize_t n = read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            raw.append(buf, static_cast<size_t>(n));
            if (raw.size() >= 16384) break;
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(pipefd[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }

    if (!WIFEXITED(status)) return -1;
    if (WEXITSTATUS(status) != 0) return 0;

    // Extract first line, stripping trailing CR/LF.
    const size_t nl = raw.find_first_of("\r\n");
    outLine = (nl == std::string::npos) ? raw : raw.substr(0, nl);
    return outLine.empty() ? 0 : 1;
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
bool HasGraphicalSession() {
    const char* display = std::getenv("DISPLAY");
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    return (display && *display) || (wayland && *wayland);
}

bool LinuxPrefersKdialog() {
    const char* desktop = std::getenv("XDG_SESSION_DESKTOP");
    if (!desktop || !*desktop) desktop = std::getenv("XDG_CURRENT_DESKTOP");
    if (!desktop) return false;
    const std::string lower = LowerAscii(desktop);
    return lower.find("kde") != std::string::npos ||
           lower.find("plasma") != std::string::npos ||
           lower.find("lxqt") != std::string::npos;
}

int RunLinuxKdialog(const std::string& title, const fs::path& initialDir, std::string& outPath) {
    std::string startDir = ".";
    std::error_code ec;
    if (!initialDir.empty() && fs::is_directory(initialDir, ec) && !ec) {
        startDir = initialDir.string();
    }
    const std::vector<std::string> argv = {
        "kdialog",
        "--getopenfilename",
        startDir,
        "*.gba *.GBA | Game Boy Advance ROMs (*.gba)\n* | All Files (*)",
        "--title",
        title.empty() ? "Select GBA ROM" : title
    };
    return SpawnCaptureLine(argv, outPath);
}

int RunLinuxZenityLike(const char* tool, const std::string& title,
                       const fs::path& initialDir, std::string& outPath) {
    std::vector<std::string> argv = {
        tool,
        "--file-selection",
        "--title=" + (title.empty() ? std::string("Select GBA ROM") : title),
        "--file-filter=Game Boy Advance ROMs (*.gba) | *.gba *.GBA",
        "--file-filter=All Files | *"
    };
    std::error_code ec;
    if (!initialDir.empty() && fs::is_directory(initialDir, ec) && !ec) {
        std::string dirStr = initialDir.string();
        if (!dirStr.empty() && dirStr.back() != '/') dirStr.push_back('/');
        argv.push_back("--filename=" + dirStr);
    }
    return SpawnCaptureLine(argv, outPath);
}
#endif

#if defined(__ANDROID__)
constexpr int kAndroidStateIdle        = 0;
constexpr int kAndroidStatePicking     = 1;
constexpr int kAndroidStateImporting   = 2;
constexpr int kAndroidStateSelected    = 3;
constexpr int kAndroidStateCancelled   = 4;
constexpr int kAndroidStateError       = 5;
constexpr int kAndroidStateUnavailable = 6;

NativePickerStatus MapAndroidState(int state) {
    switch (state) {
        case kAndroidStatePicking:     return NativePickerStatus::InProgress;
        case kAndroidStateImporting:   return NativePickerStatus::Importing;
        case kAndroidStateSelected:    return NativePickerStatus::Selected;
        case kAndroidStateCancelled:   return NativePickerStatus::Cancelled;
        case kAndroidStateError:       return NativePickerStatus::Error;
        case kAndroidStateUnavailable: return NativePickerStatus::Unavailable;
        default:                       return NativePickerStatus::Idle;
    }
}

std::string JStringToStdString(JNIEnv* env, jstring jstr) {
    if (!env || !jstr) return {};
    const char* utf = env->GetStringUTFChars(jstr, nullptr);
    if (!utf) return {};
    std::string out(utf);
    env->ReleaseStringUTFChars(jstr, utf);
    return out;
}

bool ClearJniException(JNIEnv* env, const char* context) {
    if (env && env->ExceptionCheck()) {
        __android_log_print(ANDROID_LOG_ERROR, "AriaRecomp",
                            "JNI exception in %s", context ? context : "RomPicker");
        env->ExceptionClear();
        return true;
    }
    return false;
}

std::string CallActivityStringGetter(JNIEnv* env, jobject activity, jclass cls, const char* methodName) {
    jmethodID mid = env->GetMethodID(cls, methodName, "()Ljava/lang/String;");
    if (ClearJniException(env, methodName) || !mid) return {};
    jstring jres = static_cast<jstring>(env->CallObjectMethod(activity, mid));
    if (ClearJniException(env, methodName)) {
        if (jres) env->DeleteLocalRef(jres);
        return {};
    }
    std::string out = JStringToStdString(env, jres);
    if (jres) env->DeleteLocalRef(jres);
    return out;
}

void CallActivityReset(JNIEnv* env, jobject activity, jclass cls) {
    jmethodID mid = env->GetMethodID(cls, "resetRomPickerState", "()V");
    if (ClearJniException(env, "resetRomPickerState") || !mid) return;
    env->CallVoidMethod(activity, mid);
    ClearJniException(env, "resetRomPickerState");
}
#endif

} // namespace

fs::path RomPicker::GetExecutableDir(const char* argv0) {
#if defined(__ANDROID__)
    const char* internal = SDL_AndroidGetInternalStoragePath();
    if (internal && *internal) {
        return fs::path(internal);
    }
#elif defined(_WIN32)
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(
            nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) break;
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            std::error_code ec;
            fs::path p = fs::weakly_canonical(fs::path(buf.c_str()), ec);
            if (!ec && p.has_parent_path()) return p.parent_path();
            const fs::path raw(buf.c_str());
            if (raw.has_parent_path()) return raw.parent_path();
        }
    }
#elif defined(__linux__)
    {
        std::error_code ec;
        const fs::path selfExe = fs::read_symlink("/proc/self/exe", ec);
        if (!ec && selfExe.has_parent_path()) {
            return selfExe.parent_path();
        }
    }
#endif
    if (argv0 && *argv0) {
        const fs::path p(argv0);
        if (p.has_parent_path()) return p.parent_path();
    }
    std::error_code ec;
    return fs::current_path(ec);
}

std::string RomPicker::ToAbsolutePath(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(path, ec);
    if (ec) abs = fs::absolute(path, ec);
    return ec ? path : abs.string();
}

bool RomPicker::IsRomFileName(const fs::path& path) {
    const std::string ext = LowerAscii(path.extension().string());
    return ext == ".gba";
}

std::string RomPicker::FormatByteSize(uint64_t bytes) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        ss << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << " GB";
    } else if (bytes >= 1024ull * 1024ull) {
        ss << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
    } else if (bytes >= 1024ull) {
        ss << std::setprecision(1) << (static_cast<double>(bytes) / 1024.0) << " KB";
    } else {
        ss << bytes << " B";
    }
    return ss.str();
}

bool RomPicker::IsNativeFilePickerAvailable() {
#if defined(_WIN32)
    return true;
#elif defined(__ANDROID__)
    return true;
#elif defined(__APPLE__)
    if (std::getenv("SSH_TTY") && !std::getenv("TERM_PROGRAM")) {
        return false;
    }
    return HaveExecutableInPath("osascript");
#elif defined(__linux__)
    if (!HasGraphicalSession()) return false;
    return HaveExecutableInPath("kdialog") ||
           HaveExecutableInPath("zenity") ||
           HaveExecutableInPath("qarma") ||
           HaveExecutableInPath("yad");
#else
    return false;
#endif
}

bool RomPicker::PreferInAppFileBrowser() {
    if (EnvTruthy("ARIA_BUILTIN_ROM_PICKER")) return true;
#if defined(__linux__) && !defined(__ANDROID__)
    // Steam Deck Gaming Mode (Gamescope) often hides external GTK/Qt dialogs
    // behind the compositor and cannot drive them cleanly with a gamepad.
    if (EnvTruthy("SteamGamepadUI") || EnvTruthy("GAMESCOPE_WAYLAND_DISPLAY")) {
        return true;
    }
#endif
    return !IsNativeFilePickerAvailable();
}

bool RomPicker::UsesAsyncNativePicker() {
#if defined(__ANDROID__)
    return true;
#else
    return false;
#endif
}

bool RomPicker::StartAsyncNativePicker(const fs::path& stagingPath, std::string* outError) {
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if (!env) {
        if (outError) *outError = "Android JNI environment is not available.";
        return false;
    }
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity) {
        if (outError) *outError = "Android Activity reference is not available.";
        return false;
    }

    jclass cls = env->GetObjectClass(activity);
    if (ClearJniException(env, "GetObjectClass") || !cls) {
        env->DeleteLocalRef(activity);
        if (outError) *outError = "Failed to resolve AriaActivity class.";
        return false;
    }

    jmethodID mid = env->GetMethodID(cls, "startRomPickerAsync", "(Ljava/lang/String;)Z");
    if (ClearJniException(env, "GetMethodID(startRomPickerAsync)") || !mid) {
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        if (outError) *outError = "AriaActivity.startRomPickerAsync() method not found.";
        return false;
    }

    const std::string stagingStr = stagingPath.string();
    jstring jStaging = env->NewStringUTF(stagingStr.c_str());
    const jboolean started = env->CallBooleanMethod(activity, mid, jStaging);
    const bool threw = ClearJniException(env, "CallBooleanMethod(startRomPickerAsync)");

    if (jStaging) env->DeleteLocalRef(jStaging);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);

    if (threw || !started) {
        if (outError) *outError = "Failed to launch Android document picker.";
        return false;
    }
    return true;
#else
    (void)stagingPath;
    if (outError) *outError = "Async native picker is only used on Android.";
    return false;
#endif
}

NativePickerResult RomPicker::PollAsyncNativePicker() {
    NativePickerResult res;
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if (!env) {
        res.status = NativePickerStatus::Error;
        res.errorMessage = "Android JNI environment unavailable.";
        return res;
    }
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity) {
        res.status = NativePickerStatus::Error;
        res.errorMessage = "Android Activity unavailable.";
        return res;
    }
    jclass cls = env->GetObjectClass(activity);
    if (ClearJniException(env, "GetObjectClass") || !cls) {
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Error;
        res.errorMessage = "Failed to inspect AriaActivity.";
        return res;
    }

    jmethodID midState = env->GetMethodID(cls, "getRomPickerState", "()I");
    if (ClearJniException(env, "getRomPickerState") || !midState) {
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Unavailable;
        return res;
    }

    const int rawState = static_cast<int>(env->CallIntMethod(activity, midState));
    if (ClearJniException(env, "CallIntMethod(getRomPickerState)")) {
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Error;
        res.errorMessage = "Exception polling Android ROM picker state.";
        return res;
    }

    res.status = MapAndroidState(rawState);
    if (res.status == NativePickerStatus::Selected) {
        res.path = CallActivityStringGetter(env, activity, cls, "getRomPickerResultPath");
        res.displayName = CallActivityStringGetter(env, activity, cls, "getRomPickerDisplayName");
        res.isTemporaryImport = true;
        CallActivityReset(env, activity, cls);
    } else if (res.status == NativePickerStatus::Error) {
        res.errorMessage = CallActivityStringGetter(env, activity, cls, "getRomPickerError");
        CallActivityReset(env, activity, cls);
    } else if (res.status == NativePickerStatus::Cancelled ||
               res.status == NativePickerStatus::Unavailable) {
        CallActivityReset(env, activity, cls);
    }

    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
#else
    res.status = NativePickerStatus::Idle;
#endif
    return res;
}

void RomPicker::ResetAsyncNativePicker() {
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if (!env) return;
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity) return;
    jclass cls = env->GetObjectClass(activity);
    if (!ClearJniException(env, "GetObjectClass") && cls) {
        CallActivityReset(env, activity, cls);
        env->DeleteLocalRef(cls);
    }
    env->DeleteLocalRef(activity);
#endif
}

NativePickerResult RomPicker::PickRomNativeBlocking(const std::string& title,
                                                    const fs::path& initialDir,
                                                    const fs::path& androidStagingPath) {
    NativePickerResult res;
#if defined(_WIN32)
    (void)androidStagingPath;
    std::wstring fileBuf(4096, L'\0');
    const std::wstring wTitle = Utf8ToWide(
        title.empty() ? "Select Castlevania: Aria of Sorrow (USA) GBA ROM" : title);
    std::wstring wInitialDir;
    std::error_code ec;
    if (!initialDir.empty() && fs::is_directory(initialDir, ec) && !ec) {
        wInitialDir = initialDir.wstring();
    }

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = nullptr;
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.lpstrFilter = L"Game Boy Advance ROMs (*.gba)\0*.gba\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrTitle = wTitle.c_str();
    if (!wInitialDir.empty()) {
        ofn.lpstrInitialDir = wInitialDir.c_str();
    }
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn)) {
        const std::wstring chosen(fileBuf.c_str());
        res.status = NativePickerStatus::Selected;
        res.path = WideToNarrowForStdio(chosen);
        res.displayName = fs::path(chosen).filename().string();
        return res;
    }

    const DWORD err = CommDlgExtendedError();
    if (err == 0) {
        res.status = NativePickerStatus::Cancelled;
    } else {
        res.status = NativePickerStatus::Error;
        std::ostringstream ss;
        ss << "Windows file dialog failed (CommDlg error 0x" << std::hex << err << ").";
        res.errorMessage = ss.str();
    }
    return res;

#elif defined(__ANDROID__)
    (void)title;
    (void)initialDir;
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if (!env) {
        res.status = NativePickerStatus::Unavailable;
        res.errorMessage = "Android JNI environment unavailable.";
        return res;
    }
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity) {
        res.status = NativePickerStatus::Unavailable;
        res.errorMessage = "Android Activity unavailable.";
        return res;
    }
    jclass cls = env->GetObjectClass(activity);
    if (ClearJniException(env, "GetObjectClass") || !cls) {
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Unavailable;
        return res;
    }

    jmethodID midPick = env->GetMethodID(cls, "pickRomFileBlocking", "(Ljava/lang/String;)I");
    if (ClearJniException(env, "pickRomFileBlocking") || !midPick) {
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Unavailable;
        res.errorMessage = "AriaActivity.pickRomFileBlocking() not found.";
        return res;
    }

    fs::path staging = androidStagingPath;
    if (staging.empty()) {
        staging = GetExecutableDir(nullptr) / kAndroidStagingName;
    }
    const std::string stagingStr = staging.string();
    jstring jStaging = env->NewStringUTF(stagingStr.c_str());
    const int rawState = static_cast<int>(env->CallIntMethod(activity, midPick, jStaging));
    const bool threw = ClearJniException(env, "CallIntMethod(pickRomFileBlocking)");
    if (jStaging) env->DeleteLocalRef(jStaging);

    if (threw) {
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        res.status = NativePickerStatus::Error;
        res.errorMessage = "Android ROM picker threw an exception.";
        return res;
    }

    res.status = MapAndroidState(rawState);
    if (res.status == NativePickerStatus::Selected) {
        res.path = CallActivityStringGetter(env, activity, cls, "getRomPickerResultPath");
        res.displayName = CallActivityStringGetter(env, activity, cls, "getRomPickerDisplayName");
        res.isTemporaryImport = true;
    } else if (res.status == NativePickerStatus::Error) {
        res.errorMessage = CallActivityStringGetter(env, activity, cls, "getRomPickerError");
    }
    CallActivityReset(env, activity, cls);

    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return res;

#elif defined(__APPLE__)
    (void)androidStagingPath;
    if (!IsNativeFilePickerAvailable()) {
        res.status = NativePickerStatus::Unavailable;
        return res;
    }

    std::error_code ec;
    const bool hasDir = !initialDir.empty() && fs::is_directory(initialDir, ec) && !ec;
    std::vector<std::string> argv = {"osascript"};
    if (hasDir) {
        argv.push_back("-e");
        argv.push_back(
            "on run argv\n"
            "  set promptText to item 1 of argv\n"
            "  set startDir to POSIX file (item 2 of argv)\n"
            "  set chosenFile to choose file with prompt promptText of type {\"gba\"} default location startDir\n"
            "  return POSIX path of chosenFile\n"
            "end run");
        argv.push_back(title.empty() ? "Select Castlevania: Aria of Sorrow (USA) GBA ROM" : title);
        argv.push_back(initialDir.string());
    } else {
        argv.push_back("-e");
        argv.push_back(
            "on run argv\n"
            "  set promptText to item 1 of argv\n"
            "  set chosenFile to choose file with prompt promptText of type {\"gba\"}\n"
            "  return POSIX path of chosenFile\n"
            "end run");
        argv.push_back(title.empty() ? "Select Castlevania: Aria of Sorrow (USA) GBA ROM" : title);
    }

    std::string chosen;
    const int r = SpawnCaptureLine(argv, chosen);
    if (r == 1) {
        res.status = NativePickerStatus::Selected;
        res.path = chosen;
        res.displayName = fs::path(chosen).filename().string();
    } else if (r == 0) {
        res.status = NativePickerStatus::Cancelled;
    } else {
        res.status = NativePickerStatus::Unavailable;
    }
    return res;

#elif defined(__linux__)
    (void)androidStagingPath;
    if (!HasGraphicalSession()) {
        res.status = NativePickerStatus::Unavailable;
        return res;
    }

    const bool preferKd = LinuxPrefersKdialog();
    const bool haveKd = HaveExecutableInPath("kdialog");
    const bool haveZn = HaveExecutableInPath("zenity");
    const bool haveQarma = HaveExecutableInPath("qarma");
    const bool haveYad = HaveExecutableInPath("yad");

    auto finish = [&](int r, const std::string& path) -> NativePickerResult {
        NativePickerResult out;
        if (r == 1) {
            out.status = NativePickerStatus::Selected;
            out.path = path;
            out.displayName = fs::path(path).filename().string();
        } else if (r == 0) {
            out.status = NativePickerStatus::Cancelled;
        } else {
            out.status = NativePickerStatus::Unavailable;
        }
        return out;
    };

    std::string chosen;
    if (preferKd && haveKd) {
        const int r = RunLinuxKdialog(title, initialDir, chosen);
        if (r >= 0) return finish(r, chosen);
    }
    if (haveZn) {
        const int r = RunLinuxZenityLike("zenity", title, initialDir, chosen);
        if (r >= 0) return finish(r, chosen);
    }
    if (!preferKd && haveKd) {
        const int r = RunLinuxKdialog(title, initialDir, chosen);
        if (r >= 0) return finish(r, chosen);
    }
    if (haveQarma) {
        const int r = RunLinuxZenityLike("qarma", title, initialDir, chosen);
        if (r >= 0) return finish(r, chosen);
    }
    if (haveYad) {
        const int r = RunLinuxZenityLike("yad", title, initialDir, chosen);
        if (r >= 0) return finish(r, chosen);
    }

    res.status = NativePickerStatus::Unavailable;
    return res;
#else
    (void)title;
    (void)initialDir;
    (void)androidStagingPath;
    res.status = NativePickerStatus::Unavailable;
    return res;
#endif
}

bool RomPicker::FinalizePickedRom(const fs::path& pickedPath,
                                  bool isTemporaryImport,
                                  const fs::path& storageDir,
                                  std::string& outFinalPath,
                                  std::string& outError) {
    outFinalPath.clear();
    outError.clear();

    if (pickedPath.empty()) {
        outError = "No ROM path provided.";
        return false;
    }

    std::error_code ec;
    if (!fs::exists(pickedPath, ec) || ec) {
        outError = "Selected ROM file no longer exists: " + pickedPath.string();
        return false;
    }

    if (!isTemporaryImport) {
        outFinalPath = ToAbsolutePath(pickedPath.string());
        return true;
    }

    const fs::path targetDir = storageDir.empty() ? pickedPath.parent_path() : storageDir;
    if (!targetDir.empty()) {
        fs::create_directories(targetDir, ec);
        if (ec) {
            outError = "Failed to prepare ROM storage directory: " + ec.message();
            return false;
        }
    }

    const fs::path dest = targetDir / kDefaultRomFileName;
    if (fs::equivalent(pickedPath, dest, ec) && !ec) {
        outFinalPath = ToAbsolutePath(dest.string());
        return true;
    }

    // Move staging import into canonical ROM location atomically when on same FS,
    // falling back to copy + remove across mount points.
    ec.clear();
    fs::remove(dest, ec); // Ignore error if dest doesn't exist yet.
    ec.clear();
    fs::rename(pickedPath, dest, ec);
    if (ec) {
        ec.clear();
        fs::copy_file(pickedPath, dest, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            outError = "Failed to save imported ROM into app storage: " + ec.message();
            return false;
        }
        std::error_code rmEc;
        fs::remove(pickedPath, rmEc);
    }

    outFinalPath = ToAbsolutePath(dest.string());
    return true;
}

void RomPicker::CleanupTemporaryImport(const fs::path& path, bool isTemporaryImport) {
    if (!isTemporaryImport || path.empty()) return;
    std::error_code ec;
    fs::remove(path, ec);
}

std::vector<RomSearchRoot> RomPicker::GetQuickAccessRoots(const fs::path& exeDir) {
    std::vector<RomSearchRoot> roots;
    std::unordered_set<std::string> seen;

#if defined(__ANDROID__)
    if (const char* internal = SDL_AndroidGetInternalStoragePath(); internal && *internal) {
        AddRootIfUnique(roots, seen, "App Storage", fs::path(internal));
    }
    if (const char* external = SDL_AndroidGetExternalStoragePath(); external && *external) {
        AddRootIfUnique(roots, seen, "App External", fs::path(external));
    }
    AddRootIfUnique(roots, seen, "Downloads", fs::path("/storage/emulated/0/Download"));
    AddRootIfUnique(roots, seen, "ROMs/GBA", fs::path("/storage/emulated/0/ROMs/GBA"));
    AddRootIfUnique(roots, seen, "ROMs", fs::path("/storage/emulated/0/ROMs"));
    AddRootIfUnique(roots, seen, "AriaRecomp", fs::path("/storage/emulated/0/AriaRecomp"));
    AddRootIfUnique(roots, seen, "Shared Storage", fs::path("/storage/emulated/0"));
    if (!exeDir.empty()) {
        AddRootIfUnique(roots, seen, "App Folder", exeDir);
    }
#elif defined(_WIN32)
    AddRootIfUnique(roots, seen, "Game Folder", exeDir);
    if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) {
        const fs::path home(profile);
        AddRootIfUnique(roots, seen, "Downloads", home / "Downloads");
        AddRootIfUnique(roots, seen, "Desktop", home / "Desktop");
        AddRootIfUnique(roots, seen, "Documents", home / "Documents");
        AddRootIfUnique(roots, seen, "Home", home);
    }
    for (const auto& drive : GetFilesystemRoots()) {
        AddRootIfUnique(roots, seen, drive.string(), drive);
    }
#elif defined(__APPLE__)
    AddRootIfUnique(roots, seen, "Game Folder", exeDir);
    if (const char* home = std::getenv("HOME"); home && *home) {
        const fs::path h(home);
        AddRootIfUnique(roots, seen, "Downloads", h / "Downloads");
        AddRootIfUnique(roots, seen, "Desktop", h / "Desktop");
        AddRootIfUnique(roots, seen, "Documents", h / "Documents");
        AddRootIfUnique(roots, seen, "Home", h);
    }
    AddRootIfUnique(roots, seen, "Volumes", fs::path("/Volumes"));
#else
    AddRootIfUnique(roots, seen, "Game Folder", exeDir);
    if (const char* home = std::getenv("HOME"); home && *home) {
        const fs::path h(home);
        AddRootIfUnique(roots, seen, "Downloads", h / "Downloads");
        AddRootIfUnique(roots, seen, "Desktop", h / "Desktop");
        AddRootIfUnique(roots, seen, "ROMs", h / "ROMs");
        AddRootIfUnique(roots, seen, "Home", h);
    }
    AddRootIfUnique(roots, seen, "SD / Media", fs::path("/run/media"));
    AddRootIfUnique(roots, seen, "Root", fs::path("/"));
#endif
    return roots;
}

std::vector<fs::path> RomPicker::GetFilesystemRoots() {
    std::vector<fs::path> roots;
#if defined(_WIN32)
    wchar_t buf[512] = {};
    const DWORD len = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(buf) - 1), buf);
    const wchar_t* p = buf;
    while (p < buf + len && *p) {
        roots.emplace_back(p);
        p += std::wcslen(p) + 1;
    }
#elif defined(__ANDROID__)
    roots.emplace_back("/storage/emulated/0");
    roots.emplace_back("/storage");
    roots.emplace_back("/");
#elif defined(__APPLE__)
    roots.emplace_back("/");
    roots.emplace_back("/Volumes");
#else
    roots.emplace_back("/");
    std::error_code ec;
    if (fs::is_directory("/run/media", ec) && !ec) {
        roots.emplace_back("/run/media");
    }
#endif
    return roots;
}

std::vector<RomBrowserEntry> RomPicker::ListDirectoryEntries(const fs::path& dir,
                                                             bool showAllFiles,
                                                             std::string* outError) {
    if (outError) outError->clear();
    std::vector<RomBrowserEntry> entries;
    if (dir.empty()) {
        if (outError) *outError = "Directory path is empty.";
        return entries;
    }

    std::error_code ec;
    if (!fs::exists(dir, ec) || ec) {
        if (outError) *outError = "Folder does not exist: " + dir.string();
        return entries;
    }
    if (!fs::is_directory(dir, ec) || ec) {
        if (outError) *outError = "Not a folder: " + dir.string();
        return entries;
    }

    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        if (outError) *outError = "Cannot open folder (" + ec.message() + "): " + dir.string();
        return entries;
    }

    for (const fs::directory_entry& de : it) {
        std::error_code entryEc;
        const bool isDir = de.is_directory(entryEc);
        if (entryEc) continue;

        if (isDir) {
            RomBrowserEntry item;
            item.name = de.path().filename().string();
            item.path = de.path();
            item.isDirectory = true;
            if (!item.name.empty()) {
                entries.push_back(std::move(item));
            }
            continue;
        }

        const bool isReg = de.is_regular_file(entryEc);
        if (entryEc || !isReg) continue;

        if (!showAllFiles && !IsRomFileName(de.path())) continue;

        RomBrowserEntry item;
        item.name = de.path().filename().string();
        item.path = de.path();
        item.isDirectory = false;
        std::error_code szEc;
        const auto sz = de.file_size(szEc);
        item.sizeBytes = szEc ? 0 : static_cast<uint64_t>(sz);
        if (!item.name.empty()) {
            entries.push_back(std::move(item));
        }
    }

    std::sort(entries.begin(), entries.end(),
              [](const RomBrowserEntry& a, const RomBrowserEntry& b) {
                  if (a.isDirectory != b.isDirectory) return a.isDirectory > b.isDirectory;
                  return LowerAscii(a.name) < LowerAscii(b.name);
              });

    return entries;
}

std::vector<fs::path> RomPicker::AutoDiscoverRomCandidates(const fs::path& exeDir) {
    std::vector<fs::path> candidates;
    std::unordered_set<std::string> seen;

    std::vector<fs::path> searchDirs;
    if (!exeDir.empty()) searchDirs.push_back(exeDir);

#if defined(__ANDROID__)
    if (const char* internal = SDL_AndroidGetInternalStoragePath(); internal && *internal) {
        searchDirs.emplace_back(internal);
    }
    if (const char* external = SDL_AndroidGetExternalStoragePath(); external && *external) {
        searchDirs.emplace_back(external);
    }
    searchDirs.emplace_back("/sdcard/AriaRecomp");
    searchDirs.emplace_back("/sdcard/ROMs/GBA");
    searchDirs.emplace_back("/sdcard/Download");
    searchDirs.emplace_back("/storage/emulated/0/AriaRecomp");
    searchDirs.emplace_back("/storage/emulated/0/ROMs/GBA");
    searchDirs.emplace_back("/storage/emulated/0/Download");
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        searchDirs.push_back(fs::path(home) / "Downloads");
    } else if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) {
        searchDirs.push_back(fs::path(profile) / "Downloads");
    }
#endif

    // 1. Check canonical filenames first in every search directory.
    for (const auto& dir : searchDirs) {
        AddCandidateIfUnique(candidates, seen, dir / kDefaultRomFileName);
        AddCandidateIfUnique(candidates, seen, dir / kShortRomFileName);
    }

    // 2. Scan primary app directories for any 8 MiB .gba file (handles renamed dumps).
    std::vector<fs::path> scanDirs;
    if (!exeDir.empty()) scanDirs.push_back(exeDir);
#if defined(__ANDROID__)
    if (const char* internal = SDL_AndroidGetInternalStoragePath(); internal && *internal) {
        scanDirs.emplace_back(internal);
    }
    if (const char* external = SDL_AndroidGetExternalStoragePath(); external && *external) {
        scanDirs.emplace_back(external);
    }
    scanDirs.emplace_back("/storage/emulated/0/AriaRecomp");
    scanDirs.emplace_back("/storage/emulated/0/ROMs/GBA");
    scanDirs.emplace_back("/storage/emulated/0/Download");
#endif

    for (const auto& dir : scanDirs) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec) || ec) continue;
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        for (const fs::directory_entry& de : it) {
            std::error_code fileEc;
            if (!de.is_regular_file(fileEc) || fileEc) continue;
            if (!IsRomFileName(de.path())) continue;
            const auto sz = de.file_size(fileEc);
            if (!fileEc && sz == aria::core::RomValidator::EXPECTED_ROM_SIZE) {
                AddCandidateIfUnique(candidates, seen, de.path());
            }
        }
    }

    return candidates;
}

void RomPicker::ShowErrorDialog(const std::string& title, const std::string& message) {
    std::cerr << "[ERROR] " << title << ": " << message << "\n";
#if defined(_WIN32)
    const std::wstring wTitle = Utf8ToWide(title);
    const std::wstring wMsg = Utf8ToWide(message);
    MessageBoxW(nullptr, wMsg.c_str(), wTitle.c_str(), MB_OK | MB_ICONERROR);
#elif defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_ERROR, "AriaRecomp", "%s: %s",
                        title.c_str(), message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
#elif defined(__APPLE__)
    if (IsNativeFilePickerAvailable()) {
        std::string ignored;
        const std::vector<std::string> argv = {
            "osascript",
            "-e",
            "on run argv\n"
            "  display alert (item 1 of argv) message (item 2 of argv) as critical\n"
            "end run",
            title,
            message
        };
        SpawnCaptureLine(argv, ignored);
    }
#elif defined(__linux__)
    if (HasGraphicalSession()) {
        std::string ignored;
        if (HaveExecutableInPath("zenity")) {
            SpawnCaptureLine({"zenity", "--error", "--title=" + title, "--text=" + message}, ignored);
        } else if (HaveExecutableInPath("kdialog")) {
            SpawnCaptureLine({"kdialog", "--error", message, "--title", title}, ignored);
        }
    }
#endif
}

} // namespace aria::platform
