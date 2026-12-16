#pragma once

#include <string>
#include <string_view>

namespace wavebridge {

std::string wideToUtf8(std::wstring_view wide);
std::wstring utf8ToWide(std::string_view utf8);
std::wstring toLowerWide(std::wstring_view s);
bool equalsIgnoreCase(std::wstring_view a, std::wstring_view b);
bool containsIgnoreCase(std::wstring_view haystack, std::wstring_view needle);
std::wstring fileNameFromPath(std::wstring_view path);

} // namespace wavebridge
