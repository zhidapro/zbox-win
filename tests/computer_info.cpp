#include "computer_info.hpp"
#include "user_models.hpp"
#include <iostream>

using namespace zbox;
namespace {
void Require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() {
    try {
        std::stop_source stop;
        stop.request_stop();
        Require(computer_info::Snapshot(stop.get_token()) == "{}", "pre-cancelled read");
        const auto json = computer_info::Snapshot({});
        std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
            yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
        Require(bool(doc), "invalid snapshot");
        auto root = yyjson_doc_get_root(doc.get());
        auto h = yyjson_obj_get(root, "hardware");
        Require(!models::String(h, "osBuild").empty() && !models::String(h, "architecture").empty(), "system");
        auto count = [&](const char* key) { return yyjson_get_uint(yyjson_obj_get(h, key)); };
        Require(count("memoryBytes") && count("physicalCores") && count("logicalCores") >= count("physicalCores"), "processor");
        if (count("performanceCores") || count("efficiencyCores"))
            Require(count("performanceCores") + count("efficiencyCores") == count("physicalCores"), "core counts");
        Require(yyjson_is_arr(yyjson_obj_get(h, "gpus")) && yyjson_is_arr(yyjson_obj_get(h, "displays")), "graphics");

        auto volumes = yyjson_obj_get(yyjson_obj_get(root, "storage"), "volumes");
        Require(yyjson_is_arr(volumes), "storage");
        size_t index, size;
        yyjson_val* item;
        yyjson_arr_foreach(volumes, index, size, item) {
            Require(!models::String(item, "mountPath").starts_with("\\\\"), "network path");
            Require(yyjson_get_uint(yyjson_obj_get(item, "availableBytes")) <=
                    yyjson_get_uint(yyjson_obj_get(item, "totalBytes")), "disk capacity");
        }
        auto links = yyjson_obj_get(yyjson_obj_get(root, "network"), "interfaces");
        Require(yyjson_is_arr(links), "network");
        yyjson_arr_foreach(links, index, size, item) {
            auto kind = models::String(item, "kind");
            Require(kind == "wifi" || kind == "ethernet", "unexpected adapter");
            Require(index == 0 || !yyjson_get_bool(yyjson_obj_get(item, "isPrimary")), "primary interface order");
            Require(yyjson_is_arr(yyjson_obj_get(item, "dns")) &&
                    (!models::String(item, "ipv4").empty() || !models::String(item, "ipv6").empty()), "address details");
        }
        std::cout << "PASS local system, CPU, graphics, storage, network and cancellation\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
