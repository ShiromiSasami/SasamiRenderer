#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

// Argument helpers shared by the debug command handlers. Every parser takes the whole token:
// trailing characters ("1.5x") fail instead of being ignored.
namespace SasamiEngine::inline Application::Debug
{
    inline std::optional<float> ParseFloat(const std::string& text)
    {
        try {
            size_t consumed = 0;
            const float value = std::stof(text, &consumed);
            if (consumed != text.size()) {
                return std::nullopt;
            }
            return value;
        } catch (...) {
            return std::nullopt;
        }
    }

    // No NaN or infinity.
    inline std::optional<float> ParseFiniteFloat(const std::string& text)
    {
        const std::optional<float> value = ParseFloat(text);
        if (!value || !std::isfinite(*value)) {
            return std::nullopt;
        }
        return value;
    }

    // Finite and > 0.
    inline std::optional<float> ParsePositiveFloat(const std::string& text)
    {
        const std::optional<float> value = ParseFiniteFloat(text);
        if (!value || *value <= 0.0f) {
            return std::nullopt;
        }
        return value;
    }

    inline std::optional<int> ParseInt(const std::string& text)
    {
        try {
            size_t consumed = 0;
            const int value = std::stoi(text, &consumed);
            if (consumed != text.size()) {
                return std::nullopt;
            }
            return value;
        } catch (...) {
            return std::nullopt;
        }
    }

    inline std::optional<uint32_t> ParseUintInRange(const std::string& text, uint32_t minValue, uint32_t maxValue)
    {
        try {
            size_t consumed = 0;
            const long long value = std::stoll(text, &consumed);
            if (consumed != text.size() || value < static_cast<long long>(minValue) || value > static_cast<long long>(maxValue)) {
                return std::nullopt;
            }
            return static_cast<uint32_t>(value);
        } catch (...) {
            return std::nullopt;
        }
    }

    // A count given as a float: false for a negative value or one above 2^24 (the float-to-unsigned cast
    // would be undefined or inexact); otherwise clamps into [minValue, maxValue] and writes out.
    inline bool ToCount(float value, uint32_t minValue, uint32_t maxValue, uint32_t& out)
    {
        if (!(value >= 0.0f && value <= 16777216.0f)) {
            return false;
        }
        out = (std::clamp)(static_cast<uint32_t>(value), minValue, maxValue);
        return true;
    }

    inline std::optional<bool> ParseOnOff(const std::string& text)
    {
        if (text == "on") {
            return true;
        }
        if (text == "off") {
            return false;
        }
        return std::nullopt;
    }

    // "x,y,z": exactly three finite floats.
    inline bool ParseFloat3(const std::string& text, float out[3])
    {
        // getline eats a trailing ',' with the third value, so "1,2,3," would pass the loop below.
        if (std::count(text.begin(), text.end(), ',') != 2) {
            return false;
        }
        std::istringstream in(text);
        std::string part;
        for (int k = 0; k < 3; ++k) {
            if (!std::getline(in, part, ',')) {
                return false;
            }
            const std::optional<float> value = ParseFloat(part);
            if (!value || !std::isfinite(*value)) {
                return false;
            }
            out[k] = *value;
        }
        return !std::getline(in, part, ',');
    }

    // key=value tokens; false on a token without '=' or a key outside `allowed`.
    inline bool ParseKeyValues(const std::vector<std::string>& args, const std::vector<std::string>& allowed,
                               std::map<std::string, std::string>& out)
    {
        for (const std::string& arg : args) {
            const size_t eq = arg.find('=');
            if (eq == std::string::npos || eq == 0) {
                return false;
            }
            const std::string key = arg.substr(0, eq);
            if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) {
                return false;
            }
            out[key] = arg.substr(eq + 1);
        }
        return true;
    }

    inline std::string FormatFloat(float value)
    {
        std::string text = std::to_string(value);
        // Trim trailing zeros so "1.000000" reads as "1".
        const size_t dot = text.find('.');
        if (dot != std::string::npos) {
            size_t last = text.find_last_not_of('0');
            if (last == dot) {
                --last;
            }
            text.erase(last + 1);
        }
        return text;
    }

    inline std::string ToLower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // One reply line for the pipe: "OK|ERR <summary> | <check> | <check> ...". The text has one
    // summary line starting with summaryPrefix and one line per check ("ok ..." or "FAIL ...").
    inline std::string JoinSelfTestReply(const std::string& text, const char* summaryPrefix)
    {
        std::istringstream lines(text);
        std::vector<std::string> checks;
        std::string summary;
        bool allPassed = true;
        for (std::string line; std::getline(lines, line);) {
            if (line.empty()) {
                continue;
            }
            if (line.rfind(summaryPrefix, 0) == 0) {
                summary = line;
            } else {
                allPassed &= line.rfind("ok ", 0) == 0;
                checks.push_back(line);
            }
        }
        std::string out = (allPassed && !summary.empty() ? "OK " : "ERR ") + summary;
        for (const std::string& check : checks) {
            out += " | " + check;
        }
        return out;
    }

    // Joins the remaining tokens back with single spaces, so a path may contain spaces
    // even though the registry splits purely on whitespace.
    inline std::string JoinFrom(const std::vector<std::string>& args, size_t first)
    {
        std::string joined;
        for (size_t i = first; i < args.size(); ++i) {
            if (!joined.empty()) {
                joined += ' ';
            }
            joined += args[i];
        }
        return joined;
    }
}
