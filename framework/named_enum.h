#pragma once
// A saved enum name to its index (RegisterNamedEnumSetting); header-only so the offline checks share it.
// Part of Apex Radiance. Credits: @loinyx
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The index of s in names after renames (old name, new name); -1 when the name is unknown
inline int NamedEnumIndex(const std::vector<std::string>& names, const std::vector<std::pair<std::string, std::string>>& renames, std::string_view s) {
    for (const auto& [from, to] : renames)
        if (s == from) s = to;
    for (int i = 0; i < static_cast<int>(names.size()); i++)
        if (names[i] == s) return i;
    return -1;
}
