#include "../src/usage_store.hpp"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

void Require(bool value) { if (!value) throw std::runtime_error("usage store check failed"); }
std::string Bytes(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("fixture read failed");return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};}

int Run(int argc, wchar_t** argv) {
    using namespace zbox::usage;
    Require(argc == 2); const std::filesystem::path root(argv[1]);
    Require(std::filesystem::is_directory(root)); const auto file = root / L"usage.dat";
    Require(!std::filesystem::exists(file));
    bool imported = ImportLegacyOnce(file, {{"official.pin", {7, 500}}}); Require(imported);
    imported = ImportLegacyOnce(file, {{"official.pin", {7, 500}}}); Require(!imported);
    imported = ImportLegacyOnce(file, {{"official.pin", {7, 500}}, {"official.screenshot", {4, 120}}}); Require(imported);
    imported = ImportLegacyOnce(file, {{"official.pin", {7, 500}}, {"official.screenshot", {4, 120}}}); Require(!imported);
    auto beforeConflict=Bytes(file);bool sourceChanged=false;try{(void)ImportLegacyOnce(file,{{"official.pin",{8,500}},{"official.new",{1,1}}});}catch(const std::exception&){sourceChanged=true;}
    Require(sourceChanged&&Bytes(file)==beforeConflict&&ReadStore(file).at("official.pin").legacy.opens==7&&!ReadStore(file).contains("official.new"));
    auto saved = ReadStore(file); Require(saved.at("official.pin").legacy.opens == 7);
    Require(saved.at("official.pin").opens.empty() && saved.at("official.pin").intervals.empty());
    saved.at("official.pin").opens.push_back(100); saved.at("official.pin").intervals.push_back({100, 200});
    WriteStore(file, saved); auto reloaded = ReadStore(file);
    Require(reloaded.at("official.pin").opens.at(0) == 100 && reloaded.at("official.pin").intervals.at(0).end == 200);
    imported=ImportLegacyOnce(file,{{"official.pin",{7,500}},{"official.screenshot",{4,120}}});Require(!imported);
    const auto empty=root/L"empty.dat";WriteStore(empty,{});imported=ImportLegacyOnce(empty,{{"official.pin",{7,500}}});Require(imported&&ReadStore(empty).at("official.pin").legacy.opens==7);
    const auto v1empty=root/L"v1-empty.dat";{std::ofstream out(v1empty,std::ios::binary);out<<"ZBOX_USAGE_1\n0\n";}imported=ImportLegacyOnce(v1empty,{{"official.pin",{7,500}}});Require(imported&&ReadStore(v1empty).at("official.pin").legacy.opens==7);
    const auto v1full=root/L"v1-full.dat";{std::ofstream out(v1full,std::ios::binary);out<<"ZBOX_USAGE_1\n1\nofficial.pin 7 500 0 0\n";}bool ambiguous=false;try{(void)ImportLegacyOnce(v1full,{{"official.pin",{7,500}},{"official.screenshot",{4,120}}});}catch(const std::exception&){ambiguous=true;}Require(ambiguous&&ReadStore(v1full).size()==1&&ReadStore(v1full).at("official.pin").legacy.opens==7);
    auto modified=reloaded;modified.at("official.pin").legacy.opens=99;bool markerProtected=false;try{WriteStore(file,modified);}catch(const std::exception&){markerProtected=true;}Require(markerProtected&&ReadStore(file).at("official.pin").legacy.opens==7);
    HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(lock != INVALID_HANDLE_VALUE); bool failed = false;
    try { saved.at("official.pin").opens.push_back(300); WriteStore(file, saved); } catch (...) { failed = true; }
    CloseHandle(lock); auto preserved = ReadStore(file); Require(failed && preserved.at("official.pin").opens.size() == 1);
    auto beforeLockedImport=Bytes(file);lock=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);Require(lock!=INVALID_HANDLE_VALUE);failed=false;try{(void)ImportLegacyOnce(file,{{"official.new",{9,12}}});}catch(const std::exception&){failed=true;}CloseHandle(lock);Require(failed&&Bytes(file)==beforeLockedImport&&!ReadStore(file).contains("official.new"));imported=ImportLegacyOnce(file,{{"official.new",{9,12}}});Require(imported&&ReadStore(file).at("official.new").legacy.opens==9);imported=ImportLegacyOnce(file,{{"official.new",{9,12}}});Require(!imported);
    auto overlapping = preserved; overlapping.at("official.pin").intervals.push_back({150,250});
    failed=false; try { WriteStore(file,overlapping); } catch (...) { failed=true; }
    auto afterOverlap=ReadStore(file); Require(failed && afterOverlap.at("official.pin").intervals.size()==1);
    auto unsorted=preserved; unsorted.at("official.pin").opens.push_back(99);
    failed=false; try { WriteStore(file,unsorted); } catch (...) { failed=true; }
    auto afterOrder=ReadStore(file); Require(failed && afterOrder.at("official.pin").opens.size()==1);
    const auto bad = root / L"bad.dat"; { std::ofstream out(bad,std::ios::binary); out << "ZBOX_USAGE_1\n1\nofficial.pin -1 0 0 0\n"; }
    failed = false; try { WriteStore(bad, saved); } catch (...) { failed = true; }
    Require(failed); std::ifstream input(bad); std::string header; std::getline(input, header); Require(header == "ZBOX_USAGE_1");
    const auto badOverlap=root/L"overlap.dat"; { std::ofstream out(badOverlap,std::ios::binary); out << "ZBOX_USAGE_1\n1\nofficial.pin 0 0 0 2\n0 10\n5 15\n"; }
    failed=false; try { (void)ReadStore(badOverlap); } catch (...) { failed=true; }
    Require(failed);
    const auto badMarker=root/L"bad-marker.dat";{std::ofstream out(badMarker,std::ios::binary);out<<"ZBOX_USAGE_2\n1\nofficial.pin 7 500 0 0\nLEGACY_MIGRATION_1 1\nofficial.pin 8 500\n";}failed=false;try{(void)ReadStore(badMarker);}catch(...){failed=true;}Require(failed);
    const auto unknownMarker=root/L"unknown-marker.dat";{std::ofstream out(unknownMarker,std::ios::binary);out<<"ZBOX_USAGE_2\n0\nLEGACY_MIGRATION_2 0\n";}failed=false;try{(void)ReadStore(unknownMarker);}catch(...){failed=true;}Require(failed);
    std::cout<<"PASS V2 per-ID batches, replay, changed-source rejection, V1 review, failed-write preservation and bounds\n";return 0;
}
int wmain(int argc, wchar_t** argv) { try { if(argc==3&&std::wstring_view(argv[2])==L"--replay"){auto file=std::filesystem::path(argv[1])/L"usage.dat";auto changed=zbox::usage::ImportLegacyOnce(file,{{"official.pin",{7,500}},{"official.screenshot",{4,120}},{"official.new",{9,12}}});Require(!changed&&zbox::usage::ReadStore(file).at("official.pin").legacy.opens==7);std::cout<<"PASS new-process replay preserves imported totals\n";return 0;}return Run(argc, argv); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } }
