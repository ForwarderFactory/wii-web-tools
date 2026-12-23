#pragma once

constexpr size_t bytes = 588896;

void create_patched_dol(const std::string& path, const std::string& output_path);
std::array<unsigned char, bytes> create_patched_dol(const std::string& path);