#pragma once
#include <stop_token>
#include <string>

namespace zbox::news {
// The web app chooses only a source and a fallback index, never a URL or headers.
std::string Fetch(std::string source, int step, std::stop_token stop);
}
