#include "web_services.hpp"
#include "host_preferences.hpp"
#include "host_web_settings.hpp"
#include "host_prompt_settings.hpp"
#include "io_path.hpp"
#include <shobjidl.h>
#include <shellapi.h>
#include <wrl.h>
#include <wincrypt.h>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <set>
#include <cstdio>

namespace zbox::webservices {
namespace {
namespace fs=std::filesystem;
using Doc=std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)>;
[[noreturn]] void Fail(const char* code){throw std::runtime_error(code);}
Doc Parse(std::string_view text){Doc result(yyjson_read(text.data(),text.size(),0),yyjson_doc_free);if(!result)Fail("invalid_arguments");return result;}
std::string Text(yyjson_val* value){if(!yyjson_is_str(value))Fail("invalid_arguments");return {yyjson_get_str(value),yyjson_get_len(value)};}
std::string Get(yyjson_val* object,const char* key){return Text(yyjson_obj_get(object,key));}
size_t Number(yyjson_val* object,const char* key){auto v=yyjson_obj_get(object,key);if(!yyjson_is_uint(v))Fail("invalid_arguments");return static_cast<size_t>(yyjson_get_uint(v));}
std::string UUID(){GUID id{};if(FAILED(CoCreateGuid(&id)))Fail("archive_failed");wchar_t buffer[40]{};StringFromGUID2(id,buffer,40);auto s=Utf8(std::wstring(buffer+1,36));std::transform(s.begin(),s.end(),s.begin(),[](char c){return static_cast<char>(tolower(c));});return s;}
bool ValidID(std::string_view id){if(id.size()!=36)return false;for(size_t i=0;i<id.size();++i){if(i==8||i==13||i==18||i==23){if(id[i]!='-')return false;}else if(!isxdigit(static_cast<unsigned char>(id[i])))return false;}return true;}
std::string ID(yyjson_val* value,const char* key){auto id=Get(value,key);if(!ValidID(id))Fail("invalid_arguments");return id;}
void Safe(const fs::path& path){if(!path.is_absolute())Fail("unsafe_entry");fs::path cursor;for(const auto& part:path.lexically_normal()){cursor/=part;auto a=GetFileAttributesW(IoPath(cursor).c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT))Fail("unsafe_entry");}}
void TreeSafe(const fs::path& root){
    Safe(root);
    const auto tree=IoPath(root,true);
    for(const auto& item:fs::recursive_directory_iterator(tree)){
        Safe(root/item.path().lexically_relative(tree));
        if(!item.is_regular_file()&&!item.is_directory())Fail("unsafe_entry");
    }
}
Bytes Read(const fs::path& path,size_t limit=Services::ItemLimit){Safe(path);auto size=fs::file_size(IoPath(path));if(size>limit)Fail("transfer_failed");Bytes bytes(static_cast<size_t>(size));std::ifstream in(IoPath(path),std::ios::binary);if(!in||(!bytes.empty()&&!in.read(reinterpret_cast<char*>(bytes.data()),bytes.size())))Fail("archive_failed");return bytes;}
std::string ReadText(const fs::path& path,size_t limit=Services::ItemLimit){auto bytes=Read(path,limit);return {bytes.begin(),bytes.end()};}
std::string ReadOfflineText(const fs::path& path,size_t limit){
    Safe(path);
    Handle input(CreateFileW(IoPath(path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!input){
        auto code=GetLastError();
        if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)return "null";
        Fail("storage_unavailable");
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(input.get(),&info)||info.nNumberOfLinks!=1||
       (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE)))Fail("unsafe_entry");
    if(info.nFileSizeHigh||info.nFileSizeLow>limit)Fail("too_large");
    std::string bytes(info.nFileSizeLow,'\0');DWORD count{};
    if(!ReadFile(input.get(),bytes.data(),info.nFileSizeLow,&count,nullptr)||count!=info.nFileSizeLow)Fail("storage_unavailable");
    if(Utf8(Wide(bytes))!=bytes)Fail("invalid_text");
    return Quote(bytes);
}
// Project the post-write inventory before creating anything. Declared roots
// are free, nested folders and the destination itself each cost one item.
void CheckStorageQuota(const fs::path& base,const std::vector<std::string>& directories,
                       const fs::path& relative,size_t bytes,bool offline){
    constexpr size_t byteLimit=32*1024*1024;
    if(bytes>byteLimit)Fail("quota_exceeded");
    size_t count=0;
    const auto target=base/relative;
    if(offline){
        Safe(target);
        auto current=base;
        for(const auto& part:relative){
            current/=part;
            if(current.parent_path()!=base&&!fs::exists(IoPath(current)))++count;
        }
    }
    for(const auto& dir:directories){
        const auto folder=base/Wide(dir);
        Safe(folder);
        const auto tree=IoPath(folder,true);
        if(!fs::exists(tree))continue;
        for(const auto& file:fs::recursive_directory_iterator(tree)){
            const auto path=folder/file.path().lexically_relative(tree);
            Safe(path);
            if(++count>4096)Fail("quota_exceeded");
            if(file.is_regular_file()&&path!=target){
                auto size=file.file_size();
                if(size>byteLimit-bytes)Fail("quota_exceeded");
                bytes+=size;
            }
        }
    }
}
void Write(const fs::path& path,std::span<const unsigned char> bytes){Safe(path);fs::create_directories(IoPath(path.parent_path()));Safe(path.parent_path());auto temp=path.parent_path()/(L".writing-"+Wide(UUID()));HANDLE file=CreateFileW(IoPath(temp).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)Fail("archive_failed");DWORD written{};bool ok=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file);CloseHandle(file);if(!ok||!MoveFileExW(IoPath(temp).c_str(),IoPath(path).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){DeleteFileW(IoPath(temp).c_str());Fail("archive_failed");}}
void WriteText(const fs::path& path,std::string_view text){Write(path,{reinterpret_cast<const unsigned char*>(text.data()),text.size()});}
std::string SaveTextFile(HWND owner,const std::string& suggested,const Bytes& bytes,std::function<void()>* cancel){
    if(cancel&&*cancel)Fail("busy");
    if(!(cancel?ValidOfflineExport(suggested):ValidExportName(suggested)))Fail("invalid_filename");
    const auto name=Wide(suggested);
    const auto extension=fs::path(name).extension().wstring();
    if(!cancel&&extension!=L".json"&&extension!=L".sql")Fail("invalid_filename");
    const auto pattern=L"*"+extension;
    const COMDLG_FILTERSPEC filter{cancel?extension.c_str()+1:extension==L".sql"?L"SQL":L"JSON",pattern.c_str()};
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))Fail("file_export_failed");
    DWORD options{};
    if(FAILED(dialog->GetOptions(&options))||
       FAILED(dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_OVERWRITEPROMPT|FOS_PATHMUSTEXIST|FOS_STRICTFILETYPES))||
       FAILED(dialog->SetFileTypes(1,&filter))||FAILED(dialog->SetDefaultExtension(extension.c_str()+1))||
       FAILED(dialog->SetFileName(name.c_str())))Fail("file_export_failed");
    // Show runs a nested message loop. A host revocation during that loop
    // closes the picker and invalidates the selection before any write.
    bool revoked=false;
    if(cancel)*cancel=[&]{revoked=true;dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));};
    auto shown=dialog->Show(owner);
    if(cancel)*cancel={};
    if(revoked)Fail("permission_revoked");
    if(shown==HRESULT_FROM_WIN32(ERROR_CANCELLED))Fail("cancelled");
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR selected{};
    if(FAILED(shown)||FAILED(dialog->GetResult(&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&selected)))Fail("file_export_failed");
    fs::path path(selected);
    CoTaskMemFree(selected);
    if(cancel&&(!ValidOfflineExport(Utf8(path.filename().wstring()))||
               _wcsicmp(path.extension().c_str(),extension.c_str())!=0))Fail("invalid_filename");
    try{Write(path,bytes);}catch(const std::exception&){Fail("file_export_failed");}
    return Quote(Utf8(path.filename().wstring()));
}
void RemoveTree(const fs::path& path){if(fs::exists(IoPath(path))){TreeSafe(path);fs::remove_all(IoPath(path,true));}}
Handle LockArchive(const fs::path& business,std::stop_token stop={}){
    auto path=business/L".archive.lock";
    Safe(path);
    const auto deadline=GetTickCount64()+2000;
    do{
        if(stop.stop_requested())Fail("cancelled");
        Handle lock(CreateFileW(IoPath(path).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(lock){
            FILE_ATTRIBUTE_TAG_INFO info{};
            if(!GetFileInformationByHandleEx(lock.get(),FileAttributeTagInfo,&info,sizeof(info))||
                (info.FileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)))Fail("unsafe_entry");
            return lock;
        }
        if(GetLastError()!=ERROR_SHARING_VIOLATION)break;
        Sleep(20);
    }while(GetTickCount64()<deadline);
    Fail("archive_failed");
}
fs::path Relative(const std::string& key){auto path=ValidatePluginRelativePath(key,"archive.path");if(key.size()>512)Fail("invalid_arguments");for(const auto& component:path)if(component.wstring().starts_with(L".zbox-"))Fail("invalid_arguments");return path;}
constexpr auto Marker="zBox document archive 1\n";
void Prepare(const fs::path& root){Safe(root);if(fs::exists(IoPath(root))){if(!fs::is_directory(IoPath(root)))Fail("directory_unavailable");if(!fs::exists(IoPath(root/L".zbox-document-archive"))&&!fs::is_empty(IoPath(root)))Fail("archive_failed");}fs::create_directories(IoPath(root));auto marker=root/L".zbox-document-archive";if(fs::exists(IoPath(marker))){if(ReadText(marker,100)!=Marker)Fail("archive_failed");}else WriteText(marker,Marker);Safe(root/L"documents");fs::create_directories(IoPath(root/L"documents"));}
std::string Base64(std::span<const unsigned char> bytes){DWORD size{};if(!CryptBinaryToStringA(bytes.data(),static_cast<DWORD>(bytes.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&size))Fail("transfer_failed");std::string result(size,'\0');if(!CryptBinaryToStringA(bytes.data(),static_cast<DWORD>(bytes.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,result.data(),&size))Fail("transfer_failed");result.resize(size);if(!result.empty()&&result.back()=='\0')result.pop_back();return result;}
Bytes Decode(const std::string& text){if(text.size()>((Services::ChunkLimit+2)/3)*4)Fail("transfer_failed");DWORD size{};if(!CryptStringToBinaryA(text.data(),static_cast<DWORD>(text.size()),CRYPT_STRING_BASE64|CRYPT_STRING_STRICT,nullptr,&size,nullptr,nullptr)||size>Services::ChunkLimit)Fail("transfer_failed");Bytes bytes(size);if(!CryptStringToBinaryA(text.data(),static_cast<DWORD>(text.size()),CRYPT_STRING_BASE64|CRYPT_STRING_STRICT,bytes.data(),&size,nullptr,nullptr))Fail("transfer_failed");return bytes;}
double Now(){return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count()-978307200;}
std::string Metadata(const std::string& id,const std::string& title,const std::string& revision,bool draft){return "{\"id\":"+Quote(id)+",\"title\":"+Quote(title)+",\"revision\":"+Quote(revision)+",\"updatedAt\":"+std::to_string(Now())+",\"kind\":"+Quote(draft?"draft":"version")+"}";}
std::string DocumentJSON(yyjson_val* item){auto id=Get(item,"id"),revision=Get(item,"revision");if(!ValidID(id)||!ValidID(revision)||!yyjson_is_num(yyjson_obj_get(item,"updatedAt")))Fail("archive_failed");auto kind=yyjson_obj_get(item,"kind");return "{\"id\":"+Quote(id)+",\"title\":"+Quote(Get(item,"title"))+",\"revision\":"+Quote(revision)+",\"updatedAt\":"+std::to_string(yyjson_get_num(yyjson_obj_get(item,"updatedAt")))+(yyjson_is_str(kind)?",\"kind\":"+Quote(Text(kind)):"")+"}";}
struct DatedRow { double updated; std::string json; };
std::string Array(std::vector<DatedRow> rows){
    std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.updated>b.updated;});
    std::string out="[";
    for(const auto& row:rows){if(out.size()>1)out+=',';out+=row.json;}
    return out+"]";
}
void Title(const std::string& title){auto wide=Wide(title);if(wide.empty()||wide.size()>200||wide.find_first_not_of(L" \r\n\t")==std::wstring::npos||wide.find(L'\0')!=std::wstring::npos)Fail("invalid_arguments");}
}
std::string Quote(std::string_view text){std::string out="\"";for(unsigned char c:text){if(c=='"'||c=='\\'){out+='\\';out+=static_cast<char>(c);}else if(c<32){char b[7];sprintf_s(b,"\\u%04x",c);out+=b;}else out+=static_cast<char>(c);}return out+"\"";}
std::string ClipboardHTML(std::string_view html){
    const std::string before="<html><body><!--StartFragment-->",after="<!--EndFragment--></body></html>";
    const char* format="Version:0.9\r\nStartHTML:%010llu\r\nEndHTML:%010llu\r\nStartFragment:%010llu\r\nEndFragment:%010llu\r\n";
    char header[200];sprintf_s(header,format,0ull,0ull,0ull,0ull);auto start=static_cast<unsigned long long>(strlen(header)),fragment=start+before.size(),end=fragment+html.size();sprintf_s(header,format,start,end+after.size(),fragment,end);return header+before+std::string(html)+after;
}
void WriteRichClipboard(HWND owner,std::string_view html,std::string_view text){
    auto htmlData=ClipboardHTML(html);auto plain=Wide(std::string(text));auto format=RegisterClipboardFormatW(L"HTML Format");if(!format)Fail("clipboard_failed");
    auto allocate=[](const void* source,size_t size){auto handle=GlobalAlloc(GMEM_MOVEABLE,size);if(!handle)Fail("clipboard_failed");auto target=GlobalLock(handle);if(!target){GlobalFree(handle);Fail("clipboard_failed");}memcpy(target,source,size);GlobalUnlock(handle);return handle;};
    auto rich=allocate(htmlData.c_str(),htmlData.size()+1);HGLOBAL unicode{};try{unicode=allocate(plain.c_str(),(plain.size()+1)*sizeof(wchar_t));}catch(...){GlobalFree(rich);throw;}
    if(!OpenClipboard(owner)){GlobalFree(rich);GlobalFree(unicode);Fail("clipboard_failed");}bool ok=EmptyClipboard()!=FALSE;if(ok&&SetClipboardData(format,rich))rich=nullptr;else ok=false;if(ok&&SetClipboardData(CF_UNICODETEXT,unicode))unicode=nullptr;else ok=false;CloseClipboard();if(rich)GlobalFree(rich);if(unicode)GlobalFree(unicode);if(!ok)Fail("clipboard_failed");
}
Services::Services(HWND window,const PluginManifest& app,const fs::path& directory,const fs::path& defaultParent):business(directory),archiveName("zBox-"+app.id),manifest(app),owner(window){Safe(business);fs::create_directories(IoPath(business));if(app.schemaVersion==3)return;auto selection=business/L"archive-location.txt";archive=fs::exists(IoPath(selection))?fs::path(Wide(ReadText(selection,32768))):defaultParent/Wide(archiveName);Safe(archive);}
bool Services::Has(const std::string& capability)const{return std::find(manifest.capabilities.begin(),manifest.capabilities.end(),capability)!=manifest.capabilities.end();}
fs::path Services::Archive(){
    const auto selection=business/L"archive-location.txt";
    const bool configured=fs::exists(IoPath(selection));
    if(configured)archive=fs::path(Wide(ReadText(selection,32768)));
    Safe(archive);
    if(!fs::exists(IoPath(archive))&&(configured||fs::exists(IoPath(business/L"archive-initialized"))))Fail("archive_missing");
    Prepare(archive);
    if(!fs::exists(IoPath(business/L"archive-initialized")))WriteText(business/L"archive-initialized","");
    return archive;
}
static DatedRow Pointer(const fs::path& documents,const std::string& id){
    if(!ValidID(id))Fail("invalid_arguments");
    auto doc=Parse(ReadText(documents/Wide(id)/L"current.json",65536));
    auto root=yyjson_doc_get_root(doc.get()),item=yyjson_obj_get(root,"document");
    if(!yyjson_is_obj(item)||Number(root,"format")!=1||Get(item,"id")!=id)Fail("archive_failed");
    auto json=DocumentJSON(item);
    return {yyjson_get_num(yyjson_obj_get(item,"updatedAt")),std::move(json)};
}
std::string Services::ListArticles(std::stop_token stop){
    if(!Has("archive.manage"))Fail("permission_denied");
    auto lock=LockArchive(business,stop);
    const auto documents=Archive()/L"documents";
    std::vector<DatedRow> rows;
    for(const auto& entry:fs::directory_iterator(IoPath(documents))){
        if(stop.stop_requested())Fail("cancelled");
        auto id=Utf8(entry.path().filename().wstring());
        if(ValidID(id))rows.push_back(Pointer(documents,id));
    }
    return Array(std::move(rows));
}
std::string Services::Insert(Bytes bytes,const std::string& mime){if(bytes.size()>ItemLimit||reserved+bytes.size()>TotalLimit||transfers.size()>=CountLimit)Fail("transfer_failed");auto id=UUID();auto size=bytes.size();reserved+=size;transfers.emplace(id,Transfer{size,std::move(bytes)});return "{\"id\":"+Quote(id)+",\"size\":"+std::to_string(size)+(mime.empty()?"":",\"mime\":"+Quote(mime))+"}";}
std::string Services::Save(yyjson_val* value,bool reusing){
    auto id=ID(value,"id"),title=Get(value,"title");
    Title(title);
    auto files=yyjson_obj_get(value,"files"),retained=yyjson_obj_get(value,"retained");
    if(!yyjson_is_obj(files)||(reusing&&!yyjson_is_arr(retained)))Fail("invalid_arguments");
    auto count=yyjson_obj_size(files)+(reusing?yyjson_arr_size(retained):0);
    if(!count||count>CountLimit)Fail("invalid_arguments");
    const auto expected=reusing?ID(value,"baseRevision"):std::string{};
    auto root=Archive(),folder=root/L"documents"/Wide(id);
    const bool isNew=!fs::exists(IoPath(folder)),draft=yyjson_is_true(yyjson_obj_get(value,"draft"));
    std::string base,oldDraft;
    if(!isNew){
        auto old=Parse(Pointer(root/L"documents",id).json);auto item=yyjson_doc_get_root(old.get());
        base=Get(item,"revision");
        auto kind=yyjson_obj_get(item,"kind");
        if(yyjson_is_str(kind)&&Text(kind)=="draft")oldDraft=base;
    }
    if(reusing&&expected!=base)Fail("archive_revision_changed");
    const auto revision=UUID();
    const auto work=isNew?root/L"documents"/(L".creating-"+Wide(UUID())):folder;
    const auto stage=work/L"revisions"/(L".staging-"+Wide(revision));
    const auto destination=work/L"revisions"/Wide(revision);
    Safe(stage);
    std::vector<std::string> used;
    try{
        fs::create_directories(IoPath(stage));
        size_t i,n,total=0;
        yyjson_val *key,*item;
        std::set<std::wstring> paths;
        auto addPath=[&](const std::string& name){
            auto path=Relative(name);
            auto folded=path.generic_wstring();
            CharLowerBuffW(folded.data(),static_cast<DWORD>(folded.size()));
            if(!paths.insert(folded).second)Fail("invalid_arguments");
            return path;
        };
        yyjson_obj_foreach(files,i,n,key,item){
            auto path=addPath(Text(key));
            auto transfer=Text(item);
            auto found=transfers.find(transfer);
            if(found==transfers.end()||found->second.bytes.size()!=found->second.expected)Fail("transfer_failed");
            total+=found->second.expected;
            if(reusing&&total>TotalLimit)Fail("transfer_failed");
            Write(stage/path,found->second.bytes);
            used.push_back(transfer);
        }
        if(reusing)yyjson_arr_foreach(retained,i,n,item){
            auto path=addPath(Text(item)),source=folder/L"revisions"/Wide(base)/path;
            Safe(source);
            if(!fs::is_regular_file(IoPath(source)))Fail("archive_resource_missing");
            auto size=fs::file_size(IoPath(source));
            if(size>ItemLimit||size>TotalLimit-total)Fail("transfer_failed");
            total+=static_cast<size_t>(size);
            Write(stage/path,Read(source));
        }
        auto metadata=Metadata(id,title,revision,draft);
        WriteText(stage/L".zbox-revision.json",metadata);
        fs::rename(IoPath(stage),IoPath(destination));
        WriteText(work/L"current.json","{\"format\":1,\"document\":"+metadata+"}");
        if(isNew)fs::rename(IoPath(work),IoPath(folder));
        for(const auto& transfer:used){
            auto found=transfers.find(transfer);
            if(found!=transfers.end()){reserved-=found->second.expected;transfers.erase(found);}
        }
        if(!oldDraft.empty())try{RemoveTree(folder/L"revisions"/Wide(oldDraft));}catch(...){/* The new pointer is committed. */}
        return metadata;
    }catch(...){
        if(isNew)RemoveTree(work);
        else{RemoveTree(stage);RemoveTree(destination);}
        throw;
    }
}
std::string Services::Choose(bool migrate){
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))Fail("directory_unavailable");DWORD options{};dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);auto shown=dialog->Show(owner);if(shown==HRESULT_FROM_WIN32(ERROR_CANCELLED))Fail("cancelled");if(FAILED(shown))Fail("directory_unavailable");Microsoft::WRL::ComPtr<IShellItem> item;dialog->GetResult(&item);PWSTR name{};if(!item||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&name)))Fail("directory_unavailable");fs::path parent(name);CoTaskMemFree(name);auto destination=(parent/Wide(archiveName)).lexically_normal();Safe(destination);
    auto lock=LockArchive(business);
    const auto selection=business/L"archive-location.txt";
    if(fs::exists(IoPath(selection)))archive=fs::path(Wide(ReadText(selection,32768)));
    if(destination==archive)return Quote(Utf8(Archive().wstring()));
    if(migrate&&fs::exists(IoPath(archive))){
        auto inside=[](const fs::path& a,const fs::path& b){auto aa=a.wstring(),bb=b.wstring()+L"\\";return aa.size()>=bb.size()&&_wcsnicmp(aa.c_str(),bb.c_str(),bb.size())==0;};
        if(inside(destination,archive)||inside(archive,destination))Fail("nested_destination");
        if(fs::exists(IoPath(destination)))Fail("destination_exists");
        Prepare(archive);
        TreeSafe(archive);
        const auto stage=parent/(L".zbox-migration-"+Wide(UUID()));
        const auto sourceTree=IoPath(archive,true);
        try{
            fs::copy(sourceTree,IoPath(stage,true),fs::copy_options::recursive);
            TreeSafe(stage);
            for(const auto& entry:fs::recursive_directory_iterator(sourceTree)){
                const auto relative=entry.path().lexically_relative(sourceTree), copy=stage/relative;
                if(entry.is_directory()){
                    if(!fs::is_directory(IoPath(copy)))Fail("migration_verification_failed");
                }else if(Read(archive/relative)!=Read(copy))Fail("migration_verification_failed");
            }
            fs::rename(IoPath(stage),IoPath(destination));
        }catch(...){RemoveTree(stage);throw;}
    }else if(migrate&&(fs::exists(IoPath(business/L"archive-initialized"))||fs::exists(IoPath(business/L"archive-location.txt")))&&!fs::exists(IoPath(destination/L".zbox-document-archive")))Fail("archive_missing");
    Prepare(destination);WriteText(business/L"archive-location.txt",Utf8(destination.wstring()));WriteText(business/L"archive-initialized","");archive=destination;return Quote(Utf8(archive.wstring()));
}
void Services::RevokeTransfers(){
    transfers.clear();reserved=0;
    if(cancelSave){auto cancel=std::exchange(cancelSave,{});cancel();}
}
std::string Services::Call(const std::string& method,yyjson_val* value){
    const bool offline=manifest.schemaVersion==3;
    if(offline){
        if(method=="transfer.begin"||method=="transfer.append"||method=="transfer.discard"||method=="file.save"){
            if(!Has("file.export"))Fail("permission_denied");
        }else if(method!="storage.readText"&&method!="storage.writeText")Fail("unsupported_capability");
    }
    if(method.starts_with("file.")){
        if(!Has("file.export"))Fail("permission_denied");
        if(method=="file.save"){
            auto name=Get(value,"name"),id=Get(value,"transfer");
            auto it=transfers.find(id);
            if(it==transfers.end()||it->second.bytes.size()!=it->second.expected)Fail("transfer_failed");
            auto bytes=std::move(it->second.bytes);
            reserved-=it->second.expected;
            transfers.erase(it);
            return SaveTextFile(owner,name,bytes,offline?&cancelSave:nullptr);
        }
        if(!exports)exports=std::make_unique<ExportDirectory>(business);
        if(method=="file.choose"){exports->Choose(owner);return "true";}
        if(method=="file.finish"){exports->Finish();transfers.clear();reserved=0;return "true";}
        if(method=="file.write"){
            auto name=Get(value,"name"),id=Get(value,"transfer");auto it=transfers.find(id);
            if(it==transfers.end()||it->second.expected!=it->second.bytes.size())Fail("transfer_failed");
            auto result=exports->Write(name,it->second.bytes);reserved-=it->second.expected;transfers.erase(it);return Quote(result);
        }Fail("unknown_method");
    }
    if(method.starts_with("archive.")&&!Has("archive.manage"))Fail("permission_denied");
    if(method.starts_with("storage.")&&!Has(method))Fail("permission_denied");
    if(method=="clipboard.writeRichText"&&!Has(method))Fail("permission_denied");
    if(method.starts_with("transfer.")&&!Has("archive.manage")&&!Has("clipboard.writeRichText")&&!Has("network.image")&&!Has("storage.writeText")&&!Has("file.export"))Fail("permission_denied");
    const size_t documentLimit=offline?128*1024:manifest.id=="official.prompt-library"?8*1024*1024:
        manifest.id=="official.hot-news"?4*1024*1024:
        manifest.web&&manifest.web->storageRoot=="business"?128*1024:1024*1024;
    const size_t transferLimit=manifest.id=="official.prompt-library"||manifest.id=="official.hot-news"?documentLimit:128*1024;
    if(method=="transfer.begin"){auto size=Number(value,"size");if(size>(Has("archive.manage")||Has("clipboard.writeRichText")||Has("network.image")||Has("file.export")?ItemLimit:transferLimit)||reserved+size>TotalLimit||transfers.size()>=CountLimit)Fail("transfer_failed");auto id=UUID();transfers.emplace(id,Transfer{size,{}});reserved+=size;return Quote(id);}
    if(method.starts_with("transfer.")||method=="clipboard.writeRichText"){
        auto token=[&](const std::string& id)->Transfer&{auto it=transfers.find(id);if(it==transfers.end())Fail("transfer_failed");return it->second;};auto discard=[&](const std::string& id){auto it=transfers.find(id);if(it!=transfers.end()){reserved-=it->second.expected;transfers.erase(it);}};
        if(method=="clipboard.writeRichText"){auto html=Get(value,"html"),text=Get(value,"text");auto& h=token(html);auto& t=token(text);if(h.expected!=h.bytes.size()||t.expected!=t.bytes.size())Fail("transfer_failed");WriteRichClipboard(owner,{reinterpret_cast<const char*>(h.bytes.data()),h.bytes.size()},{reinterpret_cast<const char*>(t.bytes.data()),t.bytes.size()});discard(html);discard(text);return "true";}
        auto id=Get(value,"id");if(method=="transfer.discard"){discard(id);return "true";}auto& entry=token(id);auto offset=Number(value,"offset");if(method=="transfer.append"){auto bytes=Decode(Get(value,"data"));if(bytes.empty()||offset!=entry.bytes.size()||offset+bytes.size()>entry.expected)Fail("transfer_failed");entry.bytes.insert(entry.bytes.end(),bytes.begin(),bytes.end());return "true";}if(method=="transfer.chunk"){if(entry.expected!=entry.bytes.size()||offset>entry.bytes.size())Fail("transfer_failed");auto end=std::min(offset+ChunkLimit,entry.bytes.size());return "{\"data\":"+Quote(Base64(std::span(entry.bytes).subspan(offset,end-offset)))+",\"next\":"+std::to_string(end)+",\"size\":"+std::to_string(entry.bytes.size())+"}";}Fail("unknown_method");
    }
    if(method.starts_with("storage.")){
        auto key=Get(value,"path");
        // Offline storage has its own root. The shorter archive key limit
        // and reserved archive metadata names only apply to legacy services.
        fs::path relative;
        try{relative=offline?ValidatePluginRelativePath(key,"storage.path"):Relative(key);}
        catch(const ManifestError&){if(!offline)throw;Fail("permission_denied");}
        auto directory=Utf8(relative.begin()->wstring());
        if(!manifest.web||std::find(manifest.web->storageDirectories.begin(),manifest.web->storageDirectories.end(),directory)==manifest.web->storageDirectories.end()||std::distance(relative.begin(),relative.end())<2)Fail("permission_denied");
        auto base=!offline&&manifest.web->storageRoot=="business"?business:business/L"web-storage",path=base/relative;
        const size_t limit=documentLimit;
        if(manifest.id=="official.prompt-library"&&key!="prompts/library.json")Fail("permission_denied");
        if(manifest.id=="official.hot-news"){
            const auto& feeds=websettings::Feeds;
            const bool allowed=std::any_of(std::begin(feeds),std::end(feeds),[&](const auto& feed){
                return std::string_view(feed.id)!="x"&&key==std::string("cache/")+feed.id+".json";
            });
            if(!allowed)Fail("permission_denied");
        }
        if(method=="storage.readText"){
            if(offline)return ReadOfflineText(path,limit);
            if(!fs::exists(IoPath(path)))return "null";
            auto text=ReadText(path,limit);Wide(text);return Quote(text);
        }
        if(method=="storage.writeText"){
            auto transfer=yyjson_obj_get(value,"transfer");std::string content,token;
            if(offline&&transfer)Fail("invalid_arguments");
            if(transfer){token=Text(transfer);auto found=transfers.find(token);if(found==transfers.end()||found->second.expected!=found->second.bytes.size())Fail("transfer_failed");content.assign(found->second.bytes.begin(),found->second.bytes.end());}else content=Get(value,"text");
            if(content.size()>limit)Fail(offline?"too_large":"transfer_failed");Wide(content);
            if(manifest.id=="official.prompt-library")promptsettings::Validate(content);
            std::optional<websettings::NewsCacheLock> cacheLock;
            if(manifest.id=="official.hot-news"){
                cacheLock.emplace();
                const auto doc=Parse(content);
                auto settings=ReadLightAppSettings(business.parent_path().parent_path(),manifest.id);
                if(Get(yyjson_doc_get_root(doc.get()),"cacheRevision")!=settings["cacheRevision"])
                    Fail("configuration_changed");
            }
            CheckStorageQuota(base,manifest.web->storageDirectories,relative,content.size(),offline);
            WriteText(path,content);if(!token.empty()){reserved-=transfers.at(token).expected;transfers.erase(token);}return "true";
        }Fail("unknown_method");
    }
    if(method=="archive.location"){Safe(archive);return Quote(Utf8(archive.wstring()));}
    if(method=="archive.choose"){auto v=yyjson_obj_get(value,"migrate");if(!yyjson_is_bool(v))Fail("invalid_arguments");return Choose(yyjson_get_bool(v));}
    if(method=="archive.list")return ListArticles();
    auto lock=method.starts_with("archive.")?LockArchive(business):Handle{};
    if(method=="archive.save"||method=="archive.saveReusing")return Save(value,method=="archive.saveReusing");
    if(method=="archive.reveal"){auto path=Archive();if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)Fail("open_failed");return "true";}
    if(!method.starts_with("archive."))Fail("unknown_method");auto id=ID(value,"id");auto root=Archive(),folder=root/L"documents"/Wide(id);Safe(folder);
    if(method=="archive.remove"){RemoveTree(folder);return "true";}
    auto current=Pointer(root/L"documents",id).json;auto document=Parse(current);auto item=yyjson_doc_get_root(document.get());auto revision=Get(item,"revision");
    if(method=="archive.versions"){
        std::vector<DatedRow> rows;
        const auto revisions=folder/L"revisions";
        for(const auto& entry:fs::directory_iterator(IoPath(revisions))){
            const auto rev=Utf8(entry.path().filename().wstring());
            if(!ValidID(rev))continue;
            const auto metadataPath=revisions/Wide(rev)/L".zbox-revision.json";
            Safe(metadataPath);
            // Older builds could leave a partially removed automatic draft behind.
            if(rev!=revision&&!fs::exists(IoPath(metadataPath)))continue;
            auto metadata=ReadText(metadataPath,65536);
            auto doc=Parse(metadata);
            auto v=yyjson_doc_get_root(doc.get());
            if(Get(v,"id")!=id||Get(v,"revision")!=rev)Fail("archive_failed");
            auto kind=yyjson_obj_get(v,"kind");
            if(!yyjson_is_str(kind)||Text(kind)!="draft")rows.push_back({yyjson_get_num(yyjson_obj_get(v,"updatedAt")),std::move(metadata)});
        }
        return Array(std::move(rows));
    }
    if(method=="archive.read"){
        const auto currentRevision=revision;
        auto rev=yyjson_obj_get(value,"revision");
        if(rev&&!yyjson_is_null(rev)){revision=Text(rev);if(!ValidID(revision))Fail("invalid_arguments");}
        auto result=Insert(Read(folder/L"revisions"/Wide(revision)/Relative(Get(value,"path"))));
        result.pop_back();
        return result+",\"revision\":"+Quote(revision)+",\"currentRevision\":"+Quote(currentRevision)+"}";
    }
    if(method=="archive.rename"){auto title=Get(value,"title");Title(title);auto metadata="{\"id\":"+Quote(id)+",\"title\":"+Quote(title)+",\"revision\":"+Quote(revision)+",\"updatedAt\":"+std::to_string(yyjson_get_num(yyjson_obj_get(item,"updatedAt")))+",\"kind\":"+Quote(yyjson_is_str(yyjson_obj_get(item,"kind"))?Get(item,"kind"):"version")+"}";WriteText(folder/L"current.json","{\"format\":1,\"document\":"+metadata+"}");return "true";}
    if(method=="archive.checkpoint"){
        if(yyjson_is_str(yyjson_obj_get(item,"kind"))&&Get(item,"kind")=="draft"){
            const auto next=UUID();
            const auto revisions=folder/L"revisions", source=revisions/Wide(revision);
            const auto stage=revisions/(L".staging-"+Wide(next)), destination=revisions/Wide(next);
            TreeSafe(source);
            try{
                fs::copy(IoPath(source,true),IoPath(stage,true),fs::copy_options::recursive);
                auto metadata=Metadata(id,Get(item,"title"),next,false);
                WriteText(stage/L".zbox-revision.json",metadata);
                fs::rename(IoPath(stage),IoPath(destination));
                WriteText(folder/L"current.json","{\"format\":1,\"document\":"+metadata+"}");
            }catch(...){RemoveTree(stage);RemoveTree(destination);throw;}
        }
        return "true";
    }
    Fail("unknown_method");
}
}
