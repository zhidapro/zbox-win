#include "computer_info.hpp"
#include <stdexcept>

namespace zbox::computer_info {
std::string Snapshot(std::stop_token stop) {
    std::string json = "{";
    auto append = [&](const char* name, auto read) {
        if (stop.stop_requested()) return;
        std::string section;
        try {
            section = read(stop);
        } catch (const std::exception&) {
            // A failed section must not hide the other configuration cards.
            return;
        }
        if (section.empty()) return;
        if (json.size() > 1) json += ',';
        json += name;
        json += section;
    };
    append("\"hardware\":", Hardware);
    append("\"storage\":", Storage);
    append("\"network\":", Network);
    return json + "}";
}
}
