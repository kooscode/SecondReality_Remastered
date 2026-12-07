// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 demo's data (data_files.cpp), extracted at build time into the title's data folder (D:\data): its music, the
// pictures and objects the remaster rebuilds its shots from, and its tables.

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace demo {

// The file's bytes, empty when it is missing (the debug output names it), read once and kept. Any thread.
[[nodiscard]] const std::vector<uint8_t> &LoadDataFile(std::string_view name);

// The file's bytes, read now and not kept: for large files used once. Any thread.
[[nodiscard]] std::vector<uint8_t> ReadDataFile(std::string_view name);

}  // namespace demo
