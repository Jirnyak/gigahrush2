#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace giga::app {

bool write_bytes_file(const std::vector<std::uint8_t>& bytes, const char* path);
bool read_bytes_file(std::vector<std::uint8_t>& bytes, const char* path);

bool slot_occupied(int slot);

std::string slot_floor_read(int slot, int floor);
std::string slot_floor_write(int slot, int floor);

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes);
bool slot_recover(int slot);
bool slot_continue(int slot);
bool slot_new_run(int slot);

} // namespace giga::app
