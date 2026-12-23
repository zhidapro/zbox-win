#include "plugin_package.hpp"
#include "common.hpp"
#include "miniz.h"
#include <fstream>
#include <functional>
#include <iostream>
#include "link_fixtures.hpp"
using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool condition) { if(!condition) throw std::runtime_error("assertion failed"); }
std::string Read(const fs::path& path) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
    Require(bool(file)); LARGE_INTEGER size{}; Require(GetFileSizeEx(file.get(),&size)&&size.QuadPart<1000000);
    std::string bytes(static_cast<size_t>(size.QuadPart),'\0'); DWORD read{};
    Require(ReadFile(file.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)&&read==bytes.size()); return bytes;
}
void Put(std::string& bytes,size_t offset,uint32_t value,size_t width) { for(size_t i=0;i<width;++i) bytes.at(offset+i)=static_cast<char>((value>>(i*8))&255); }
uint32_t Get(const std::string& bytes,size_t offset,size_t width) { uint32_t value=0; for(size_t i=0;i<width;++i) value|=uint32_t(static_cast<unsigned char>(bytes.at(offset+i)))<<(i*8); return value; }
void Write(const fs::path& path,const std::string& bytes) { std::ofstream stream(path,std::ios::binary); Require(bool(stream)); stream.write(bytes.data(),bytes.size()); Require(bool(stream)); }
struct Item { std::string name,data; uint32_t attributes=0100644U<<16; uint16_t flags=0x0800,method=0; };
// Small stored-ZIP fixture builder; independent of miniz's excluded ZIP writer.
std::string Zip(const std::vector<Item>& entries) {
    std::string bytes,central;
    for(const auto& e:entries) {
        auto offset=bytes.size(); auto crc=static_cast<uint32_t>(mz_crc32(0,reinterpret_cast<const unsigned char*>(e.data.data()),e.data.size()));
        std::string local(30,'\0'); Put(local,0,0x04034b50,4); Put(local,4,20,2); Put(local,6,e.flags,2); Put(local,8,e.method,2);
        Put(local,14,crc,4); Put(local,18,static_cast<uint32_t>(e.data.size()),4); Put(local,22,static_cast<uint32_t>(e.data.size()),4); Put(local,26,static_cast<uint32_t>(e.name.size()),2);
        bytes+=local+e.name+e.data;
        std::string header(46,'\0'); Put(header,0,0x02014b50,4); Put(header,4,0x0314,2); Put(header,6,20,2); Put(header,8,e.flags,2); Put(header,10,e.method,2);
        Put(header,16,crc,4); Put(header,20,static_cast<uint32_t>(e.data.size()),4); Put(header,24,static_cast<uint32_t>(e.data.size()),4); Put(header,28,static_cast<uint32_t>(e.name.size()),2); Put(header,38,e.attributes,4); Put(header,42,static_cast<uint32_t>(offset),4);
        central+=header+e.name;
    }
    std::string end(22,'\0'); Put(end,0,0x06054b50,4); Put(end,8,static_cast<uint32_t>(entries.size()),2); Put(end,10,static_cast<uint32_t>(entries.size()),2); Put(end,12,static_cast<uint32_t>(central.size()),4); Put(end,16,static_cast<uint32_t>(bytes.size()),4);
    return bytes+central+end;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    int passed=0,failed=0;
    auto test=[&](const std::string& name,const std::function<void()>& action) { try { action(); ++passed; std::cout<<"PASS "<<name<<'\n'; } catch(const std::exception& error) { ++failed; std::cerr<<"FAIL "<<name<<": "<<error.what()<<'\n'; }
#ifdef ZBOX_PACKAGE_TESTING
        SetPackageTestHook({});
#endif
    };
    try {
        fs::path fixtures=argv[1]; const auto sandbox=fs::temp_directory_path()/(L"zbox-package-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        Require(fs::create_directory(sandbox));
        struct Cleanup { fs::path root; ~Cleanup(){ RemoveDirectoryW((root/L"junction").c_str()); std::error_code error; fs::remove_all(root,error); } } cleanup{sandbox};
        const auto staging=sandbox/L"staging",archive=sandbox/L"input.zbox"; fs::create_directory(staging);
        Write(staging/L"keep.txt","existing staging content");
        auto manifest=Read(fixtures/L"../manifest/legacy.json");
        std::vector<Item> valid={{"manifest.json",manifest},{"bin/tool.exe","payload"}};
        const HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto prepare=[&]{return PreparePluginPackage(archive,staging,host,PackageSource::LocalImport);};
        auto clean=[&]{Require(std::distance(fs::directory_iterator(staging),fs::directory_iterator{})==1&&Read(staging/L"keep.txt")=="existing staging content");};
        auto reject=[&](const std::string& bytes,const std::string& code={}) {
            Write(archive,bytes); bool rejected=false;
            try { auto package=prepare(); } catch(const PackageError& e) { if(!code.empty()&&e.code!=code) throw std::runtime_error("expected "+code+", got "+e.code); rejected=true; }
            catch(const ManifestError&) { Require(code.empty()||code=="manifest"); rejected=true; }
            Require(rejected); clean();
        };
        test("only .zbox files enter package preparation",[&]{
            const auto bytes=Zip(valid);
            for(const auto* name:{L"app.zhplugin",L"app.zip",L"app",L"app.zbox.zip",L"app.zbox.bak"}){
                const auto file=sandbox/name;
                Write(file,bytes);
                for(auto source:{PackageSource::LocalImport,PackageSource::Bundled}){
                    bool rejected=false;
                    try{auto package=PreparePluginPackage(file,staging,host,source);}
                    catch(const PackageError& error){rejected=error.code=="invalid_package_extension";}
                    Require(rejected);clean();
                }
            }
            Require(!IsPluginPackagePath(L"app.zbox:alternate"));
            const auto upper=sandbox/L"app.ZBOX";
            Write(upper,bytes);
            auto package=PreparePluginPackage(upper,staging,host,PackageSource::LocalImport);
            package.Discard();clean();
        });
        test("offline v3 checks every resource and the case of entry paths",[&]{
            const auto json=Read(fixtures/L"../manifest/offline.json");
            const auto icon=Read(fixtures/L"../../../resources/brand.png");
            const auto local=sandbox/L"offline.zbox";
            const std::vector<Item> items={{"manifest.json",json},{"index.html","<script src='app.js'></script>"},
                {"icon.png",icon},{"app.js","void 0;"}};
            auto check=[&](const auto& entries,bool accepted){
                Write(local,Zip(entries));
                bool ok=false;
                try{
                    auto app=PreparePluginPackage(local,staging,{"1.1.2","windows-x86_64",1},PackageSource::LocalImport);
                    const auto preview=app.IconBytes();
                    Require(std::string(preview.begin(),preview.end())==icon);
                    ok=app.Manifest().schemaVersion==3;
                }
                catch(const PackageError&){if(accepted)throw;}
                catch(const ManifestError&){if(accepted)throw;}
                Require(ok==accepted);clean();
            };
            check(items,true);
            for(const auto& bad:std::vector<Item>{{"extra.exe","hidden"},{"extra.app/file.txt","hidden"},
                {"other.htm","<script>alert(1)</script>"},{"other.HTML","<img src='https://example.com/image.png'>"},
                {"extra.css","a{background:url(//example.org/p)}"},{"other.js","#!/bin/sh"},
                {"other.mjs",std::string("x\0x",3)},{"font.woff","bad"},{"test.json","{"},
                {"bad.png",icon.substr(0,40)},{"bad.jpg",icon}}){
                auto entries=items;entries.push_back(bad);check(entries,false);
            }
            auto changed=items;changed[1].name="Index.html";check(changed,false);
        });
        test("stored ZIP prepare and explicit cleanup",[&]{ Write(archive,Zip(valid)); auto package=prepare(); Require(package.Manifest().id=="example.legacy"&&Read(package.Root()/L"bin/tool.exe")=="payload"&&package.Sha256().size()==64); auto root=package.Root(); package.Discard(); package.Discard(); Require(!fs::exists(root)); clean(); });
        test("independent .NET deflate UTF-8 fixture and SHA-256",[&]{ fs::copy_file(fixtures/L"valid-deflate.zbox",archive,fs::copy_options::overwrite_existing); fs::path root; { auto package=prepare(); root=package.Root(); Require(Read(root/L"bin/tool.exe")=="synthetic payload, never executed"&&Read(root/L"资料.txt").size()==1200&&package.Sha256()=="3abd201a12541392581f2a571d83e186ecb1aa3f32f434f77a2cd47e7fd7d8d5"); } Require(!fs::exists(root)); clean(); });
        test("explicit directory after implicit parent",[&]{ auto entries=valid; entries.push_back({"bin/","",0040755U<<16|16}); Write(archive,Zip(entries)); auto package=prepare(); Require(fs::exists(package.Root()/L"bin/tool.exe")); package.Discard(); clean(); });
        test("invalid and truncated ZIP",[&]{reject("not a zip"); auto bytes=Zip(valid); bytes.resize(bytes.size()-10); reject(bytes);});
        test("empty ZIP",[&]{reject(Zip({}),"entry_count");});
        test("missing root manifest",[&]{reject(Zip({{"nested/manifest.json",manifest},{"bin/tool.exe","payload"}}),"missing_manifest");});
        test("manifest budget",[&]{auto entries=valid; entries[0].data=std::string(65537,' '); reject(Zip(entries),"manifest_size");});
        test("manifest rejection cleans extracted files",[&]{auto entries=valid; entries[0].data="{}"; reject(Zip(entries),"manifest");});
        test("host incompatibility cleans extracted files",[&]{Write(archive,Zip(valid)); bool rejected=false; try{auto p=PreparePluginPackage(archive,staging,{"0.1.0","windows-arm64",1},PackageSource::LocalImport);}catch(const ManifestError&){rejected=true;} Require(rejected); clean();});
        for(const auto& name:{"../escape.exe","/escape.exe","C:/escape.exe","//host/share/file","bin\\tool.exe","bin/file:stream","bin/CON.exe","bin/file.","bin/file ","bin//file"}) test(std::string("unsafe entry ")+name,[&]{auto entries=valid; entries.push_back({name,"malicious"}); reject(Zip(entries)); Require(!fs::exists(sandbox/L"escape.exe"));});
        test("NUL and invalid UTF-8 names",[&]{auto entries=valid; entries.push_back({std::string("bad\0name",8),"x"}); reject(Zip(entries)); entries.back().name=std::string("bad\xFF",4); reject(Zip(entries));});
        for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"data.txt","DATA.txt"},{"café.txt","café.txt"},{"Case/a.txt","case/b.txt"},{"same","same/file"},{"bin/tool.exe","bin/tool.exe/child"}}) test("name or prefix collision: "+pair.first,[&]{auto entries=valid; entries.push_back({pair.first,"x"}); entries.push_back({pair.second,"y"}); reject(Zip(entries),"name_collision");});
        test("duplicate manifest rejected",[&]{auto entries=valid; entries.push_back(entries.front()); reject(Zip(entries),"name_collision");});
        test("file directory collision",[&]{auto entries=valid; entries.push_back({"bin/tool.exe/","",0040755U<<16|16}); reject(Zip(entries),"name_collision");});
        test("symlink and special file modes",[&]{for(auto mode:{0120777U,0060644U,0010644U}){auto entries=valid; entries.push_back({"link","outside",mode<<16}); reject(Zip(entries),"link_or_special_entry");}});
        test("DOS reparse attribute",[&]{auto entries=valid; entries.push_back({"link","outside",FILE_ATTRIBUTE_REPARSE_POINT}); reject(Zip(entries),"link_or_special_entry");});
        test("encrypted or unsupported method",[&]{auto entries=valid; entries[1].flags|=1; reject(Zip(entries)); entries=valid; entries[1].method=99; reject(Zip(entries));});
        test("non-UTF8 names are not guessed",[&]{auto entries=valid; entries.push_back({"资料.txt","x",0100644U<<16,0}); reject(Zip(entries),"zip_name_encoding");});
        test("local central names disagree",[&]{auto bytes=Zip(valid); bytes[30]='M'; reject(bytes,"zip_header_mismatch");});
        test("CRC corruption after partial writes cleans staging",[&]{auto bytes=Zip(valid); auto second=30+valid[0].name.size()+valid[0].data.size(); bytes[second+30+valid[1].name.size()]^=1; reject(bytes,"crc_or_decompression");});
        test("declared expanded budget without allocating output",[&]{auto bytes=Zip(valid); auto central=Get(bytes,bytes.size()-6,4); auto next=central+46+valid[0].name.size(); auto local=Get(bytes,next+42,4); Put(bytes,next+10,8,2); Put(bytes,local+8,8,2); Put(bytes,next+24,static_cast<uint32_t>(PluginExpandedLimit+1),4); Put(bytes,local+22,static_cast<uint32_t>(PluginExpandedLimit+1),4); reject(bytes,"expanded_size");});
        test("empty entry CRC is still validated",[&]{auto entries=valid; entries.push_back({"empty",""}); auto bytes=Zip(entries); auto central=Get(bytes,bytes.size()-6,4); auto last=central+46+entries[0].name.size()+46+entries[1].name.size(); auto local=Get(bytes,last+42,4); Put(bytes,last+16,123,4); Put(bytes,local+14,123,4); reject(bytes,"crc_or_decompression");});
        test("empty deflate stream decoded and bounded",[&]{
            auto entries=valid; entries.push_back({"empty",std::string("\x03\x00",2),0100644U<<16,0x0800,8});
            auto bytes=Zip(entries); auto central=Get(bytes,bytes.size()-6,4); auto last=central+46+entries[0].name.size()+46+entries[1].name.size(); auto local=Get(bytes,last+42,4);
            Put(bytes,last+16,0,4); Put(bytes,local+14,0,4); Put(bytes,last+24,0,4); Put(bytes,local+22,0,4);
            Write(archive,bytes); {auto p=prepare(); Require(Read(p.Root()/L"empty").empty());} clean();
            bytes[local+30+entries.back().name.size()]=static_cast<char>(0xff); reject(bytes,"crc_or_decompression");
        });
        test("actual deflate output cannot exceed declared size",[&]{
            auto bytes=Read(fixtures/L"valid-deflate.zbox"); auto central=Get(bytes,bytes.size()-6,4); auto local=Get(bytes,central+42,4);
            Put(bytes,central+16,0,4); Put(bytes,local+14,0,4); Put(bytes,central+24,0,4); Put(bytes,local+22,0,4);
            reject(bytes,"output_size");
        });
        test("trailing compressed bytes are rejected",[&]{
            auto entries=valid; entries.push_back({"empty",std::string("\x03\x00\x00",3),0100644U<<16,0x0800,8});
            auto bytes=Zip(entries); auto central=Get(bytes,bytes.size()-6,4); auto last=central+46+entries[0].name.size()+46+entries[1].name.size(); auto local=Get(bytes,last+42,4);
            Put(bytes,last+16,0,4); Put(bytes,local+14,0,4); Put(bytes,last+24,0,4); Put(bytes,local+22,0,4); reject(bytes,"crc_or_decompression");
        });
        test("signed data descriptor accepted and mismatch rejected",[&]{
            auto bytes=Zip(valid); auto central=Get(bytes,bytes.size()-6,4); auto last=central+46+valid[0].name.size(); auto local=Get(bytes,last+42,4);
            std::string descriptor(16,'\0'); Put(descriptor,0,0x08074b50,4); Put(descriptor,4,Get(bytes,last+16,4),4); Put(descriptor,8,7,4); Put(descriptor,12,7,4);
            Put(bytes,local+6,0x0808,2); Put(bytes,local+14,0,4); Put(bytes,local+18,0,4); Put(bytes,local+22,0,4); Put(bytes,last+8,0x0808,2);
            bytes.insert(central,descriptor); Put(bytes,bytes.size()-6,central+16,4);
            Write(archive,bytes); {auto p=prepare(); Require(Read(p.Root()/L"bin/tool.exe")=="payload");} clean();
            bytes[central+4]^=1; reject(bytes,"zip_header_mismatch");
        });
        test("empty local header cannot disagree with central",[&]{auto entries=valid; entries.push_back({"empty",""}); auto bytes=Zip(entries); auto central=Get(bytes,bytes.size()-6,4); auto last=central+46+entries[0].name.size()+46+entries[1].name.size(); Put(bytes,Get(bytes,last+42,4)+14,1,4); reject(bytes,"zip_header_mismatch");});
        test("unsupported alternate-name extra rejected",[&]{
            auto bytes=Zip(valid); auto central=Get(bytes,bytes.size()-6,4),size=Get(bytes,bytes.size()-10,4); auto extra=central+46+valid[0].name.size();
            bytes.insert(extra,std::string("\x75\x70\x00\x00",4)); Put(bytes,central+30,4,2); Put(bytes,bytes.size()-10,size+4,4); reject(bytes,"unsupported_zip_extra");
        });
        test("self extracting prefix and trailing garbage rejected",[&]{reject("MZ"+Zip(valid));reject(Zip(valid)+"garbage");});
        test("multi disk metadata rejected",[&]{auto bytes=Zip(valid); Put(bytes,bytes.size()-18,1,2);reject(bytes);});
        test("declared entry count budget",[&]{std::vector<Item> entries=valid; for(int i=0;i<4095;++i) entries.push_back({"f"+std::to_string(i),""}); reject(Zip(entries),"entry_count");});
        test("4096 total nodes accepted",[&]{auto entries=valid; for(int i=0;i<4093;++i) entries.push_back({"f"+std::to_string(i),""}); Write(archive,Zip(entries)); auto package=prepare(); package.Discard(); clean();});
        test("implicit nodes are budgeted",[&]{auto entries=valid; for(int i=0;i<2047;++i) entries.push_back({"dir"+std::to_string(i)+"/f",""}); reject(Zip(entries),"path_count");});
        test("oversize archive rejected before allocation",[&]{Write(archive,"x"); fs::resize_file(archive,PluginArchiveLimit+1); bool rejected=false; try{auto p=prepare();}catch(const PackageError& e){rejected=e.code=="archive_size";} Require(rejected); clean();});
        test("source hardlink rejected",[&]{Write(archive,Zip(valid)); auto link=sandbox/L"hardlink"; zbox::test::CreateFileHardLink(link,archive); bool rejected=false; try{auto p=prepare();}catch(const PackageError& e){rejected=e.code=="archive_not_regular";} fs::remove(link); Require(rejected); clean();});
        test("already writable source rejected",[&]{Write(archive,Zip(valid)); Handle writer(CreateFileW(archive.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr)); Require(bool(writer)); bool rejected=false; try{auto p=prepare();}catch(const PackageError& e){rejected=e.code=="archive_open";} Require(rejected); clean();});
        test("staging junction rejected without touching target",[&]{Write(archive,Zip(valid)); auto target=sandbox/L"outside",junction=sandbox/L"junction"; fs::create_directory(target); Write(target/L"keep","safe"); zbox::test::CreateDirectoryJunction(junction,target); bool rejected=false; try{auto p=PreparePluginPackage(archive,junction,host,PackageSource::LocalImport);}catch(const PackageError&){rejected=true;} Require(RemoveDirectoryW(junction.c_str())); Require(rejected&&Read(target/L"keep")=="safe"&&std::distance(fs::directory_iterator(target),fs::directory_iterator{})==1); clean();});
        test("prepared files and directories cannot be replaced",[&]{Write(archive,Zip(valid)); auto p=prepare(); auto root=p.Root(); Require(!MoveFileExW(root.c_str(),(staging/L"renamed").c_str(),0)); Require(!MoveFileExW((root/L"bin").c_str(),(root/L"other").c_str(),0)); Require(!DeleteFileW((root/L"bin/tool.exe").c_str())); Handle writer(CreateFileW((root/L"bin/tool.exe").c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr)); Require(!writer); p.Discard(); clean();});
        test("private staging ACL is protected and limited",[&]{Write(archive,Zip(valid));auto p=prepare();DWORD size=0;GetFileSecurityW(p.Root().c_str(),DACL_SECURITY_INFORMATION,nullptr,0,&size);std::vector<unsigned char> descriptor(size);Require(GetFileSecurityW(p.Root().c_str(),DACL_SECURITY_INFORMATION,descriptor.data(),size,&size));SECURITY_DESCRIPTOR_CONTROL control{};DWORD revision{};Require(GetSecurityDescriptorControl(descriptor.data(),&control,&revision)&&(control&SE_DACL_PROTECTED));BOOL present=FALSE,defaulted=FALSE;PACL acl=nullptr;Require(GetSecurityDescriptorDacl(descriptor.data(),&present,&acl,&defaulted)&&present&&acl&&acl->AceCount==2);p.Discard();clean();});
#ifdef ZBOX_PACKAGE_TESTING
        test("source changed after snapshot cannot alter payload",[&]{Write(archive,Zip(valid)); SetPackageTestHook([&](const char* phase,const fs::path&,uint64_t){if(std::string_view(phase)=="snapshot") Write(archive,"replaced");}); auto p=prepare(); Require(Read(p.Root()/L"bin/tool.exe")=="payload"); p.Discard(); clean();});
        test("write failure after first file cleans only owned files",[&]{Write(archive,Zip(valid)); SetPackageTestHook([](const char* phase,const fs::path& path,uint64_t){if(std::string_view(phase)=="write"&&path.filename()==L"tool.exe") throw PackageError("injected_write_failure");}); bool rejected=false; try{auto p=prepare();}catch(const PackageError& e){rejected=e.code=="injected_write_failure";} Require(rejected); clean();});
        test("exclusive create does not overwrite a competing file",[&]{Write(archive,Zip(valid));fs::path competitor;SetPackageTestHook([&](const char* phase,const fs::path& path,uint64_t){if(std::string_view(phase)=="before_file"&&path.filename()==L"tool.exe"){competitor=path;Write(path,"foreign data");}});fs::path residual;try{auto p=prepare();}catch(const PackageError& e){Require(e.code=="cleanup_failed");residual=e.residualRoot;}Require(!residual.empty()&&Read(competitor)=="foreign data");fs::remove(competitor);fs::remove(competitor.parent_path());fs::remove(residual);clean();});
        test("unexpected file is not removed on cleanup failure",[&]{Write(archive,Zip(valid)); fs::path created; SetPackageTestHook([&](const char* phase,const fs::path& path,uint64_t){if(std::string_view(phase)=="staging"){created=path;Write(path/L"foreign","not owned");throw PackageError("injected");}}); bool rejected=false; try{auto p=prepare();}catch(const PackageError& e){rejected=e.code=="cleanup_failed"&&e.residualRoot==created;} Require(rejected&&Read(created/L"foreign")=="not owned"); fs::remove(created/L"foreign"); fs::remove(created); clean();});
#endif
        clean();
    }catch(const std::exception& error){std::cerr<<"SETUP FAIL "<<error.what()<<'\n';return 2;}
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
