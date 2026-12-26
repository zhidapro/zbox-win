#pragma once
#include <stop_token>
#include <string>

namespace zbox::computer_info {
std::string Hardware(std::stop_token stop);
std::string Storage(std::stop_token stop);
std::string Network(std::stop_token stop);
std::string Snapshot(std::stop_token stop);
}
