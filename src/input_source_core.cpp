#include "input_source_core.hpp"
#include "switch_core.hpp"
#include "input_source_thread.hpp"
#include <wrl/client.h>
#include <yyjson.h>
#include <set>
#include <sstream>
#include <iomanip>
#include <appmodel.h>
#include <imm.h>
#include <bcrypt.h>

namespace zbox::inputsource {
using Microsoft::WRL::ComPtr;
namespace {
std::string Hex(UINT_PTR value){std::ostringstream s;s<<std::hex<<std::setw(8)<<std::setfill('0')<<static_cast<DWORD>(value);return s.str();}
std::string Guid(REFGUID value){wchar_t text[40]{};StringFromGUID2(value,text,40);return Utf8(text);}
std::string Lower(std::wstring text){if(!text.empty())CharLowerBuffW(text.data(),static_cast<DWORD>(text.size()));return Utf8(text);}
std::wstring LocaleName(LANGID language){wchar_t value[256]{};GetLocaleInfoW(MAKELCID(language,SORT_DEFAULT),LOCALE_SLOCALIZEDDISPLAYNAME,value,256);return value;}
std::string Text(yyjson_val* object,const char* key){auto v=yyjson_obj_get(object,key);if(!yyjson_is_str(v)||yyjson_get_len(v)>4096)throw std::runtime_error("invalid_rules");std::string s(yyjson_get_str(v),yyjson_get_len(v));if(s.find('\0')!=s.npos)throw std::runtime_error("invalid_rules");Wide(s);return s;}
std::string Quoted(const std::string& value){std::string out="\"";for(unsigned char c:value){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32){char b[7];sprintf_s(b,"\\u%04x",c);out+=b;}else out+=c;}return out+'"';}
void Validate(const std::vector<Rule>& rules){std::set<std::string> ids;for(auto& r:rules)if(r.appID.empty()||r.inputSourceID.empty()||!ids.insert(r.appID).second)throw std::runtime_error("invalid_rules");}
std::string ProcessID(DWORD pid,std::string& path){Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process)return {};wchar_t file[32768]{};DWORD n=32768;if(!QueryFullProcessImageNameW(process.get(),0,file,&n))return {};path=Utf8(std::wstring(file,n));UINT32 count=0;if(GetApplicationUserModelId(process.get(),&count,nullptr)==ERROR_INSUFFICIENT_BUFFER){std::wstring app(count,L'\0');if(GetApplicationUserModelId(process.get(),&count,app.data())==ERROR_SUCCESS){app.resize(count-1);return "app:"+Lower(app);}}return "exe:"+Lower(std::wstring(file,n));}
bool ThreadCall(HWND window,thread::Packet& request,DWORD excludedProcess){
    request.window=reinterpret_cast<UINT_PTR>(window);request.tid=GetWindowThreadProcessId(window,&request.pid);request.deadline=GetTickCount64()+300;
    if(!request.tid||(excludedProcess&&request.pid==excludedProcess))return false;
    if(request.tid==GetCurrentThreadId()){thread::Execute(request);return request.result==S_OK;}
    // Never load the helper into another host thread/process. Native business skips its parent.
    if(request.pid==GetCurrentProcessId())return false;
    wchar_t windowClass[128]{};GetClassNameW(GetAncestor(window,GA_ROOT),windowClass,128);
    if(_wcsnicmp(windowClass,L"ZboxHost",_countof(L"ZboxHost")-1)==0 ||
       _wcsnicmp(windowClass,L"ZhidaHost",_countof(L"ZhidaHost")-1)==0)return false;
    Handle process(OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,request.pid));if(!process)return false;
    USHORT targetMachine{},nativeMachine{},ownMachine{},ownNative{};
    if(!IsWow64Process2(process.get(),&targetMachine,&nativeMachine)||!IsWow64Process2(GetCurrentProcess(),&ownMachine,&ownNative)||targetMachine!=ownMachine||nativeMachine!=ownNative)return false;
    struct Module {
        HMODULE value{};std::filesystem::path path;
        Module(){
            // A hooked app may briefly retain its image after unhook. Never pin an installed payload.
            auto directory=std::filesystem::temp_directory_path()/L"zBox-input-source-thread";std::filesystem::create_directories(directory);
            for(const auto& entry:std::filesystem::directory_iterator(directory)){
                const auto name=entry.path().filename().wstring();const auto split=name.find(L'-');
                if(entry.is_regular_file()&&split!=name.npos&&name.ends_with(L".dll")){
                    DWORD pid{};try{pid=std::stoul(name.substr(0,split));}catch(...){continue;}
                    Handle owner(OpenProcess(SYNCHRONIZE,FALSE,pid));if((owner&&WaitForSingleObject(owner.get(),0)==WAIT_OBJECT_0)||(!owner&&GetLastError()==ERROR_INVALID_PARAMETER))DeleteFileW(entry.path().c_str());
                }
            }
            path=directory/(std::to_wstring(GetCurrentProcessId())+L"-"+Wide(appswitch::NewTargetID())+L".dll");
            if(CopyFileW((ExeDirectory()/L"input-source-thread.dll").c_str(),path.c_str(),TRUE))value=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        ~Module(){if(value)FreeLibrary(value);if(!path.empty())DeleteFileW(path.c_str());}
    };
    static Module module;if(!module.value)return false;
    auto callback=reinterpret_cast<HOOKPROC>(GetProcAddress(module.value,"InputSourceThreadHook"));if(!callback)return false;
    if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&request.nonce),sizeof(request.nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return false;
    Handle section(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(thread::Packet),nullptr));if(!section)return false;
    auto mapped=static_cast<thread::Packet*>(MapViewOfFile(section.get(),FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(thread::Packet)));if(!mapped)return false;
    struct View {void* value;~View(){UnmapViewOfFile(value);}}view{mapped};*mapped=request;
    HANDLE remote{};if(!DuplicateHandle(GetCurrentProcess(),section.get(),process.get(),&remote,FILE_MAP_READ|FILE_MAP_WRITE,FALSE,0))return false;
    struct Remote {HANDLE process,handle;~Remote(){HANDLE local{};if(DuplicateHandle(process,handle,GetCurrentProcess(),&local,0,FALSE,DUPLICATE_CLOSE_SOURCE))CloseHandle(local);}}remoteOwner{process.get(),remote};
    auto hook=SetWindowsHookExW(WH_CALLWNDPROC,callback,module.value,request.tid);if(!hook)return false;
    struct Hook {HHOOK value;~Hook(){UnhookWindowsHookEx(value);}}hookOwner{hook};
    DWORD_PTR result{};
    auto sent=SendMessageTimeoutW(window,RegisterWindowMessageW(thread::MessageName),reinterpret_cast<WPARAM>(remote),static_cast<LPARAM>(request.nonce),SMTO_BLOCK|SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,300,&result);
    if(!sent||InterlockedCompareExchange(&mapped->done,1,1)!=1)return false;
    request=*mapped;return request.result==S_OK;
}
}
std::vector<Source> Catalog(){
    std::vector<HKL> layouts(GetKeyboardLayoutList(0,nullptr));if(!layouts.empty())layouts.resize(GetKeyboardLayoutList(static_cast<int>(layouts.size()),layouts.data()));
    std::vector<Source> result;ComPtr<ITfInputProcessorProfiles> profiles;ComPtr<ITfInputProcessorProfileMgr> manager;
    if(SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles)))&&SUCCEEDED(profiles.As(&manager))){
        LANGID* languages=nullptr;ULONG count=0;if(SUCCEEDED(profiles->GetLanguageList(&languages,&count))){for(ULONG i=0;i<count;++i){ComPtr<IEnumTfInputProcessorProfiles> list;if(FAILED(manager->EnumProfiles(languages[i],&list)))continue;TF_INPUTPROCESSORPROFILE p{};ULONG fetched=0;while(list->Next(1,&p,&fetched)==S_OK){if(p.dwProfileType!=TF_PROFILETYPE_INPUTPROCESSOR||p.catid!=GUID_TFCAT_TIP_KEYBOARD||!(p.dwFlags&TF_IPP_FLAG_ENABLED))continue;BSTR label=nullptr;if(FAILED(profiles->GetLanguageProfileDescription(p.clsid,p.langid,p.guidProfile,&label)))continue;Source s;s.id="tip:"+Hex(p.langid)+":"+Guid(p.clsid)+":"+Guid(p.guidProfile);s.name=LocaleName(p.langid)+L" · "+std::wstring(label,SysStringLen(label));SysFreeString(label);s.language=p.langid;s.clsid=p.clsid;s.profile=p.guidProfile;s.tip=true;s.layout=p.hklSubstitute;result.push_back(s);}}CoTaskMemFree(languages);}
    }
    for(auto layout:layouts){LANGID language=LOWORD(reinterpret_cast<UINT_PTR>(layout));auto matching=std::count_if(result.begin(),result.end(),[&](const auto& s){return s.language==language;});if(matching==1){auto& s=*std::find_if(result.begin(),result.end(),[&](const auto& v){return v.language==language;});if(!s.layout){s.layout=layout;continue;}if(s.layout==layout)continue;}
        wchar_t desc[256]{};auto key=L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts\\"+Wide(Hex(reinterpret_cast<UINT_PTR>(layout)));DWORD size=sizeof(desc);RegGetValueW(HKEY_LOCAL_MACHINE,key.c_str(),L"Layout Text",RRF_RT_REG_SZ,nullptr,desc,&size);if(!*desc)ImmGetDescriptionW(layout,desc,256);Source s;s.id="hkl:"+Hex(reinterpret_cast<UINT_PTR>(layout));s.name=LocaleName(language)+(std::wstring(desc).empty()?L"":L" · "+std::wstring(desc));s.layout=layout;s.language=language;result.push_back(s);}
    std::sort(result.begin(),result.end(),[](auto& a,auto& b){return CompareStringEx(LOCALE_NAME_USER_DEFAULT,SORT_DIGITSASNUMBERS,a.name.c_str(),-1,b.name.c_str(),-1,nullptr,nullptr,0)==CSTR_LESS_THAN;});return result;
}
std::string SourceForLayout(HKL layout,const std::vector<Source>& sources){auto found=std::find_if(sources.begin(),sources.end(),[&](const auto& s){return s.layout&&s.layout==layout;});return found==sources.end()||std::count_if(sources.begin(),sources.end(),[&](const auto& s){return s.layout&&s.layout==layout;})!=1?"hkl:"+Hex(reinterpret_cast<UINT_PTR>(layout)):found->id;}
std::string Current(HWND window,const std::vector<Source>& sources,DWORD excludedProcess){
    auto tid=GetWindowThreadProcessId(window,nullptr);if(!tid)return {};auto layout=GetKeyboardLayout(tid);
    if(std::any_of(sources.begin(),sources.end(),[&](const auto& source){return source.tip&&source.language==LOWORD(reinterpret_cast<UINT_PTR>(layout));})){
        thread::Packet query;if(ThreadCall(window,query,excludedProcess)&&query.after.type==TF_PROFILETYPE_INPUTPROCESSOR)return "tip:"+Hex(query.after.language)+":"+Guid(query.after.clsid)+":"+Guid(query.after.profile);
    }
    return "hkl:"+Hex(reinterpret_cast<UINT_PTR>(layout));
}
SwitchOutcome Request(HWND window,const Source& source,DWORD excludedProcess){
    auto tid=GetWindowThreadProcessId(window,nullptr);auto foreground=GetForegroundWindow();if(!tid||!foreground||(window!=foreground&&GetAncestor(window,GA_ROOT)!=foreground))return SwitchOutcome::Failed;
    thread::Packet request;request.select=1;request.wanted={reinterpret_cast<UINT_PTR>(source.layout),static_cast<DWORD>(source.tip?TF_PROFILETYPE_INPUTPROCESSOR:TF_PROFILETYPE_KEYBOARDLAYOUT),source.language,source.clsid,source.profile};
    if(source.tip&&!request.wanted.layout){auto layout=GetKeyboardLayout(tid);if(LOWORD(reinterpret_cast<UINT_PTR>(layout))==source.language)request.wanted.layout=reinterpret_cast<UINT_PTR>(layout);else{std::vector<HKL> loaded(GetKeyboardLayoutList(0,nullptr));if(!loaded.empty())GetKeyboardLayoutList(static_cast<int>(loaded.size()),loaded.data());auto found=std::find_if(loaded.begin(),loaded.end(),[&](HKL value){return LOWORD(reinterpret_cast<UINT_PTR>(value))==source.language;});if(found!=loaded.end())request.wanted.layout=reinterpret_cast<UINT_PTR>(*found);}}
    if(!ThreadCall(window,request,excludedProcess)||!thread::Matches(request.after,request.wanted))return SwitchOutcome::Failed;
    return thread::Matches(request.before,request.wanted)?SwitchOutcome::Unchanged:SwitchOutcome::Changed;
}
Target Foreground(){Target t;t.window=GetForegroundWindow();if(!t.window)return t;t.thread=GetWindowThreadProcessId(t.window,&t.pid);t.id=ProcessID(t.pid,t.path);wchar_t cls[128]{};GetClassNameW(t.window,cls,128);if(_wcsicmp(cls,L"ApplicationFrameWindow")==0){struct Find{DWORD parent;Target* target;};Find f{t.pid,&t};EnumChildWindows(t.window,[](HWND child,LPARAM param)->BOOL{auto& f=*reinterpret_cast<Find*>(param);DWORD pid{};auto thread=GetWindowThreadProcessId(child,&pid);if(pid==f.parent||!IsWindowVisible(child))return TRUE;std::string path;auto id=ProcessID(pid,path);if(id.empty())return TRUE;f.target->window=child;f.target->pid=pid;f.target->thread=thread;f.target->id=id;f.target->path=path;return FALSE;},reinterpret_cast<LPARAM>(&f));}return t;}
std::string AppID(const appswitch::Item& item){appswitch::WindowsPlatform platform;auto target=platform.Resolve(Wide(item.path));if(target.status!=appswitch::ResolveStatus::Ready)throw std::runtime_error("app_unavailable");if(!target.appID.empty())return "app:"+Lower(target.appID);auto path=target.executable;const std::wstring prefix=L"\\\\?\\";if(path.starts_with(prefix+L"UNC\\"))path=L"\\\\"+path.substr(8);else if(path.starts_with(prefix))path.erase(0,4);return "exe:"+Lower(std::filesystem::path(path).lexically_normal().wstring());}
std::vector<Rule> DecodeRules(const std::string& bytes){if(bytes.empty())return {};if(bytes.size()>65536)throw std::runtime_error("invalid_rules");auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)throw std::runtime_error("invalid_rules");std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> owner(doc,yyjson_doc_free);auto root=yyjson_doc_get_root(doc);if(!yyjson_is_obj(root)||yyjson_obj_size(root)!=2)throw std::runtime_error("invalid_rules");auto version=yyjson_obj_get(root,"schemaVersion"),array=yyjson_obj_get(root,"rules");if(!yyjson_is_uint(version)||yyjson_get_uint(version)!=1||!yyjson_is_arr(array)||yyjson_arr_size(array)>256)throw std::runtime_error("invalid_rules");std::vector<Rule> rules;size_t index,max;yyjson_val* v;yyjson_arr_foreach(array,index,max,v){if(!yyjson_is_obj(v)||yyjson_obj_size(v)!=5)throw std::runtime_error("invalid_rules");rules.push_back({Text(v,"appID"),Text(v,"appName"),Text(v,"appPath"),Text(v,"inputSourceID"),Text(v,"inputSourceName")});}Validate(rules);return rules;}
std::string EncodeRules(const std::vector<Rule>& rules){Validate(rules);std::string out="{\"schemaVersion\":1,\"rules\":[";for(auto& r:rules){if(out.back()!='[')out+=',';out+="{\"appID\":"+Quoted(r.appID)+",\"appName\":"+Quoted(r.appName)+",\"appPath\":"+Quoted(r.appPath)+",\"inputSourceID\":"+Quoted(r.inputSourceID)+",\"inputSourceName\":"+Quoted(r.inputSourceName)+"}";}out+="]}";DecodeRules(out);return out;}
std::vector<Rule> LoadRules(const std::filesystem::path& root){return DecodeRules(ReadLightAppDocument(root,ID,"rules.json"));}
void SaveRules(const std::filesystem::path& root,const std::vector<Rule>& rules){SaveLightAppDocument(root,ID,"rules.json",EncodeRules(rules));}
Decision Resolve(const std::string& app,const std::vector<Rule>& rules,const std::string& fallback,const std::vector<Source>& sources){auto r=std::find_if(rules.begin(),rules.end(),[&](auto& r){return r.appID==app;});auto id=r==rules.end()?fallback:r->inputSourceID;if(id.empty())return {DecisionKind::Keep,{}};return {std::any_of(sources.begin(),sources.end(),[&](auto& s){return s.id==id;})?DecisionKind::Select:DecisionKind::Unavailable,id};}
bool Automatic(const std::map<std::string,std::string>& values){auto v=values.find("automaticSwitching");return v==values.end()||v->second=="true";}
bool IsManualChange(const std::string& initial,const std::string& actual,DWORD inputAtEntry,DWORD latestInput){return actual!=initial&&inputAtEntry&&latestInput!=inputAtEntry;}
}
