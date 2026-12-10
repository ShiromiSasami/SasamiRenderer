#include "UIRemote.h"

#include "ImGuiCoordinator.h"
#include "UIMaximizeState.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

namespace SasamiEngine::inline Application::UI::Remote
{
    namespace
    {
        struct State
        {
            std::mutex mutex;           // the pipe commands may run off the main thread
            bool enabled = false;
            bool capturing = false;
            bool panelOpen = false;
            bool tabOpen = false;
            bool firstPart = true;
            bool restoreMaximize = false;
            unsigned long long frame = 0;
            std::string panel;
            std::string tab;
            std::string json;            // being built
            std::string last;            // last complete capture
            std::set<std::string> lastIds;
            std::set<std::string> ids;   // ids of the capture being built
            std::map<std::string, int> seen;  // repeated ids within one tab
            std::map<std::string, std::string> edits;
        };

        State& S()
        {
            static State state;
            return state;
        }

        void AppendEscaped(std::string& out, const char* s, const char* end = nullptr)
        {
            out += '"';
            for (const char* p = s; p && *p && (!end || p < end); ++p) {
                const unsigned char c = static_cast<unsigned char>(*p);
                switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out += static_cast<char>(c);
                    }
                }
            }
            out += '"';
        }

        void AppendFloat(std::string& out, float v)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.7g", static_cast<double>(v));
            // JSON has no inf / nan
            if (buf[0] == 'i' || buf[0] == 'n' || buf[1] == 'i' || buf[1] == 'n') {
                out += "null";
            } else {
                out += buf;
            }
        }

        // The text ImGui shows: the label up to "##".
        std::string DisplayLabel(const char* label)
        {
            if (!label) return {};
            const char* hash = std::strstr(label, "##");
            return hash ? std::string(label, hash) : std::string(label);
        }

        void EnsureTab(State& s)
        {
            if (!s.tabOpen) {
                BeginTab(s.panel);
            }
        }

        // Starts a part object ("{" + id / kind / label) and returns its id. Caller holds the lock.
        std::string OpenPart(State& s, const char* kind, const char* label)
        {
            if (!s.firstPart) s.json += ',';
            s.firstPart = false;
            std::string id = s.panel + "/" + s.tab + "/" + (label ? label : "");
            // ui.set splits its arguments on spaces, so the id has none
            for (char& c : id) {
                if (c == ' ' || c == '\t') c = '_';
            }
            const int n = ++s.seen[id];
            if (n > 1) id += "#" + std::to_string(n);
            s.ids.insert(id);
            s.json += "{\"id\":";
            AppendEscaped(s.json, id.c_str());
            s.json += ",\"kind\":\"";
            s.json += kind;
            s.json += "\",\"label\":";
            AppendEscaped(s.json, DisplayLabel(label).c_str());
            return id;
        }

        // Pops the queued edit for `id`, if any. Caller holds the lock.
        bool TakeEdit(State& s, const std::string& id, std::string& value)
        {
            const auto it = s.edits.find(id);
            if (it == s.edits.end()) return false;
            value = std::move(it->second);
            s.edits.erase(it);
            return true;
        }

        std::vector<float> ParseNumbers(const std::string& text)
        {
            std::vector<float> out;
            const char* p = text.c_str();
            while (*p) {
                while (*p == ' ' || *p == ',' || *p == '\t' || *p == '[' || *p == ']') ++p;
                if (!*p) break;
                char* end = nullptr;
                const float v = std::strtof(p, &end);
                if (end == p) break;
                out.push_back(v);
                p = end;
            }
            return out;
        }

        float Clamp(float v, float lo, float hi)
        {
            if (lo < hi) {
                if (v < lo) return lo;
                if (v > hi) return hi;
            }
            return v;
        }
    }

    void SetEnabled(bool enabled)
    {
        State& s = S();
        {
            std::lock_guard lock(s.mutex);
            if (s.enabled == enabled) return;
            s.enabled = enabled;
            if (!enabled) {
                s.last.clear();
                s.lastIds.clear();
                s.edits.clear();
            }
        }
        // Panels are captured instead of drawn; keep the image to the view alone.
        MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
        if (enabled) {
            s.restoreMaximize = maximize.Pending() != MaximizeState::VIEW;
            maximize.Request(MaximizeState::VIEW);
        } else if (s.restoreMaximize) {
            maximize.Restore();
            s.restoreMaximize = false;
        }
    }

    bool IsEnabled()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        return s.enabled;
    }

    bool IsCapturing()
    {
        return S().capturing;   // only read / written on the main thread while drawing
    }

    void BeginCapture()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        s.capturing = true;
        s.panelOpen = false;
        s.tabOpen = false;
        s.ids.clear();
        s.json = "{\"frame\":" + std::to_string(++s.frame) + ",\"panels\":[";
    }

    static void ClosePanel(State& s)
    {
        if (s.tabOpen) { s.json += "]}"; s.tabOpen = false; }
        if (s.panelOpen) { s.json += "]}"; s.panelOpen = false; }
    }

    void BeginPanel(const std::string& name, const std::string& category)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        const bool first = s.json.back() == '[';
        ClosePanel(s);
        if (!first) s.json += ',';
        s.json += "{\"name\":";
        AppendEscaped(s.json, name.c_str());
        s.json += ",\"category\":";
        AppendEscaped(s.json, category.c_str());
        s.json += ",\"tabs\":[";
        s.panel = name;
        s.panelOpen = true;
    }

    void BeginTab(const std::string& label)
    {
        State& s = S();
        // called with or without the lock held by EnsureTab's callers: keep it lock-free
        if (s.tabOpen) { s.json += "]}"; s.tabOpen = false; }
        if (s.json.back() != '[') s.json += ',';
        s.json += "{\"label\":";
        AppendEscaped(s.json, label.c_str());
        s.json += ",\"parts\":[";
        s.tab = label;
        s.tabOpen = true;
        s.firstPart = true;
        s.seen.clear();
    }

    void EndCapture()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        ClosePanel(s);
        s.json += "]}";
        s.last = std::move(s.json);
        s.json.clear();
        s.lastIds = std::move(s.ids);
        s.ids.clear();
        // Edits for parts that no longer exist would wait forever.
        for (auto it = s.edits.begin(); it != s.edits.end();) {
            it = s.lastIds.count(it->first) ? std::next(it) : s.edits.erase(it);
        }
        s.capturing = false;
    }

    std::string LastJson()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        return s.last;
    }

    bool QueueEdit(const std::string& id, const std::string& value)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        if (!s.lastIds.count(id)) return false;
        s.edits[id] = value;
        return true;
    }

    bool Floats(const char* kind, const char* label, float* values, int count, float min, float max,
                const char* format, bool& edited)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        edited = false;
        const std::string id = OpenPart(s, kind, label);
        std::string text;
        if (TakeEdit(s, id, text)) {
            const std::vector<float> v = ParseNumbers(text);
            for (int i = 0; i < count && i < static_cast<int>(v.size()); ++i) {
                values[i] = Clamp(v[i], min, max);
                edited = true;
            }
        }
        s.json += ",\"value\":[";
        for (int i = 0; i < count; ++i) {
            if (i) s.json += ',';
            AppendFloat(s.json, values[i]);
        }
        s.json += ']';
        if (min < max) {
            s.json += ",\"min\":"; AppendFloat(s.json, min);
            s.json += ",\"max\":"; AppendFloat(s.json, max);
        }
        if (format) {
            s.json += ",\"format\":";
            AppendEscaped(s.json, format);
        }
        s.json += '}';
        return true;
    }

    bool Int(const char* kind, const char* label, int* value, int min, int max, bool& edited)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        edited = false;
        const std::string id = OpenPart(s, kind, label);
        std::string text;
        if (TakeEdit(s, id, text)) {
            const std::vector<float> v = ParseNumbers(text);
            if (!v.empty()) {
                *value = static_cast<int>(Clamp(v[0], static_cast<float>(min), static_cast<float>(max)));
                edited = true;
            }
        }
        s.json += ",\"value\":" + std::to_string(*value);
        if (min < max) {
            s.json += ",\"min\":" + std::to_string(min) + ",\"max\":" + std::to_string(max);
        }
        s.json += '}';
        return true;
    }

    bool Choice(const char* label, int* index, const std::vector<std::string>& options, bool& edited)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        edited = false;
        const std::string id = OpenPart(s, "combo", label);
        std::string text;
        if (TakeEdit(s, id, text)) {
            const std::vector<float> v = ParseNumbers(text);
            const int i = v.empty() ? -1 : static_cast<int>(v[0]);
            if (i >= 0 && i < static_cast<int>(options.size())) {
                *index = i;
                edited = true;
            }
        }
        s.json += ",\"value\":" + std::to_string(*index) + ",\"options\":[";
        for (size_t i = 0; i < options.size(); ++i) {
            if (i) s.json += ',';
            AppendEscaped(s.json, options[i].c_str());
        }
        s.json += "]}";
        return true;
    }

    bool Bool(const char* kind, const char* label, bool* value, bool& edited)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        edited = false;
        const std::string id = OpenPart(s, kind, label);
        std::string text;
        if (TakeEdit(s, id, text)) {
            const bool v = !(text == "0" || text == "false" || text == "off");
            edited = v != *value;
            *value = v;
        }
        s.json += std::string(",\"value\":") + (*value ? "true" : "false") + '}';
        return true;
    }

    bool Click(const char* kind, const char* label, bool selected, bool& clicked)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        std::string text;
        const std::string id = OpenPart(s, kind, label);
        clicked = TakeEdit(s, id, text);
        if (std::string(kind) != "button") {
            s.json += std::string(",\"value\":") + (selected ? "true" : "false");
        }
        s.json += '}';
        return true;
    }

    bool Info(const char* kind, const std::string& text)
    {
        State& s = S();
        if (!s.capturing) return false;
        std::lock_guard lock(s.mutex);
        EnsureTab(s);
        if (!s.firstPart) s.json += ',';
        s.firstPart = false;
        s.json += "{\"kind\":\"";
        s.json += kind;
        s.json += "\",\"label\":";
        AppendEscaped(s.json, DisplayLabel(text.c_str()).c_str());
        s.json += '}';
        return true;
    }
}
