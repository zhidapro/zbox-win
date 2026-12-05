#include "web_export.hpp"
#include "web_services.hpp"
#include <fstream>
#include <future>
#include <iostream>
using namespace zbox;
using namespace zbox::webservices;
namespace fs=std::filesystem;
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
template<class F> void Reject(F action){bool rejected=false;try{action();}catch(...){rejected=true;}Require(rejected,"invalid export accepted");}
int main(){try{
    ComApartment apartment;auto root=fs::temp_directory_path()/(L"zbox-image-export-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    auto business=root/L"business",output=root/L"output";fs::create_directories(business);fs::create_directories(output);
    for(const auto* name:{"", ".", "..", "../x", "x\\a", "a:b", "a?b", "a|b", "a<b", "a*b", "a\"b", "a.", "a ", "CON", "con.jpg", "NUL.png", "LPT9.txt", "COM¹.webp", "CONIN$", "a\nb"})Require(!ValidExportName(name),"unsafe Windows filename admitted");
    Require(ValidExportName("中文_01.jpg")&&ValidExportName("photo.CON.png")&&ValidExportName("com10.jpg"),"valid filename rejected");
    ExportDirectory session(business);const std::vector<unsigned char> bytes={'a','b','c'};
    Reject([&]{session.Write("photo.jpg",bytes);});session.Select(output);
    std::ofstream(output/L"photo.jpg",std::ios::binary)<<"original";
    Require(session.Write("photo.jpg",bytes)=="photo-1.jpg","collision suffix");Require(session.Write("photo.jpg",bytes)=="photo-2.jpg","second collision");
    Require(Read(output/L"photo.jpg")=="original"&&Read(output/L"photo-1.jpg")=="abc","no overwrite and exact bytes");
    fs::create_directory(output/L"directory.png");Require(session.Write("directory.png",bytes)=="directory-1.png","directory collision");
    Reject([&]{session.Write("CON.jpg",bytes);});Require(!fs::exists(business/L"export-pending.txt"),"success removes journal");
    session.Finish();Reject([&]{session.Write("photo.jpg",bytes);});
    auto write=[&]{ExportDirectory other(business);other.Select(output);return other.Write("parallel.png",bytes);};
    // Separate business journals, as separate plugin instances would have; target collision is atomic.
    auto otherBusiness=root/L"other-business";fs::create_directory(otherBusiness);
    auto first=std::async(std::launch::async,[&]{ComApartment a;return write();});ExportDirectory other(otherBusiness);other.Select(output);auto name=other.Write("parallel.png",bytes);Require(first.get()!=name,"concurrent outputs must not replace");
    auto pending=output/L".zbox-export-10000000-0000-4000-8000-000000000001";std::ofstream(pending)<<"partial";std::ofstream(business/L"export-pending.txt",std::ios::binary)<<Utf8(pending.wstring());
    ExportDirectory recovered(business);Require(!fs::exists(pending)&&!fs::exists(business/L"export-pending.txt"),"interrupted temp recovery");
    auto original=output/L"user.jpg";std::ofstream(original)<<"keep";std::ofstream(business/L"export-pending.txt",std::ios::binary)<<Utf8(original.wstring());Reject([&]{ExportDirectory invalid(business);});Require(Read(original)=="keep","invalid journal must not remove originals");fs::remove(business/L"export-pending.txt");
    PluginManifest manifest;manifest.id="example.export";manifest.capabilities={"file.export","settings.open"};Services service(nullptr,manifest,business,root);
    auto call=[&](const char* method,const std::string& value){auto doc=yyjson_read(value.data(),value.size(),0);Require(doc!=nullptr,"fixture JSON");try{auto result=service.Call(method,yyjson_doc_get_root(doc));yyjson_doc_free(doc);return result;}catch(...){yyjson_doc_free(doc);throw;}};
    auto token=call("transfer.begin","{\"size\":3}");Reject([&]{call("transfer.append","{\"id\":"+token+",\"offset\":1,\"data\":\"YWJj\"}");});
    Reject([&]{call("file.write","{\"name\":\"x.png\",\"transfer\":"+token+"}");});call("transfer.append","{\"id\":"+token+",\"offset\":0,\"data\":\"YWJj\"}");
    Reject([&]{call("transfer.begin","{\"size\":20971521}");});call("file.finish","{}");Reject([&]{call("transfer.chunk","{\"id\":"+token+",\"offset\":0}");});
    auto incomplete=call("transfer.begin","{\"size\":1}");
    Reject([&]{call("file.save","{\"name\":\"query.sql\",\"transfer\":"+incomplete+"}");});
    call("transfer.append","{\"id\":"+incomplete+",\"offset\":0,\"data\":\"YQ==\"}");
    Reject([&]{call("file.save","{\"name\":\"invalid.txt\",\"transfer\":"+incomplete+"}");});
    Reject([&]{call("transfer.chunk","{\"id\":"+incomplete+",\"offset\":0}");});
    PluginManifest deniedManifest;deniedManifest.id="example.denied";Services denied(nullptr,deniedManifest,root/L"denied",root);auto doc=yyjson_read("{}",2,0);Reject([&]{denied.Call("file.choose",yyjson_doc_get_root(doc));});Reject([&]{denied.Call("file.save",yyjson_doc_get_root(doc));});yyjson_doc_free(doc);
    std::cout<<"PASS filename, no overwrite, collisions, concurrency, exact bytes, journal recovery, capability, transfer budget/offset/completion and finish cleanup\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
