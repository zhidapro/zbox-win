#include "validation_busy_trace.hpp"
#include <fstream>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    std::filesystem::path root(argv[1]);
    if (!std::filesystem::create_directory(root)) return 2;
    {
        ValidationBusyTrace trace;
        if (!trace.Open(root)) return 3;
        trace.Record("command", 0, 342, false, 1);
        for (int i = 0; i < 4100; ++i) trace.Record("begin", 1, 0, true);
        ValidationBusyTrace duplicate;
        if (duplicate.Open(root)) return 4;
    }
    std::ifstream input(root / L"busy-trace.csv");
    std::string line, first, last; unsigned count = 0;
    while (std::getline(input, line)) { if (!count) first = line; last = line; ++count; }
    if (count != 4097 || first.find(",0,command,342,0,1") == std::string::npos || last != "truncated") return 5;
    return 0;
}
