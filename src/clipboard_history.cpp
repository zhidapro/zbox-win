#include "clipboard_history.hpp"
#include "yyjson.h"
#include <winsqlite/winsqlite3.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <set>

namespace zbox::clipboard {
std::wstring Content(const Record& record,bool full){
    if(record.kind!="files")return Wide(record.text);
    std::wstring out;
    for(const auto& path:record.files){
        if(!out.empty())out+=L"\r\n";
        out+=full?Wide(path):std::filesystem::path(Wide(path)).filename().wstring();
    }
    return out;
}

std::vector<size_t> SearchIndex::Filter(const std::vector<Record>& records,const std::string& category,std::wstring query){
    // Keep the old total budget, but allow longer snippets to share it. A new
    // keystroke needn't decode and fold each article in a large history again.
    constexpr size_t maxEntries=5000,maxUnits=maxEntries*1024;
    auto fold=[](std::wstring& value){for(auto& c:value)c=static_cast<wchar_t>(towlower(c));};
    fold(query);
    std::vector<size_t> result;
    result.reserve(records.size());
    for(size_t i=0;i<records.size();++i){
        const auto& record=records[i];
        if(category!="all"&&category!=record.kind)continue;
        if(query.empty()){result.push_back(i);continue;}
        auto found=entries_.find(record.id);
        if(found!=entries_.end()){
            if(found->second.digest==record.digest){
                if(found->second.text.find(query)!=std::wstring::npos)result.push_back(i);
                continue;
            }
            cachedUnits_-=found->second.text.capacity();
            entries_.erase(found);
        }
        auto value=Content(record);
        fold(value);
        if(value.find(query)!=std::wstring::npos)result.push_back(i);
        if(value.capacity()<=16*1024&&entries_.size()<maxEntries&&cachedUnits_+value.capacity()<=maxUnits){
            cachedUnits_+=value.capacity();
            entries_.emplace(record.id,Entry{record.digest,std::move(value)});
        }
    }
    return result;
}

std::wstring WrappedPath(const std::string& path,HWND window,int size,int width){
    auto value=Wide(path);std::wstring wrapped,line;auto dc=GetDC(window);auto font=Font(size,false,GetDpiForWindow(window));auto old=SelectObject(dc,font);
    for(size_t i=0;i<value.size();){size_t count=value[i]>=0xd800&&value[i]<=0xdbff&&i+1<value.size()?2:1;auto part=value.substr(i,count);auto next=line+part;SIZE extent{};GetTextExtentPoint32W(dc,next.c_str(),static_cast<int>(next.size()),&extent);if(!line.empty()&&extent.cx>Scale(window,width)){wrapped+=line+L"\n";line.clear();}line+=part;i+=count;}
    SelectObject(dc,old);DeleteObject(font);ReleaseDC(window,dc);return wrapped+line;
}
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
namespace {
constexpr size_t MaxHistory=128*1024*1024,MaxText=4*1024*1024,MaxIndex=MaxHistory+3*5000;
[[noreturn]] void Invalid(){throw std::runtime_error("clipboard_history_invalid");}
bool ImageName(const std::string& s){return s.size()==42&&s.ends_with(".png")&&s.front()=='{'&&s[37]=='}'&&s.substr(1,36).find_first_not_of("0123456789ABCDEFabcdef-")==std::string::npos;}
Handle Open(const fs::path& p,bool directory,bool replace=false){Handle h(CreateFileW(p.c_str(),directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ|(replace?FILE_SHARE_DELETE:0),nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));Check(bool(h),"clipboard_open_file");BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(h.get(),&info),"clipboard_file_info");if(bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||(!directory&&info.nNumberOfLinks!=1))Invalid();return h;}
std::string Read(const fs::path& p){auto h=Open(p,false);LARGE_INTEGER size{};Check(GetFileSizeEx(h.get(),&size),"clipboard_size");if(size.QuadPart<0||size.QuadPart>MaxHistory)Invalid();std::string bytes(static_cast<size_t>(size.QuadPart),'\0');DWORD n{};Check(ReadFile(h.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)&&n==bytes.size(),"clipboard_read");return bytes;}
void SQL(sqlite3* db,const char* sql){Check(sqlite3_exec(db,sql,nullptr,nullptr,nullptr)==SQLITE_OK,"clipboard_index_write");}
struct Statement {
    sqlite3_stmt* value{};
    Statement(sqlite3* db,const char* sql){Check(sqlite3_prepare_v2(db,sql,-1,&value,nullptr)==SQLITE_OK,"clipboard_index_query");}
    ~Statement(){sqlite3_finalize(value);}
    void Text(int index,const std::string& text){Check(sqlite3_bind_text(value,index,text.data(),static_cast<int>(text.size()),SQLITE_TRANSIENT)==SQLITE_OK,"clipboard_index_bind");}
    void Run(){
        Check(sqlite3_step(value)==SQLITE_DONE,"clipboard_index_write");
        sqlite3_reset(value);sqlite3_clear_bindings(value);
    }
};
struct Transaction {
    sqlite3* db;
    bool committed=false;
    explicit Transaction(sqlite3* db):db(db){SQL(db,"BEGIN IMMEDIATE");}
    ~Transaction(){if(!committed)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);}
    void Commit(){SQL(db,"COMMIT");committed=true;}
};
std::string Hash(const void* data,size_t size){BYTE digest[32]{};if(size>ULONG_MAX||BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<void*>(data)),static_cast<ULONG>(size),digest,32)<0)throw std::runtime_error("clipboard_hash");const char* hex="0123456789abcdef";std::string out;for(auto c:digest){out+=hex[c>>4];out+=hex[c&15];}return out;}
std::string String(yyjson_val* v){if(!yyjson_is_str(v))Invalid();return {yyjson_get_str(v),yyjson_get_len(v)};}
std::wstring Fold(std::wstring value){for(auto& c:value)c=static_cast<wchar_t>(towlower(c));return value;}
struct ClipboardLock {explicit ClipboardLock(HWND w){Check(OpenClipboard(w),"clipboard_busy");}~ClipboardLock(){CloseClipboard();}};
struct GlobalLockView {HGLOBAL h;void* data;explicit GlobalLockView(HGLOBAL value):h(value),data(GlobalLock(value)){Check(data!=nullptr,"clipboard_data");}~GlobalLockView(){GlobalUnlock(h);}};
Image Bitmap(){
    // Prefer DIBV5 to retain alpha; the synthesized CF_BITMAP path loses it.
    auto h=GetClipboardData(CF_DIBV5);if(!h)h=GetClipboardData(CF_DIB);
    if(h){auto size=GlobalSize(h);GlobalLockView memory(h);if(size>=sizeof(BITMAPINFOHEADER)){auto header=static_cast<BITMAPINFOHEADER*>(memory.data);if(header->biSize>=40&&header->biSize<=size&&header->biWidth>0&&header->biHeight!=LONG_MIN&&header->biHeight&&header->biBitCount==32&&(header->biCompression==BI_RGB||header->biCompression==BI_BITFIELDS)){
        size_t offset=header->biSize+(header->biSize==40&&header->biCompression==BI_BITFIELDS?12:0);Image image(static_cast<UINT>(header->biWidth),static_cast<UINT>(std::abs(header->biHeight)));if(offset>size||image.pixels.size()>size-offset)Invalid();bool alpha=header->biSize>=sizeof(BITMAPV5HEADER)&&static_cast<BITMAPV5HEADER*>(memory.data)->bV5AlphaMask==0xff000000;
        if(header->biCompression==BI_BITFIELDS){auto masks=reinterpret_cast<DWORD*>(static_cast<BYTE*>(memory.data)+40);if(offset<52||masks[0]!=0xff0000||masks[1]!=0xff00||masks[2]!=0xff)Invalid();}
        for(UINT y=0;y<image.height;++y)memcpy(image.pixels.data()+static_cast<size_t>(y)*image.width*4,static_cast<BYTE*>(memory.data)+offset+static_cast<size_t>(header->biHeight<0?y:image.height-1-y)*image.width*4,image.width*4);
        if(!alpha)for(size_t i=3;i<image.pixels.size();i+=4)image.pixels[i]=255;return image;
    }}}
    auto bitmap=static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));if(!bitmap)throw std::runtime_error("clipboard_image_unavailable");BITMAP object{};Check(GetObjectW(bitmap,sizeof(object),&object),"clipboard_bitmap");Image image(object.bmWidth,std::abs(object.bmHeight));BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),object.bmWidth,-static_cast<LONG>(image.height),1,32,BI_RGB};auto dc=GetDC(nullptr);int n=GetDIBits(dc,bitmap,0,image.height,image.pixels.data(),&info,DIB_RGB_COLORS);ReleaseDC(nullptr,dc);Check(n>0&&static_cast<UINT>(n)==image.height,"clipboard_pixels");for(size_t i=3;i<image.pixels.size();i+=4)image.pixels[i]=255;return image;
}
void Put(HWND owner,UINT format,const void* bytes,size_t size){HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,size);Check(h!=nullptr,"clipboard_allocate");try{{GlobalLockView view(h);memcpy(view.data,bytes,size);}ClipboardLock lock(owner);Check(EmptyClipboard(),"clipboard_clear");Check(SetClipboardData(format,h)!=nullptr,"clipboard_write_failed_after_clear");h=nullptr;}catch(...){if(h)GlobalFree(h);throw;}}
}
uint64_t Now(){return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());}
std::string NewID(){GUID guid{};Check(SUCCEEDED(CoCreateGuid(&guid)),"clipboard_id");wchar_t value[40]{};StringFromGUID2(guid,value,40);return Utf8(value);}
std::string Quote(const std::string& value){std::string out="\"";const char* hex="0123456789abcdef";for(unsigned char c:value){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=c;}return out+'"';}
std::string Encode(const std::vector<Record>& records){std::string out="[";for(const auto& r:records){if(out.size()>1)out+=',';out+="{\"id\":"+Quote(r.id)+",\"kind\":"+Quote(r.kind)+",\"text\":"+Quote(r.text)+",\"image\":"+Quote(r.image)+",\"digest\":"+Quote(r.digest)+",\"source\":"+Quote(r.source)+",\"date\":"+std::to_string(r.date)+",\"files\":[";bool first=true;for(const auto& f:r.files){if(!first)out+=',';first=false;out+=Quote(f);}out+="]}";if(out.size()>MaxHistory)throw std::runtime_error("clipboard_history_limit");}return out+"]\n";}
std::vector<Record> Decode(const std::string& bytes){if(bytes.size()>MaxHistory)Invalid();auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)Invalid();std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> free(doc,yyjson_doc_free);auto array=yyjson_doc_get_root(doc);if(!yyjson_is_arr(array)||yyjson_arr_size(array)>5000)Invalid();std::vector<Record> result;std::set<std::string> ids;size_t i,n;yyjson_val* v;yyjson_arr_foreach(array,i,n,v){if(!yyjson_is_obj(v)||yyjson_obj_size(v)!=8)Invalid();Record r;r.id=String(yyjson_obj_get(v,"id"));r.kind=String(yyjson_obj_get(v,"kind"));r.text=String(yyjson_obj_get(v,"text"));r.image=String(yyjson_obj_get(v,"image"));r.digest=String(yyjson_obj_get(v,"digest"));r.source=String(yyjson_obj_get(v,"source"));auto date=yyjson_obj_get(v,"date"),files=yyjson_obj_get(v,"files");if(!yyjson_is_uint(date)||!yyjson_is_arr(files)||yyjson_arr_size(files)>4096||r.id.empty()||!ids.insert(r.id).second||r.text.size()>MaxText||r.digest.size()!=64||(r.kind!="text"&&r.kind!="image"&&r.kind!="files")||(r.kind=="image"?!ImageName(r.image):!r.image.empty()))Invalid();r.date=yyjson_get_uint(date);size_t j,m;yyjson_val* f;yyjson_arr_foreach(files,j,m,f){auto path=String(f);if(!fs::path(Wide(path)).is_absolute())Invalid();r.files.push_back(path);}result.push_back(std::move(r));}return result;}
std::string Source(HWND window){DWORD pid{};GetWindowThreadProcessId(window,&pid);Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process)return {};wchar_t path[32768]{};DWORD count=32768;if(!QueryFullProcessImageNameW(process.get(),0,path,&count))return {};return Utf8(Fold(std::wstring(path,count)));}
std::wstring SourceName(const std::string& source){return source.empty()?L"Unknown":fs::path(Wide(source)).stem().wstring();}
std::vector<std::string> Excluded(const std::map<std::string,std::string>& settings){std::vector<std::string> out;auto it=settings.find("excluded");if(it==settings.end())return out;size_t begin=0;for(size_t end=0;end<=it->second.size();++end)if(end==it->second.size()||it->second[end]=='\n'){auto part=it->second.substr(begin,end-begin);if(!part.empty())out.push_back(part);begin=end+1;}return out;}
bool Blocked(const std::string& source,const std::vector<std::string>& excluded){if(source.empty())return !excluded.empty();auto key=Fold(Wide(source));return std::any_of(excluded.begin(),excluded.end(),[&](const auto& s){return Fold(Wide(s))==key;});}
int Option(const std::map<std::string,std::string>& s,const char* key,int fallback,const std::vector<int>& choices){auto it=s.find(key);if(it!=s.end())for(int value:choices)if(it->second==std::to_string(value))return value;return fallback;}
std::vector<Record> Retain(const std::vector<Record>& records,Limits limits,uint64_t now,const std::map<std::string,uint64_t>& sizes){std::vector<Record> out;uint64_t used=0,age=uint64_t(limits.days)*86400000;bool full=false;for(const auto& r:records){if((now>age&&r.date<now-age)||out.size()>=static_cast<size_t>(limits.count))continue;if(!r.image.empty()){auto it=sizes.find(r.image);if(it==sizes.end()||!it->second||full)continue;if(it->second>uint64_t(limits.imageMB)*1024*1024-used){full=true;continue;}used+=it->second;}out.push_back(r);}return out;}
History::History(const fs::path& root):root_(root),folder_(root/L"business"/L"official.clipboard"),images_(folder_/L"images"){
    // Pin every ancestor and owned directory to prevent redirection while collecting.
    if(!root.is_absolute()||root!=root.lexically_normal())Invalid();auto current=root.root_path();directories_.push_back(Open(current,true));for(const auto& part:root.relative_path()){current/=part;directories_.push_back(Open(current,true));}
    for(const auto& path:{root/L"business",folder_,images_}){fs::create_directory(path);directories_.push_back(Open(path,true));}
    const auto legacy=folder_/L"history.json",index=folder_/L"history.sqlite";
    for(const auto& path:{index,folder_/L"history.sqlite-journal"}){
        if(fs::exists(path)){auto checked=Open(path,false);}
    }
    auto db=std::unique_ptr<sqlite3,decltype(&sqlite3_close)>(nullptr,sqlite3_close);
    sqlite3* opened{};
    auto rc=sqlite3_open_v2(Utf8(index.wstring()).c_str(),&opened,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr);
    db.reset(opened);Check(rc==SQLITE_OK,"clipboard_index_open");
    db_=db.get();
    sqlite3_busy_timeout(db_,250);
    SQL(db_,"PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL;");
    int version=0;
    {
        Statement schema(db_,"PRAGMA user_version");
        Check(sqlite3_step(schema.value)==SQLITE_ROW,"clipboard_index_read");
        version=sqlite3_column_int(schema.value,0);
    }
    if(version==0){
        auto initial=fs::exists(legacy)?Decode(Read(legacy)):std::vector<Record>{};
        Transaction transaction(db_);
        SQL(db_,"CREATE TABLE history(id TEXT PRIMARY KEY,rank INTEGER UNIQUE NOT NULL,data TEXT NOT NULL);");
        Statement insert(db_,"INSERT INTO history(id,rank,data) VALUES(?1,?2,?3)");
        for(size_t i=0;i<initial.size();++i){
            const auto rank=static_cast<int64_t>(initial.size()-i);
            insert.Text(1,initial[i].id);
            sqlite3_bind_int64(insert.value,2,rank);
            auto serialized=Encode({initial[i]});
            insert.Text(3,serialized);insert.Run();ranks_[initial[i].id]={rank,serialized.size()};
        }
        SQL(db_,"PRAGMA user_version=1");
        transaction.Commit();
        records_=std::make_shared<const std::vector<Record>>(std::move(initial));
    }else if(version==1){
        Statement query(db_,"SELECT id,rank,data FROM history ORDER BY rank DESC");
        std::vector<Record> loaded;
        size_t bytes=0;
        int row;
        while((row=sqlite3_step(query.value))==SQLITE_ROW){
            auto id=reinterpret_cast<const char*>(sqlite3_column_text(query.value,0));
            auto rank=sqlite3_column_int64(query.value,1);
            auto data=reinterpret_cast<const char*>(sqlite3_column_text(query.value,2));
            auto length=sqlite3_column_bytes(query.value,2);
            Check(id&&data&&rank>0&&length>0&&loaded.size()<5000&&size_t(length)<=MaxIndex-bytes,"clipboard_history_invalid");
            bytes+=static_cast<size_t>(length);
            auto item=Decode(std::string(data,length));
            Check(item.size()==1&&item.front().id==id&&ranks_.emplace(id,IndexEntry{rank,static_cast<size_t>(length)}).second,"clipboard_history_invalid");
            loaded.push_back(std::move(item.front()));
        }
        Check(row==SQLITE_DONE,"clipboard_index_read");
        records_=std::make_shared<const std::vector<Record>>(std::move(loaded));
    }else Invalid();
    // The old file is removed only after the index transaction has committed.
    if(fs::exists(legacy)){
        auto verified=Open(legacy,false,true);
        Check(DeleteFileW(legacy.c_str()),"clipboard_legacy_cleanup");
    }
    Reload();db.release();
}
History::~History(){if(db_)sqlite3_close(db_);}
fs::path History::ImagePath(const std::string& name)const{if(!ImageName(name))Invalid();auto path=images_/Wide(name);if(fs::exists(path)){auto check=Open(path,false);}return path;}
void History::Reload(){settings=ReadLightAppSettings(root_,ID);Prune();}
void History::Commit(std::vector<Record> next){
    if(next==*records_)return;
    auto published=std::make_shared<const std::vector<Record>>(std::move(next));
    std::map<std::string_view,const Record*> prior;
    for(const auto& record:*records_)prior.emplace(record.id,&record);
    std::map<std::string,IndexEntry> positions;
    int64_t latest=0,last=0;
    for(const auto& [id,entry]:ranks_){(void)id;latest=std::max(latest,entry.rank);}
    Transaction transaction(db_);
    Statement upsert(db_,"INSERT INTO history(id,rank,data) VALUES(?1,?2,?3) ON CONFLICT(id) DO UPDATE SET rank=excluded.rank,data=excluded.data");
    size_t bytes=0;
    for(auto it=published->rbegin();it!=published->rend();++it){
        const auto& record=*it;
        const auto old=ranks_.find(record.id);
        int64_t rank=old==ranks_.end()?0:old->second.rank;
        if(rank<=last){Check(latest<INT64_MAX,"clipboard_index_limit");rank=++latest;}
        last=rank;
        const auto previous=prior.find(record.id);
        if(old!=ranks_.end()&&rank==old->second.rank&&previous!=prior.end()&&record==*previous->second){
            positions.emplace(record.id,old->second);
            bytes+=old->second.bytes;
        }else{
            auto serialized=Encode({record});
            positions.emplace(record.id,IndexEntry{rank,serialized.size()});
            bytes+=serialized.size();
            upsert.Text(1,record.id);sqlite3_bind_int64(upsert.value,2,rank);upsert.Text(3,serialized);upsert.Run();
        }
        Check(bytes<=MaxIndex,"clipboard_history_limit");
    }
    Statement remove(db_,"DELETE FROM history WHERE id=?1");
    for(const auto& [id,entry]:ranks_)if(!positions.contains(id)){(void)entry;remove.Text(1,id);remove.Run();}
    transaction.Commit();
    auto before=std::exchange(records_,std::move(published));
    ranks_=std::move(positions);
    std::set<std::string_view> images;
    for(const auto& record:*records_)if(!record.image.empty())images.insert(record.image);
    for(const auto& record:*before)if(!record.image.empty()&&!images.contains(record.image)){
        imageSizes_.erase(record.image);
        try{auto path=ImagePath(record.image);if(fs::exists(path))DeleteFileW(path.c_str());}catch(...){}
    }
}
void History::CleanImages(){std::set<std::string> keep;for(const auto& r:*records_)if(!r.image.empty())keep.insert(r.image);for(const auto& entry:fs::directory_iterator(images_)){auto name=Utf8(entry.path().filename().wstring());if(ImageName(name)&&!keep.contains(name)){auto check=Open(entry.path(),false,true);check.reset();Check(DeleteFileW(entry.path().c_str()),"clipboard_cache_cleanup");}}}
void History::Prune(){
    std::map<std::string,uint64_t> sizes;
    for(const auto& record:*records_)if(!record.image.empty()){
        auto path=ImagePath(record.image);
        if(fs::exists(path))sizes.emplace(record.image,fs::file_size(path));
    }
    imageSizes_=std::move(sizes);
    CommitRetained(*records_);CleanImages();
}
void History::CommitRetained(std::vector<Record> next){Limits limits{Option(settings,"days",30,{1,7,30,90,365}),Option(settings,"count",1000,{100,500,1000,5000}),Option(settings,"imageMB",512,{64,128,512,1024})};Commit(Retain(next,limits,Now(),imageSizes_));}
std::optional<Captured> ReadClipboard(HWND owner,const std::string& source,const std::vector<std::string>& excluded,DWORD& sequence){
    auto seq=GetClipboardSequenceNumber();
    if(seq==sequence)return {};
    if(Blocked(source,excluded)){sequence=seq;return {};}
    Captured sample;
    auto& r=sample.record;r.id=NewID();r.date=Now();r.source=source;
    ClipboardLock lock(owner);
    seq=GetClipboardSequenceNumber();
    if(seq==sequence)return {};
    if(auto drop=static_cast<HDROP>(GetClipboardData(CF_HDROP))){
        const auto count=DragQueryFileW(drop,0xffffffff,nullptr,0);
        if(count>4096)throw std::runtime_error("clipboard_file_limit");
        size_t total=0;
        for(UINT i=0;i<count;++i){
            const auto length=DragQueryFileW(drop,i,nullptr,0);
            total+=length;
            if(total>MaxText)throw std::runtime_error("clipboard_file_limit");
            std::wstring path(length+1,L'\0');
            DragQueryFileW(drop,i,path.data(),length+1);path.resize(length);r.files.push_back(Utf8(path));
        }
        if(!r.files.empty())r.kind="files";
    }else if(IsClipboardFormatAvailable(CF_DIBV5)||IsClipboardFormatAvailable(CF_DIB)||IsClipboardFormatAvailable(CF_BITMAP)){
        sample.image=Bitmap();r.kind="image";r.image=r.id+".png";
        r.text=std::to_string(sample.image.width)+" × "+std::to_string(sample.image.height);
    }else if(auto h=GetClipboardData(CF_UNICODETEXT)){
        const auto size=GlobalSize(h);if(size>MaxText*2)throw std::runtime_error("clipboard_text_limit");
        GlobalLockView view(h);
        auto chars=static_cast<wchar_t*>(view.data);size_t length=0;
        while(length<size/2&&chars[length])++length;
        if(length==size/2)Invalid();
        if(length){r.text=Utf8(std::wstring(chars,length));r.kind="text";}
        if(r.text.size()>MaxText)throw std::runtime_error("clipboard_text_limit");
    }
    if(GetClipboardSequenceNumber()!=seq)throw std::runtime_error("clipboard_busy");
    sequence=seq;
    if(r.kind.empty())return {};
    return sample;
}
void History::CommitFront(Record record,bool repeated){
    const auto& old=*records_;
    const size_t limit=Option(settings,"count",1000,{100,500,1000,5000});
    const uint64_t maxImage=uint64_t(Option(settings,"imageMB",512,{64,128,512,1024}))*1024*1024;
    const auto now=Now(),age=uint64_t(Option(settings,"days",30,{1,7,30,90,365}))*86400000;
    uint64_t imageBytes=0;
    auto keep=[&](const Record& item){
        if(now>age&&item.date<now-age)return false;
        if(item.image.empty())return true;
        auto size=imageSizes_.find(item.image);
        if(size==imageSizes_.end()||!size->second||size->second>maxImage-imageBytes)return false;
        imageBytes+=size->second;
        return true;
    };
    const size_t first=repeated?1:0,end=std::min(old.size(),first+limit-1);
    auto next=std::make_shared<std::vector<Record>>();
    next->reserve(end-first+1);
    next->push_back(std::move(record));
    auto& front=next->front();
    if(!keep(front)||!std::all_of(old.begin()+first,old.begin()+end,keep)||
       (end<old.size()&&(end+1!=old.size()||!old.back().image.empty()))){
        next->insert(next->end(),old.begin()+first,old.end());
        CommitRetained(std::move(*next));
        return;
    }
    if(repeated&&end==old.size()&&front==old.front())return;
    next->insert(next->end(),old.begin()+first,old.begin()+end);
    const auto serialized=Encode({front});
    auto rank=old.empty()?0:ranks_.at(old.front().id).rank;
    if(!repeated){Check(rank<INT64_MAX,"clipboard_index_limit");++rank;}
    size_t bytes=serialized.size();
    for(const auto& [id,entry]:ranks_)if(id!=front.id&&(end==old.size()||id!=old.back().id))bytes+=entry.bytes;
    Check(bytes<=MaxIndex,"clipboard_history_limit");
    // Allocate all new index storage before committing. Existing published snapshots stay immutable.
    std::map<std::string,IndexEntry> change{{front.id,{rank,serialized.size()}}};
    Transaction transaction(db_);
    Statement write(db_,"INSERT INTO history(id,rank,data) VALUES(?1,?2,?3) ON CONFLICT(id) DO UPDATE SET rank=excluded.rank,data=excluded.data");
    write.Text(1,front.id);sqlite3_bind_int64(write.value,2,rank);write.Text(3,serialized);write.Run();
    if(end<old.size()){
        Statement remove(db_,"DELETE FROM history WHERE id=?1");
        remove.Text(1,old.back().id);remove.Run();
    }
    transaction.Commit();
    if(end<old.size())ranks_.erase(old.back().id);
    if(repeated)ranks_.at(front.id)=change.begin()->second;
    else ranks_.merge(change);
    records_=std::move(next);
}
void History::Insert(const Captured& sample){
    auto record=sample.record;
    if(record.kind=="files"){
        std::string paths;for(const auto& path:record.files)paths+=Quote(path);
        record.digest=Hash(paths.data(),paths.size());
    }else if(sample.image.width){
        auto imageHash=record.text+Hash(sample.image.pixels.data(),sample.image.pixels.size());
        record.digest=Hash(imageHash.data(),imageHash.size());
    }else record.digest=Hash(record.text.data(),record.text.size());
    const auto& old=*records_;
    if(!old.empty()&&old.front().kind==record.kind&&old.front().digest==record.digest){
        auto latest=old.front();
        latest.date=record.date;latest.source=std::move(record.source);
        CommitFront(std::move(latest),true);
    }else{
        Check(!ranks_.contains(record.id),"clipboard_history_invalid");
        auto file=sample.image.width?ImagePath(record.image):fs::path{};
        try{
            if(!file.empty()){SavePng(sample.image,file);imageSizes_[record.image]=fs::file_size(file);}
            CommitFront(record,false);
            if(!file.empty()&&!ranks_.contains(record.id)){imageSizes_.erase(record.image);DeleteFileW(file.c_str());}
        }catch(...){if(!file.empty()){imageSizes_.erase(record.image);DeleteFileW(file.c_str());}throw;}
    }
}
void History::Copy(HWND owner,const Record& r){if(r.kind=="image"){auto image=LoadImageFile(ImagePath(r.image));if(!CopyImage(owner,image))throw std::runtime_error("clipboard_write");}else if(r.kind=="text"){auto text=Wide(r.text);Put(owner,CF_UNICODETEXT,text.c_str(),(text.size()+1)*2);}else{std::wstring paths;for(const auto& p:r.files){if(GetFileAttributesW(Wide(p).c_str())==INVALID_FILE_ATTRIBUTES)throw std::runtime_error("clipboard_missing_file");paths+=Wide(p);paths+=L'\0';}paths+=L'\0';std::vector<BYTE> bytes(sizeof(DROPFILES)+paths.size()*2);auto drop=reinterpret_cast<DROPFILES*>(bytes.data());drop->pFiles=sizeof(DROPFILES);drop->fWide=TRUE;memcpy(bytes.data()+sizeof(DROPFILES),paths.data(),paths.size()*2);Put(owner,CF_HDROP,bytes.data(),bytes.size());}}
void History::Used(const std::string& id){auto next=*records_;auto it=std::find_if(next.begin(),next.end(),[&](const auto&r){return r.id==id;});if(it==next.end())return;auto r=*it;r.date=Now();next.erase(it);next.insert(next.begin(),r);Commit(std::move(next));}
void History::Remove(const std::string& id){auto next=*records_;std::erase_if(next,[&](const auto&r){return r.id==id;});Commit(std::move(next));}
void History::Clear(){Commit({});CleanImages();}
void History::Relink(const std::string& id,const std::vector<std::string>& files){auto next=*records_;for(auto& r:next)if(r.id==id){r.files=files;std::string bytes;for(const auto& f:files)bytes+=Quote(f);r.digest=Hash(bytes.data(),bytes.size());}Commit(std::move(next));}
Image Thumbnail(const fs::path& path,UINT maximum){ComPtr<IWICImagingFactory> factory;Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))),"thumbnail_factory");ComPtr<IWICBitmapDecoder> decoder;Check(SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)),"thumbnail_decode");ComPtr<IWICBitmapFrameDecode> frame;Check(SUCCEEDED(decoder->GetFrame(0,&frame)),"thumbnail_frame");UINT width{},height{};Check(SUCCEEDED(frame->GetSize(&width,&height))&&width&&height,"thumbnail_size");double scale=std::min(1.0,double(maximum)/std::max(width,height));Image result(std::max(1u,UINT(width*scale)),std::max(1u,UINT(height*scale)));ComPtr<IWICBitmapScaler> scaler;Check(SUCCEEDED(factory->CreateBitmapScaler(&scaler))&&SUCCEEDED(scaler->Initialize(frame.Get(),result.width,result.height,WICBitmapInterpolationModeFant)),"thumbnail_scale");ComPtr<IWICFormatConverter> convert;Check(SUCCEEDED(factory->CreateFormatConverter(&convert))&&SUCCEEDED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))&&SUCCEEDED(convert->CopyPixels(nullptr,result.width*4,static_cast<UINT>(result.pixels.size()),result.pixels.data())),"thumbnail_convert");return result;}
}
