// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The data files (data_files.hpp), read once each and kept.

#include "demo/data_files.hpp"

#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <xodk.hpp>

namespace demo {

namespace {

// Every file read so far, by name, and its lock: parts' preparations read files on a worker thread.
std::map<std::string, std::vector<uint8_t>, std::less<>> loadedFiles;
std::mutex loadedFilesLock;

}  // namespace

std::vector<uint8_t> ReadDataFile(std::string_view name)
{
    std::string path = "D:\\data\\" + std::string(name);
    std::vector<uint8_t> bytes;
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        xodk::debug::output::Print("data: %s is missing\n", path.c_str());
        return bytes;
    }
    std::fseek(file, 0, SEEK_END);
    long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    bytes.resize(static_cast<size_t>(size));
    bytes.resize(std::fread(bytes.data(), 1, bytes.size(), file));
    std::fclose(file);
    return bytes;
}

const std::vector<uint8_t> &LoadDataFile(std::string_view name)
{
    std::lock_guard lock(loadedFilesLock);
    auto found = loadedFiles.find(name);
    if (found == loadedFiles.end())
        found = loadedFiles.emplace(std::string(name), ReadDataFile(name)).first;
    return found->second;
}

}  // namespace demo
