#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace prompt_vault {
enum class Result { idle, saving, saved, duplicate, missing, unavailable, failed, tooLong, unconfirmed };
constexpr size_t maxBytes = 1024 * 1024;
// Launch/discovery and all pipe IO run outside the UI thread.
Result save(std::wstring_view text) noexcept;
Result exchange(HANDLE pipe, std::string_view secret, std::string_view utf8);
}
