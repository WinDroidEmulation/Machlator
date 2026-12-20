#pragma once
// eON keeps the Windows registry of its game in one property list, <HOME>/Library/Preferences/com.vpltd.EonRegistry.plist:
// nested dictionaries, a key as "eON_KEY_<name>", a value as "eON_VALUE_<name>" (names in lower case) holding eON_Name,
// eON_Type (REG_SZ and the like) and eON_Data (the bytes, text as UTF-16LE). Only text work here, no file is touched.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace machlator::engines::eon {

inline constexpr const char* kRegistryFile = "/Library/Preferences/com.vpltd.EonRegistry.plist";

// The bytes of a <data> element; what is not base64 (line breaks, tabs) is passed over.
inline std::string base64_bytes(std::string_view s) {
    std::string out;
    uint32_t bits = 0;
    int have = 0;
    for (const char c : s) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') break;
        else continue;
        bits = (bits << 6) | static_cast<uint32_t>(v);
        if ((have += 6) >= 8) {
            have -= 8;
            out += static_cast<char>((bits >> have) & 0xFF);
        }
    }
    return out;
}

// Takes the text value `name` (lower case) out of the registry `xml` wherever it is kept, when it reads as a number other
// than 0. The game then finds no such value and goes by its default. Returns how many were taken out; `was` gets the last
// one's text. A list that is not written the way eON and this runtime write it is left as it is.
inline int take_switched_on(std::string& xml, const std::string& name, std::string* was) {
    const std::string key = "<key>eON_VALUE_" + name + "</key>";
    int taken = 0;
    for (size_t at = 0; (at = xml.find(key, at)) != std::string::npos;) {
        size_t open = at + key.size();
        while (open < xml.size() && (xml[open] == '\n' || xml[open] == '\r' || xml[open] == '\t' || xml[open] == ' ')) ++open;
        const size_t end = xml.find("</dict>", open);
        // A value's dictionary holds no other one.
        if (xml.compare(open, 6, "<dict>") != 0 || end == std::string::npos || xml.find("<dict>", open + 6) < end) {
            at = open;
            continue;
        }
        const std::string_view body(xml.data() + open, end - open);
        std::string text;
        const size_t d = body.find("<key>eON_Data</key>");
        const size_t from = d == body.npos ? body.npos : body.find("<data>", d);
        const size_t to = from == body.npos ? body.npos : body.find("</data>", from);
        if (to != body.npos) {
            const std::string bytes = base64_bytes(body.substr(from + 6, to - from - 6));
            for (size_t i = 0; i + 1 < bytes.size() && (bytes[i] || bytes[i + 1]); i += 2) {
                text += bytes[i + 1] || static_cast<unsigned char>(bytes[i]) > 0x7E ? '?' : bytes[i];
            }
        }
        bool on = !text.empty();
        bool other_than_0 = false;
        for (const char c : text) {
            on = on && ((c >= '0' && c <= '9') || c == '.');
            other_than_0 = other_than_0 || (c >= '1' && c <= '9');
        }
        if (!on || !other_than_0) {
            at = end;
            continue;
        }
        if (was) *was = text;
        // The line's own indent and break go with it.
        size_t first = at, last = end + 7;
        while (first > 0 && (xml[first - 1] == '\t' || xml[first - 1] == ' ')) --first;
        if (last < xml.size() && xml[last] == '\n') ++last;
        xml.erase(first, last - first);
        at = first;
        ++taken;
    }
    return taken;
}

}  // namespace machlator::engines::eon
