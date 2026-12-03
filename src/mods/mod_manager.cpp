#include "mods/mod_manager.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <queue>
#include <sstream>
#include <unordered_set>

#include "symbols/cvaos_symbols.hpp"

namespace aria::mods {
namespace {

constexpr uint8_t kStateMagic[4] = {'A', 'M', 'O', 'D'};
constexpr uint32_t kStateVersion = 1;

// Minimal self-contained JSON value & recursive-descent parser for mod.json.
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::unordered_map<std::string, JsonValue> objVal;

    const JsonValue* Find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = objVal.find(key);
        return (it != objVal.end()) ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : m_src(src) {}

    bool Parse(JsonValue& out, std::string& err) {
        SkipWs();
        if (!ParseValue(out, err)) return false;
        SkipWs();
        if (m_pos != m_src.size()) {
            err = "Unexpected trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    void SkipWs() {
        while (m_pos < m_src.size()) {
            unsigned char c = static_cast<unsigned char>(m_src[m_pos]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++m_pos;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, std::string& err, int depth = 0) {
        if (depth > 32) {
            err = "JSON nesting too deep";
            return false;
        }
        SkipWs();
        if (m_pos >= m_src.size()) {
            err = "Unexpected end of JSON";
            return false;
        }
        char c = m_src[m_pos];
        if (c == '{') return ParseObject(out, err, depth + 1);
        if (c == '[') return ParseArray(out, err, depth + 1);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return ParseString(out.strVal, err);
        }
        if (c == 't' && m_src.compare(m_pos, 4, "true") == 0) {
            m_pos += 4;
            out.type = JsonValue::Type::Bool;
            out.boolVal = true;
            return true;
        }
        if (c == 'f' && m_src.compare(m_pos, 5, "false") == 0) {
            m_pos += 5;
            out.type = JsonValue::Type::Bool;
            out.boolVal = false;
            return true;
        }
        if (c == 'n' && m_src.compare(m_pos, 4, "null") == 0) {
            m_pos += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return ParseNumber(out, err);
        }
        err = std::string("Unexpected token '") + c + "'";
        return false;
    }

    bool ParseString(std::string& out, std::string& err) {
        if (m_pos >= m_src.size() || m_src[m_pos] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++m_pos;
        out.clear();
        while (m_pos < m_src.size()) {
            char c = m_src[m_pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_pos >= m_src.size()) {
                    err = "Unterminated escape sequence";
                    return false;
                }
                char esc = m_src[m_pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool ParseNumber(JsonValue& out, std::string& err) {
        size_t start = m_pos;
        if (m_src[m_pos] == '-') ++m_pos;
        if (m_pos >= m_src.size() || !std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
            err = "Invalid number";
            return false;
        }
        while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '.') {
            ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        if (m_pos < m_src.size() && (m_src[m_pos] == 'e' || m_src[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_src.size() && (m_src[m_pos] == '+' || m_src[m_pos] == '-')) ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        try {
            out.type = JsonValue::Type::Number;
            out.numVal = std::stod(m_src.substr(start, m_pos - start));
            return true;
        } catch (...) {
            err = "Failed to parse number";
            return false;
        }
    }

    bool ParseArray(JsonValue& out, std::string& err, int depth) {
        ++m_pos; // '['
        out.type = JsonValue::Type::Array;
        out.arrVal.clear();
        SkipWs();
        if (m_pos < m_src.size() && m_src[m_pos] == ']') {
            ++m_pos;
            return true;
        }
        while (m_pos < m_src.size()) {
            JsonValue elem;
            if (!ParseValue(elem, err, depth)) return false;
            out.arrVal.push_back(std::move(elem));
            SkipWs();
            if (m_pos < m_src.size() && m_src[m_pos] == ',') {
                ++m_pos;
                continue;
            }
            if (m_pos < m_src.size() && m_src[m_pos] == ']') {
                ++m_pos;
                return true;
            }
            err = "Expected ',' or ']' in array";
            return false;
        }
        err = "Unterminated array";
        return false;
    }

    bool ParseObject(JsonValue& out, std::string& err, int depth) {
        ++m_pos; // '{'
        out.type = JsonValue::Type::Object;
        out.objVal.clear();
        SkipWs();
        if (m_pos < m_src.size() && m_src[m_pos] == '}') {
            ++m_pos;
            return true;
        }
        while (m_pos < m_src.size()) {
            SkipWs();
            std::string key;
            if (!ParseString(key, err)) return false;
            SkipWs();
            if (m_pos >= m_src.size() || m_src[m_pos] != ':') {
                err = "Expected ':' after object key";
                return false;
            }
            ++m_pos;
            JsonValue val;
            if (!ParseValue(val, err, depth)) return false;
            out.objVal[std::move(key)] = std::move(val);
            SkipWs();
            if (m_pos < m_src.size() && m_src[m_pos] == ',') {
                ++m_pos;
                continue;
            }
            if (m_pos < m_src.size() && m_src[m_pos] == '}') {
                ++m_pos;
                return true;
            }
            err = "Expected ',' or '}' in object";
            return false;
        }
        err = "Unterminated object";
        return false;
    }

    const std::string& m_src;
    size_t m_pos = 0;
};

bool IsValidModId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

bool ParseUint32Json(const JsonValue& v, uint32_t& out) {
    if (v.type == JsonValue::Type::Number) {
        if (v.numVal < 0.0 || v.numVal > 4294967295.0) return false;
        out = static_cast<uint32_t>(v.numVal);
        return true;
    }
    if (v.type == JsonValue::Type::String) {
        try {
            size_t idx = 0;
            unsigned long parsed = std::stoul(v.strVal, &idx, 0);
            if (idx == v.strVal.size()) {
                out = static_cast<uint32_t>(parsed);
                return true;
            }
        } catch (...) {
            return false;
        }
    }
    return false;
}

void AppendU32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

bool ReadU32(const uint8_t* data, size_t size, size_t& pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    out = static_cast<uint32_t>(data[pos]) |
          (static_cast<uint32_t>(data[pos + 1]) << 8) |
          (static_cast<uint32_t>(data[pos + 2]) << 16) |
          (static_cast<uint32_t>(data[pos + 3]) << 24);
    pos += 4;
    return true;
}

} // namespace

bool SemVer::Parse(const std::string& text, SemVer& out) {
    int parts[3] = {0, 0, 0};
    int partIdx = 0;
    size_t i = 0;
    if (text.empty()) return false;
    while (i < text.size() && partIdx < 3) {
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        int val = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            val = val * 10 + (text[i] - '0');
            if (val > 100000) return false;
            ++i;
        }
        parts[partIdx++] = val;
        if (i < text.size()) {
            if (text[i] == '.') {
                ++i;
            } else if (text[i] == '-' || text[i] == '+') {
                break; // Ignore pre-release/build metadata
            } else {
                return false;
            }
        }
    }
    if (partIdx == 0) return false;
    out.major = parts[0];
    out.minor = parts[1];
    out.patch = parts[2];
    return true;
}

bool SemVer::operator>=(const SemVer& other) const {
    if (major != other.major) return major > other.major;
    if (minor != other.minor) return minor > other.minor;
    return patch >= other.patch;
}

bool SemVer::operator==(const SemVer& other) const {
    return major == other.major && minor == other.minor && patch == other.patch;
}

ModManager& ModManager::Get() {
    static ModManager instance;
    return instance;
}

void ModManager::SetConfig(const config::ModsConfig& cfg) {
    m_config = cfg;
    for (auto& mod : m_mods) {
        auto it = m_config.modEnabledOverrides.find(mod.manifest.id);
        if (it != m_config.modEnabledOverrides.end()) {
            mod.enabled = it->second;
        } else {
            mod.enabled = mod.manifest.defaultEnabled;
        }
    }
    ResolveLoadOrder();
}

void ModManager::SetEnabled(bool enabled) {
    m_config.enableMods = enabled;
    ResolveLoadOrder();
}

bool ModManager::ParseManifestJson(const std::string& jsonText,
                                   ModManifest& outManifest,
                                   std::string* errorOut) {
    JsonValue root;
    std::string err;
    JsonParser parser(jsonText);
    if (!parser.Parse(root, err) || root.type != JsonValue::Type::Object) {
        if (errorOut) *errorOut = err.empty() ? "Manifest root must be a JSON object" : err;
        return false;
    }

    ModManifest m;
    const JsonValue* idVal = root.Find("id");
    if (!idVal || idVal->type != JsonValue::Type::String || !IsValidModId(idVal->strVal)) {
        if (errorOut) *errorOut = "Manifest missing valid 'id'";
        return false;
    }
    m.id = idVal->strVal;

    if (const JsonValue* v = root.Find("name"); v && v->type == JsonValue::Type::String && !v->strVal.empty()) {
        m.name = v->strVal;
    } else {
        m.name = m.id;
    }

    if (const JsonValue* v = root.Find("version"); v && v->type == JsonValue::Type::String) {
        m.version = v->strVal;
        if (!SemVer::Parse(m.version, m.parsedVersion)) {
            if (errorOut) *errorOut = "Invalid SemVer in 'version': " + m.version;
            return false;
        }
    }

    if (const JsonValue* v = root.Find("author"); v && v->type == JsonValue::Type::String) {
        m.author = v->strVal;
    }
    if (const JsonValue* v = root.Find("description"); v && v->type == JsonValue::Type::String) {
        m.description = v->strVal;
    }
    if (const JsonValue* v = root.Find("priority"); v && v->type == JsonValue::Type::Number) {
        m.priority = static_cast<int>(v->numVal);
    }
    if (const JsonValue* v = root.Find("enabled"); v && v->type == JsonValue::Type::Bool) {
        m.defaultEnabled = v->boolVal;
    }
    if (const JsonValue* v = root.Find("assets_dir"); v && v->type == JsonValue::Type::String) {
        if (!v->strVal.empty() && !IsSafeRelativePath(std::filesystem::path(v->strVal))) {
            if (errorOut) *errorOut = "Unsafe 'assets_dir' path traversal";
            return false;
        }
        m.assetsDir = v->strVal;
    }
    if (const JsonValue* v = root.Find("audio_pack"); v && v->type == JsonValue::Type::String) {
        if (!v->strVal.empty() && !IsSafeRelativePath(std::filesystem::path(v->strVal))) {
            if (errorOut) *errorOut = "Unsafe 'audio_pack' path traversal";
            return false;
        }
        m.audioPackDir = v->strVal;
    }

    if (const JsonValue* deps = root.Find("dependencies"); deps && deps->type == JsonValue::Type::Array) {
        for (const auto& elem : deps->arrVal) {
            if (elem.type != JsonValue::Type::String || elem.strVal.empty()) continue;
            ModDependency dep;
            auto gte = elem.strVal.find(">=");
            if (gte != std::string::npos) {
                dep.id = elem.strVal.substr(0, gte);
                std::string verStr = elem.strVal.substr(gte + 2);
                if (!SemVer::Parse(verStr, dep.minVersion)) {
                    if (errorOut) *errorOut = "Invalid dependency version: " + elem.strVal;
                    return false;
                }
                dep.hasMinVersion = true;
            } else {
                dep.id = elem.strVal;
            }
            if (!IsValidModId(dep.id)) {
                if (errorOut) *errorOut = "Invalid dependency id: " + dep.id;
                return false;
            }
            m.dependencies.push_back(std::move(dep));
        }
    }

    if (const JsonValue* patches = root.Find("ewram_patches"); patches && patches->type == JsonValue::Type::Array) {
        for (const auto& elem : patches->arrVal) {
            if (elem.type != JsonValue::Type::Object) continue;
            DeclarativeEwramPatch patch;
            const JsonValue* offVal = elem.Find("offset");
            const JsonValue* valVal = elem.Find("value");
            if (!offVal || !valVal) continue;
            if (!ParseUint32Json(*offVal, patch.offset) || !ParseUint32Json(*valVal, patch.value)) {
                if (errorOut) *errorOut = "Invalid ewram_patch offset/value";
                return false;
            }
            if (const JsonValue* sz = elem.Find("size"); sz && sz->type == JsonValue::Type::Number) {
                int s = static_cast<int>(sz->numVal);
                if (s != 1 && s != 2 && s != 4) {
                    if (errorOut) *errorOut = "ewram_patch size must be 1, 2, or 4";
                    return false;
                }
                patch.size = static_cast<uint8_t>(s);
            }
            if (patch.offset + patch.size > symbols::EWRAM_SIZE) {
                if (errorOut) *errorOut = "ewram_patch out of 256KB EWRAM bounds";
                return false;
            }
            if (const JsonValue* once = elem.Find("once"); once && once->type == JsonValue::Type::Bool) {
                patch.once = once->boolVal;
            }
            m.ewramPatches.push_back(patch);
        }
    }

    outManifest = std::move(m);
    return true;
}

size_t ModManager::ScanAndLoad(const std::filesystem::path& modsDir) {
    m_scannedDir = modsDir;
    m_mods.clear();
    m_activeLoadOrder.clear();
    m_idToIndex.clear();

    std::error_code ec;
    if (!std::filesystem::exists(modsDir, ec) || !std::filesystem::is_directory(modsDir, ec)) {
        return 0;
    }

    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(modsDir, ec)) {
        if (entry.is_directory(ec)) {
            dirs.push_back(entry.path());
        }
    }
    std::sort(dirs.begin(), dirs.end());

    for (const auto& dir : dirs) {
        std::filesystem::path manifestPath = dir / "mod.json";
        if (!std::filesystem::is_regular_file(manifestPath, ec)) continue;

        ModEntry mod;
        mod.rootPath = dir;

        std::ifstream ifs(manifestPath, std::ios::binary);
        if (!ifs.is_open()) {
            mod.manifest.id = dir.filename().string();
            mod.manifest.name = mod.manifest.id;
            mod.status = ModLoadStatus::ManifestError;
            mod.statusDetail = "Unable to open mod.json";
            m_mods.push_back(std::move(mod));
            continue;
        }
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string parseErr;
        if (!ParseManifestJson(ss.str(), mod.manifest, &parseErr)) {
            mod.manifest.id = dir.filename().string();
            mod.manifest.name = mod.manifest.id;
            mod.status = ModLoadStatus::ManifestError;
            mod.statusDetail = parseErr;
            m_mods.push_back(std::move(mod));
            continue;
        }

        if (m_idToIndex.count(mod.manifest.id) > 0) {
            mod.status = ModLoadStatus::ManifestError;
            mod.statusDetail = "Duplicate mod id: " + mod.manifest.id;
            m_mods.push_back(std::move(mod));
            continue;
        }

        auto overrideIt = m_config.modEnabledOverrides.find(mod.manifest.id);
        mod.enabled = (overrideIt != m_config.modEnabledOverrides.end())
            ? overrideIt->second
            : mod.manifest.defaultEnabled;

        m_idToIndex[mod.manifest.id] = m_mods.size();
        m_mods.push_back(std::move(mod));
    }

    ResolveLoadOrder();
    return m_mods.size();
}

size_t ModManager::Reload() {
    if (m_scannedDir.empty()) {
        return ScanAndLoad(std::filesystem::path(m_config.modsDirectory));
    }
    return ScanAndLoad(m_scannedDir);
}

bool ModManager::SetModEnabled(const std::string& modId, bool enabled) {
    auto it = m_idToIndex.find(modId);
    if (it == m_idToIndex.end()) return false;
    m_config.modEnabledOverrides[modId] = enabled;
    m_mods[it->second].enabled = enabled;
    for (auto& patch : m_mods[it->second].manifest.ewramPatches) {
        patch.applied = false;
    }
    ResolveLoadOrder();
    return true;
}

bool ModManager::IsModActive(const std::string& modId) const {
    if (!m_config.enableMods) return false;
    auto it = m_idToIndex.find(modId);
    if (it == m_idToIndex.end()) return false;
    const auto& mod = m_mods[it->second];
    return mod.enabled && mod.status == ModLoadStatus::Ready;
}

void ModManager::ResolveLoadOrder() {
    m_activeLoadOrder.clear();
    const size_t n = m_mods.size();

    // First reset statuses for valid-manifest mods.
    std::vector<bool> candidate(n, false);
    for (size_t i = 0; i < n; ++i) {
        m_mods[i].loadOrder = -1;
        if (m_mods[i].status == ModLoadStatus::ManifestError) continue;
        if (!m_mods[i].enabled) {
            m_mods[i].status = ModLoadStatus::Disabled;
            m_mods[i].statusDetail = "Disabled";
            continue;
        }
        candidate[i] = true;
        m_mods[i].status = ModLoadStatus::Ready;
        m_mods[i].statusDetail.clear();
    }

    // Iteratively eliminate mods with missing, disabled, errored, or incompatible dependencies.
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < n; ++i) {
            if (!candidate[i]) continue;
            for (const auto& dep : m_mods[i].manifest.dependencies) {
                auto depIt = m_idToIndex.find(dep.id);
                if (depIt == m_idToIndex.end()) {
                    candidate[i] = false;
                    m_mods[i].status = ModLoadStatus::DependencyError;
                    m_mods[i].statusDetail = "Missing dependency: " + dep.id;
                    changed = true;
                    break;
                }
                const size_t depIdx = depIt->second;
                if (!candidate[depIdx]) {
                    candidate[i] = false;
                    m_mods[i].status = ModLoadStatus::DependencyError;
                    m_mods[i].statusDetail = "Dependency inactive/errored: " + dep.id;
                    changed = true;
                    break;
                }
                if (dep.hasMinVersion && !(m_mods[depIdx].manifest.parsedVersion >= dep.minVersion)) {
                    candidate[i] = false;
                    m_mods[i].status = ModLoadStatus::DependencyError;
                    m_mods[i].statusDetail = "Dependency version too old: " + dep.id;
                    changed = true;
                    break;
                }
            }
        }
    }

    // Topological sort (Kahn's algorithm) ordered by ascending priority (and id for determinism),
    // so later entries in m_activeLoadOrder have higher priority and override earlier ones.
    std::vector<int> indegree(n, 0);
    std::vector<std::vector<size_t>> adj(n);
    for (size_t i = 0; i < n; ++i) {
        if (!candidate[i]) continue;
        for (const auto& dep : m_mods[i].manifest.dependencies) {
            size_t depIdx = m_idToIndex.at(dep.id);
            adj[depIdx].push_back(i);
            ++indegree[i];
        }
    }

    auto cmp = [this](size_t a, size_t b) {
        if (m_mods[a].manifest.priority != m_mods[b].manifest.priority) {
            return m_mods[a].manifest.priority > m_mods[b].manifest.priority; // min-heap by priority
        }
        return m_mods[a].manifest.id > m_mods[b].manifest.id;
    };
    std::priority_queue<size_t, std::vector<size_t>, decltype(cmp)> readyQueue(cmp);
    for (size_t i = 0; i < n; ++i) {
        if (candidate[i] && indegree[i] == 0) {
            readyQueue.push(i);
        }
    }

    std::vector<bool> placed(n, false);
    while (!readyQueue.empty()) {
        size_t u = readyQueue.top();
        readyQueue.pop();
        placed[u] = true;
        m_mods[u].loadOrder = static_cast<int>(m_activeLoadOrder.size());
        m_activeLoadOrder.push_back(u);
        for (size_t v : adj[u]) {
            if (--indegree[v] == 0) {
                readyQueue.push(v);
            }
        }
    }

    // Any remaining candidates are part of or blocked by a dependency cycle.
    for (size_t i = 0; i < n; ++i) {
        if (candidate[i] && !placed[i]) {
            m_mods[i].status = ModLoadStatus::DependencyError;
            m_mods[i].statusDetail = "Circular dependency detected";
            m_mods[i].loadOrder = -1;
        }
    }
}

std::vector<const ModEntry*> ModManager::GetActiveModsInPriorityOrder() const {
    std::vector<const ModEntry*> result;
    if (!m_config.enableMods) return result;
    result.reserve(m_activeLoadOrder.size());
    for (auto it = m_activeLoadOrder.rbegin(); it != m_activeLoadOrder.rend(); ++it) {
        result.push_back(&m_mods[*it]);
    }
    return result;
}

bool ModManager::IsSafeRelativePath(const std::filesystem::path& p) {
    if (p.empty() || p.is_absolute() || p.has_root_name() || p.has_root_directory()) {
        return false;
    }
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

std::optional<std::filesystem::path> ModManager::ResolveAssetPath(
    const std::string& relativePath,
    const std::filesystem::path& fallbackBaseDir) const {
    std::filesystem::path rel(relativePath);
    if (!IsSafeRelativePath(rel)) return std::nullopt;

    std::error_code ec;
    if (m_config.enableMods) {
        for (auto it = m_activeLoadOrder.rbegin(); it != m_activeLoadOrder.rend(); ++it) {
            const auto& mod = m_mods[*it];
            if (mod.manifest.assetsDir.empty()) continue;
            std::filesystem::path candidate = mod.rootPath / mod.manifest.assetsDir / rel;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }
    }

    if (!fallbackBaseDir.empty()) {
        std::filesystem::path fallback = fallbackBaseDir / rel;
        if (std::filesystem::is_regular_file(fallback, ec)) {
            return fallback;
        }
    }
    return std::nullopt;
}

std::vector<std::filesystem::path> ModManager::GetAudioOverlayDirectories() const {
    std::vector<std::filesystem::path> dirs;
    if (!m_config.enableMods) return dirs;

    std::error_code ec;
    for (auto it = m_activeLoadOrder.rbegin(); it != m_activeLoadOrder.rend(); ++it) {
        const auto& mod = m_mods[*it];
        if (!mod.manifest.audioPackDir.empty()) {
            std::filesystem::path p = mod.rootPath / mod.manifest.audioPackDir;
            if (std::filesystem::is_directory(p, ec)) {
                dirs.push_back(p);
            }
        }
        if (!mod.manifest.assetsDir.empty()) {
            std::filesystem::path p = mod.rootPath / mod.manifest.assetsDir / "music";
            if (std::filesystem::is_directory(p, ec)) {
                dirs.push_back(p);
            }
        }
    }
    return dirs;
}

void ModManager::RegisterFunctionHook(const std::string& modId, uint32_t entryPc, FunctionHookCallback cb) {
    if (modId.empty() || !cb) return;
    m_functionHooks.push_back(RegisteredFunctionHook{modId, entryPc & ~1u, std::move(cb)});
}

void ModManager::RegisterFrameHook(const std::string& modId, FrameHookCallback cb) {
    if (modId.empty() || !cb) return;
    m_frameHooks.push_back(RegisteredFrameHook{modId, std::move(cb)});
}

void ModManager::ClearHooksForMod(const std::string& modId) {
    m_functionHooks.erase(
        std::remove_if(m_functionHooks.begin(), m_functionHooks.end(),
                       [&](const auto& h) { return h.modId == modId; }),
        m_functionHooks.end());
    m_frameHooks.erase(
        std::remove_if(m_frameHooks.begin(), m_frameHooks.end(),
                       [&](const auto& h) { return h.modId == modId; }),
        m_frameHooks.end());
}

void ModManager::ClearAllHooks() {
    m_functionHooks.clear();
    m_frameHooks.clear();
}

void ModManager::DispatchFunctionEntry(uint32_t entryPc, uint32_t* regs, uint8_t* ewram, size_t ewramSize) {
    if (!m_config.enableMods || m_functionHooks.empty()) return;
    const uint32_t pc = entryPc & ~1u;
    ModHookContext ctx{pc, regs, ewram, ewramSize};
    for (const auto& hook : m_functionHooks) {
        if (hook.entryPc != pc) continue;
        if (!IsModActive(hook.modId)) continue;
        hook.callback(ctx);
        ++m_totalHookDispatches;
    }
}

void ModManager::DispatchFrame(uint8_t* ewram, size_t ewramSize, uint64_t frameCount) {
    if (!m_config.enableMods) return;

    // 1. Apply declarative EWRAM patches in deterministic load order (higher priority overwrites lower).
    if (ewram && ewramSize > 0) {
        for (size_t idx : m_activeLoadOrder) {
            auto& mod = m_mods[idx];
            for (auto& patch : mod.manifest.ewramPatches) {
                if (patch.once && patch.applied) continue;
                if (patch.offset + patch.size > ewramSize) continue;
                if (patch.size == 1) {
                    ewram[patch.offset] = static_cast<uint8_t>(patch.value & 0xFFu);
                } else if (patch.size == 2) {
                    uint16_t v = static_cast<uint16_t>(patch.value & 0xFFFFu);
                    std::memcpy(ewram + patch.offset, &v, 2);
                } else if (patch.size == 4) {
                    uint32_t v = patch.value;
                    std::memcpy(ewram + patch.offset, &v, 4);
                }
                patch.applied = true;
            }
        }
    }

    // 2. Dispatch native/scripted per-frame hooks for active mods.
    for (const auto& hook : m_frameHooks) {
        if (!IsModActive(hook.modId)) continue;
        hook.callback(ewram, ewramSize, frameCount);
        ++m_totalHookDispatches;
    }
}

void ModManager::RegisterStateSerializer(const std::string& modId,
                                         StateSerializeCallback serializeCb,
                                         StateDeserializeCallback deserializeCb) {
    if (modId.empty() || !serializeCb || !deserializeCb) return;
    UnregisterStateSerializer(modId);
    m_serializers.push_back(RegisteredSerializer{modId, std::move(serializeCb), std::move(deserializeCb)});
}

void ModManager::UnregisterStateSerializer(const std::string& modId) {
    m_serializers.erase(
        std::remove_if(m_serializers.begin(), m_serializers.end(),
                       [&](const auto& s) { return s.modId == modId; }),
        m_serializers.end());
}

uint32_t ModManager::ComputeCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

bool ModManager::SerializeAllModStates(std::vector<uint8_t>& outBlob) const {
    outBlob.clear();
    std::vector<uint8_t> payload;
    uint32_t count = 0;

    for (const auto& s : m_serializers) {
        std::vector<uint8_t> modBytes;
        if (!s.serialize(modBytes)) {
            return false;
        }
        AppendU32(payload, static_cast<uint32_t>(s.modId.size()));
        payload.insert(payload.end(), s.modId.begin(), s.modId.end());
        AppendU32(payload, static_cast<uint32_t>(modBytes.size()));
        payload.insert(payload.end(), modBytes.begin(), modBytes.end());
        ++count;
    }

    const uint32_t crc = ComputeCrc32(payload.data(), payload.size());
    outBlob.reserve(16 + payload.size());
    outBlob.insert(outBlob.end(), std::begin(kStateMagic), std::end(kStateMagic));
    AppendU32(outBlob, kStateVersion);
    AppendU32(outBlob, count);
    AppendU32(outBlob, crc);
    outBlob.insert(outBlob.end(), payload.begin(), payload.end());
    return true;
}

bool ModManager::DeserializeAllModStates(const uint8_t* data, size_t size, std::string* errorOut) {
    if (!data || size < 16) {
        if (errorOut) *errorOut = "Mod state blob truncated";
        return false;
    }
    if (std::memcmp(data, kStateMagic, 4) != 0) {
        if (errorOut) *errorOut = "Invalid mod state magic";
        return false;
    }

    size_t pos = 4;
    uint32_t version = 0, count = 0, expectedCrc = 0;
    if (!ReadU32(data, size, pos, version) ||
        !ReadU32(data, size, pos, count) ||
        !ReadU32(data, size, pos, expectedCrc)) {
        if (errorOut) *errorOut = "Invalid mod state header";
        return false;
    }
    if (version != kStateVersion) {
        if (errorOut) *errorOut = "Unsupported mod state version";
        return false;
    }

    const uint32_t actualCrc = ComputeCrc32(data + pos, size - pos);
    if (actualCrc != expectedCrc) {
        if (errorOut) *errorOut = "Mod state checksum mismatch (corrupt payload)";
        return false;
    }

    // First pass: parse and validate EVERY record before touching live mod state.
    struct ParsedRecord {
        std::string modId;
        const uint8_t* bytes = nullptr;
        size_t len = 0;
    };
    std::vector<ParsedRecord> records;
    records.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t idLen = 0;
        if (!ReadU32(data, size, pos, idLen) || pos + idLen > size || idLen == 0 || idLen > 128) {
            if (errorOut) *errorOut = "Malformed mod id in state blob";
            return false;
        }
        std::string modId(reinterpret_cast<const char*>(data + pos), idLen);
        pos += idLen;

        uint32_t dataLen = 0;
        if (!ReadU32(data, size, pos, dataLen) || pos + dataLen > size) {
            if (errorOut) *errorOut = "Malformed mod payload length in state blob";
            return false;
        }
        records.push_back(ParsedRecord{std::move(modId), data + pos, dataLen});
        pos += dataLen;
    }
    if (pos != size) {
        if (errorOut) *errorOut = "Trailing bytes in mod state blob";
        return false;
    }

    // Snapshot current mod states for atomic rollback if any deserializer fails.
    std::vector<std::pair<const RegisteredSerializer*, std::vector<uint8_t>>> backups;
    backups.reserve(m_serializers.size());
    for (const auto& s : m_serializers) {
        std::vector<uint8_t> snap;
        if (!s.serialize(snap)) {
            if (errorOut) *errorOut = "Failed to snapshot current state for atomic rollback";
            return false;
        }
        backups.emplace_back(&s, std::move(snap));
    }

    // Commit pass with atomic rollback on any failure.
    for (const auto& rec : records) {
        auto it = std::find_if(m_serializers.begin(), m_serializers.end(),
                               [&](const auto& s) { return s.modId == rec.modId; });
        if (it == m_serializers.end()) continue; // Unloaded mod state ignored cleanly
        if (!it->deserialize(rec.bytes, rec.len)) {
            for (const auto& [ser, snap] : backups) {
                ser->deserialize(snap.data(), snap.size());
            }
            if (errorOut) *errorOut = "Mod deserializer rejected state: " + rec.modId;
            return false;
        }
    }

    return true;
}

void ModManager::Reset() {
    m_config = config::ModsConfig{};
    m_scannedDir.clear();
    m_mods.clear();
    m_activeLoadOrder.clear();
    m_idToIndex.clear();
    m_functionHooks.clear();
    m_frameHooks.clear();
    m_serializers.clear();
    m_totalHookDispatches = 0;
}

ModManagerStatus ModManager::GetStatus() const {
    ModManagerStatus s;
    s.enabled = m_config.enableMods;
    s.modsDirectory = m_scannedDir.empty() ? m_config.modsDirectory : m_scannedDir.string();
    s.discoveredCount = m_mods.size();
    s.activeCount = m_config.enableMods ? m_activeLoadOrder.size() : 0;
    for (const auto& mod : m_mods) {
        if (mod.status == ModLoadStatus::ManifestError || mod.status == ModLoadStatus::DependencyError) {
            ++s.errorCount;
        }
    }
    s.registeredFunctionHooks = m_functionHooks.size();
    s.registeredFrameHooks = m_frameHooks.size();
    s.registeredStateSerializers = m_serializers.size();
    s.totalHookDispatches = m_totalHookDispatches;
    return s;
}

} // namespace aria::mods
