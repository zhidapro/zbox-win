#pragma once
#include "image.hpp"
#include <stop_token>
namespace zbox::shot {
std::wstring Recognize(const Image&,std::stop_token);
}
