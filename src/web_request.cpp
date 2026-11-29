#include <winsock2.h>
#include <ws2tcpip.h>
#include "web_request.hpp"
#include <winhttp.h>
#include <atomic>
#include <chrono>
#include <memory>

namespace zbox::webrequest {
namespace {
[[noreturn]] void Fail(const char* code){throw std::runtime_error(code);}
void Need(bool value,const char* code="network_error"){if(!value)Fail(code);}
struct Completion {Handle event{CreateEventW(nullptr,TRUE,FALSE,nullptr)},closed{CreateEventW(nullptr,TRUE,FALSE,nullptr)};std::atomic<DWORD> status{0},count{0},error{0};};
void CALLBACK Completed(HINTERNET,DWORD_PTR context,DWORD status,void* data,DWORD length){if(!context)return;auto& s=*reinterpret_cast<Completion*>(context);if(status==WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING){SetEvent(s.closed.get());return;}if(status==WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE||status==WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE||status==WINHTTP_CALLBACK_STATUS_READ_COMPLETE||status==WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE||status==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR){s.status=status;s.count=length;if(status==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR&&data)s.error=static_cast<WINHTTP_ASYNC_RESULT*>(data)->dwError;SetEvent(s.event.get());}}
struct Internet {HINTERNET value{};Completion* completion=nullptr;~Internet(){if(value){WinHttpCloseHandle(value);if(completion)WaitForSingleObject(completion->closed.get(),INFINITE);}}operator HINTERNET()const{return value;}};
bool Public(const SOCKADDR* a){if(a->sa_family==AF_INET){auto b=reinterpret_cast<const unsigned char*>(&reinterpret_cast<const SOCKADDR_IN*>(a)->sin_addr);return !(b[0]==0||b[0]==10||b[0]==127||b[0]>=224||(b[0]==100&&b[1]>=64&&b[1]<=127)||(b[0]==169&&b[1]==254)||(b[0]==172&&b[1]>=16&&b[1]<=31)||(b[0]==192&&(b[1]==168||b[1]==0||(b[1]==88&&b[2]==99)))||(b[0]==198&&(b[1]==18||b[1]==19||(b[1]==51&&b[2]==100)))||(b[0]==203&&b[1]==0&&b[2]==113));}if(a->sa_family==AF_INET6){auto b=reinterpret_cast<const SOCKADDR_IN6*>(a)->sin6_addr.s6_addr;return (b[0]&0xe0)==0x20&&!(b[0]==0x20&&b[1]==1&&((b[2]==0xd&&b[3]==0xb8)||(b[2]==0&&b[3]==0)));}return false;}
bool Loopback(const SOCKADDR* a){if(a->sa_family==AF_INET)return reinterpret_cast<const SOCKADDR_IN*>(a)->sin_addr.S_un.S_addr==htonl(0x7f000001);if(a->sa_family==AF_INET6)return IN6_IS_ADDR_LOOPBACK(&reinterpret_cast<const SOCKADDR_IN6*>(a)->sin6_addr);return false;}
bool SyntheticModelAddress(const SOCKADDR* address){
    if(address->sa_family!=AF_INET)return false;
    auto bytes=reinterpret_cast<const unsigned char*>(&reinterpret_cast<const SOCKADDR_IN*>(address)->sin_addr);
    return bytes[0]==198&&(bytes[1]==18||bytes[1]==19);
}
bool PresetModelHost(std::wstring_view host){
    for(const auto& preset:models::Presets){
        std::string_view url=preset.url;
        if(!url.starts_with("https://"))continue;
        url.remove_prefix(8);
        auto name=Wide(std::string(url.substr(0,url.find('/'))));
        if(CompareStringOrdinal(host.data(),static_cast<int>(host.size()),name.c_str(),-1,TRUE)==CSTR_EQUAL)return true;
    }
    return false;
}
std::wstring LocalModelProxy(const std::wstring& url,std::stop_token stop,std::chrono::steady_clock::time_point deadline){
    Completion completion;
    if(!completion.event||!completion.closed)return {};
    Internet session{WinHttpOpen(L"zBox/1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
    if(!session.value||WinHttpSetStatusCallback(session,Completed,WINHTTP_CALLBACK_FLAG_REQUEST_ERROR|WINHTTP_CALLBACK_FLAG_GETPROXYFORURL_COMPLETE|WINHTTP_CALLBACK_FLAG_HANDLES,0)==WINHTTP_INVALID_STATUS_CALLBACK)return {};
    Internet resolver;
    if(WinHttpCreateProxyResolver(session,&resolver.value)!=ERROR_SUCCESS)return {};
    DWORD_PTR context=reinterpret_cast<DWORD_PTR>(&completion);
    if(!WinHttpSetOption(resolver,WINHTTP_OPTION_CONTEXT_VALUE,&context,sizeof(context)))return {};
    resolver.completion=&completion;
    WINHTTP_AUTOPROXY_OPTIONS options{};
    options.dwFlags=WINHTTP_AUTOPROXY_ALLOW_STATIC|WINHTTP_AUTOPROXY_NO_DIRECTACCESS;
    if(WinHttpGetProxyForUrlEx(resolver,url.c_str(),&options,context)!=ERROR_IO_PENDING)return {};
    for(;;){
        Need(!stop.stop_requested(),"cancelled");
        Need(std::chrono::steady_clock::now()<deadline,"timeout");
        auto ready=WaitForSingleObject(completion.event.get(),50);
        if(ready==WAIT_TIMEOUT)continue;
        if(ready!=WAIT_OBJECT_0||completion.status!=WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE)return {};
        break;
    }
    WINHTTP_PROXY_RESULT result{};
    if(WinHttpGetProxyResult(resolver,&result)!=ERROR_SUCCESS)return {};
    struct FreeResult {WINHTTP_PROXY_RESULT& value;~FreeResult(){WinHttpFreeProxyResult(&value);}} freeResult{result};
    if(!result.cEntries)return {};
    const auto& first=result.pEntries[0];
    if(!first.fProxy||first.fBypass||first.ProxyScheme!=INTERNET_SCHEME_HTTP||!first.pwszProxy||!first.ProxyPort)return {};
    std::wstring_view host=first.pwszProxy;
    auto port=std::to_wstring(first.ProxyPort);
    IN_ADDR ipv4{};
    if(InetPtonW(AF_INET,first.pwszProxy,&ipv4)==1&&ipv4.S_un.S_addr==htonl(0x7f000001))return L"127.0.0.1:"+port;
    if(host.starts_with(L'[')&&host.ends_with(L']'))host=host.substr(1,host.size()-2);
    IN6_ADDR ipv6{};
    if(InetPtonW(AF_INET6,std::wstring(host).c_str(),&ipv6)==1&&IN6_IS_ADDR_LOOPBACK(&ipv6))return L"[::1]:"+port;
    return {};
}
using Addresses=std::unique_ptr<ADDRINFOEXW,decltype(&FreeAddrInfoExW)>;
Addresses Resolve(const std::wstring& host,INTERNET_PORT port,std::stop_token stop,bool local){
    Need(!stop.stop_requested(),"cancelled");Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));Need(bool(event));OVERLAPPED pending{};pending.hEvent=event.get();HANDLE lookup{};ADDRINFOEXW hint{};hint.ai_socktype=SOCK_STREAM;hint.ai_family=AF_UNSPEC;ADDRINFOEXW* result{};
    auto service=std::to_wstring(port);auto code=GetAddrInfoExW(host.c_str(),service.c_str(),NS_DNS,nullptr,&hint,&result,nullptr,&pending,nullptr,&lookup);auto began=std::chrono::steady_clock::now();bool cancelled=false,timedOut=false;
    if(code==WSA_IO_PENDING){for(;;){if(WaitForSingleObject(event.get(),50)==WAIT_OBJECT_0)break;cancelled=stop.stop_requested();timedOut=std::chrono::steady_clock::now()-began>=std::chrono::seconds(5);if(cancelled||timedOut){GetAddrInfoExCancel(&lookup);WaitForSingleObject(event.get(),INFINITE);break;}}code=GetAddrInfoExOverlappedResult(&pending);}
    Addresses owned(result,FreeAddrInfoExW);Need(!cancelled&&!stop.stop_requested(),"cancelled");Need(!timedOut,"timeout");Need(code==0,local?"local_unavailable":"network_error");return owned;
}
std::string Escape(std::string_view text){std::string out;for(unsigned char c:text){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=c;else{char hex[4];sprintf_s(hex,"%%%02X",c);out+=hex;}}return out;}
}
Client::Client(){session=WinHttpOpen(L"zBox/1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC);Need(session!=nullptr);}
Client::~Client(){if(session)WinHttpCloseHandle(session);}
Plan ForModel(const std::string& app,const models::Model& model,const std::string& body,const std::string& draftKey){models::ValidateBody(model,body);Plan p;p.url=model.url;p.body=body;p.timeout=model.timeout;p.model=true;p.headers["Content-Type"]="application/json";if(model.authentication=="apiKey"){auto key=draftKey.empty()?models::Key(app,model):draftKey;Need(!key.empty(),"credential_missing");Need(key.size()<=2560&&std::none_of(key.begin(),key.end(),[](unsigned char c){return c<32||c==127;}),"invalid_parameters");p.headers["Authorization"]="Bearer "+key;SecureZeroMemory(key.data(),key.size());}return p;}
Plan Prepare(const PluginManifest& m,const std::filesystem::path& dataRoot,yyjson_val* value){
    Need(m.web&&std::find(m.capabilities.begin(),m.capabilities.end(),"network.request")!=m.capabilities.end(),"permission_denied");auto endpoint=models::String(value,"endpoint"),body=models::String(value,"body");Need(body.size()<=65536,"invalid_arguments");
    if(endpoint.starts_with("custom-")){Need(m.web->userConfiguredModels,"permission_denied");auto list=models::Read(dataRoot,m.id);auto found=std::find_if(list.begin(),list.end(),[&](auto& model){return model.id==endpoint;});auto revision=yyjson_obj_get(value,"revision");Need(found!=list.end()&&yyjson_is_int(revision)&&yyjson_get_sint(revision)==found->revision,"configuration_changed");return ForModel(m.id,*found,body);}
    auto found=std::find_if(m.web->requestEndpoints.begin(),m.web->requestEndpoints.end(),[&](auto& item){return item.id==endpoint;});Need(found!=m.web->requestEndpoints.end(),"permission_denied");Plan p;p.url=found->url;p.method=found->method;p.body=body;p.headers=found->headers;p.cookies=found->sessionCookies;p.responseLimit=found->responseLimit;Need(p.method=="POST"||p.body.empty(),"invalid_arguments");
    if(auto query=yyjson_obj_get(value,"query")){Need(yyjson_is_obj(query),"invalid_arguments");size_t i,n;yyjson_val *key,*v;yyjson_obj_foreach(query,i,n,key,v){std::string name(yyjson_get_str(key),yyjson_get_len(key));Need(std::find(found->queryKeys.begin(),found->queryKeys.end(),name)!=found->queryKeys.end()&&yyjson_is_str(v)&&yyjson_get_len(v)<=2048,"invalid_arguments");p.url+=(p.url.find('?')==p.url.npos?'?':'&');p.url+=Escape(name)+"="+Escape(std::string_view(yyjson_get_str(v),yyjson_get_len(v)));}}Need(p.url.size()<=8192,"invalid_arguments");return p;
}
Reply Client::Send(Plan plan,std::stop_token stop)const{
    struct Secrets{Plan& p;~Secrets(){auto i=p.headers.find("Authorization");if(i!=p.headers.end())SecureZeroMemory(i->second.data(),i->second.size());}} secrets{plan};
    auto uri=Wide(plan.url);URL_COMPONENTS parts{sizeof(parts)};parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=parts.dwUserNameLength=parts.dwPasswordLength=DWORD(-1);Need(WinHttpCrackUrl(uri.c_str(),0,0,&parts)!=FALSE,"invalid_url");Need(!parts.dwUserNameLength&&!parts.dwPasswordLength,"address_denied");std::wstring host(parts.lpszHostName,parts.dwHostNameLength),route(parts.lpszUrlPath,parts.dwUrlPathLength);if(parts.dwExtraInfoLength)route.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);Need(route.find('#')==route.npos,"invalid_url");bool local=host==L"localhost"||host==L"127.0.0.1"||host==L"::1"||host==L"[::1]";Need(parts.nScheme==INTERNET_SCHEME_HTTPS||(local&&plan.model&&parts.nScheme==INTERNET_SCHEME_HTTP),"address_denied");
    WSADATA startup{};Need(WSAStartup(MAKEWORD(2,2),&startup)==0);struct Winsock{~Winsock(){WSACleanup();}}cleanup;auto started=std::chrono::steady_clock::now();auto dns=host;if(dns==L"[::1]")dns=L"::1";auto resolved=Resolve(dns,parts.nPort,stop,local);auto addresses=resolved.get();std::wstring pinned;
    bool synthetic=false;
    for(auto p=addresses;p;p=p->ai_next){
        if(!(local?Loopback(p->ai_addr):Public(p->ai_addr))){
            Need(!local&&SyntheticModelAddress(p->ai_addr),"address_denied");
            synthetic=true;
            continue;
        }
        if(pinned.empty()){
            wchar_t numeric[NI_MAXHOST]{};
            Need(GetNameInfoW(p->ai_addr,static_cast<socklen_t>(p->ai_addrlen),numeric,NI_MAXHOST,nullptr,0,NI_NUMERICHOST)==0);
            pinned=numeric;
        }
    }
    std::wstring proxy;
    if(synthetic){
        // A configured loopback proxy can resolve preset hosts that have synthetic DNS answers.
        Need(plan.model&&parts.nScheme==INTERNET_SCHEME_HTTPS&&parts.nPort==443&&PresetModelHost(host),"address_denied");
        proxy=LocalModelProxy(uri,stop,started+std::chrono::seconds(plan.timeout));
        Need(!proxy.empty(),"address_denied");
    }else Need(!pinned.empty());
    Need(!stop.stop_requested(),"cancelled");Completion completion;Need(completion.event&&completion.closed);Internet connection{WinHttpConnect(session,host.c_str(),parts.nPort,0)};Need(connection.value!=nullptr);Internet request{WinHttpOpenRequest(connection,Wide(plan.method).c_str(),route.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,parts.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0)};Need(request.value!=nullptr);
    if(proxy.empty())Need(WinHttpSetOption(request,WINHTTP_OPTION_RESOLUTION_HOSTNAME,pinned.data(),static_cast<DWORD>((pinned.size()+1)*sizeof(wchar_t)))!=FALSE);
    else{
        WINHTTP_PROXY_INFO settings{WINHTTP_ACCESS_TYPE_NAMED_PROXY,proxy.data(),WINHTTP_NO_PROXY_BYPASS};
        Need(WinHttpSetOption(request,WINHTTP_OPTION_PROXY,&settings,sizeof(settings))!=FALSE);
    }
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION|(plan.cookies?0:WINHTTP_DISABLE_COOKIES);Need(WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))!=FALSE);WinHttpSetTimeouts(request,5000,5000,plan.timeout*1000,plan.timeout*1000);
    DWORD_PTR ctx=reinterpret_cast<DWORD_PTR>(&completion);Need(WinHttpSetOption(request,WINHTTP_OPTION_CONTEXT_VALUE,&ctx,sizeof(ctx))!=FALSE);Need(WinHttpSetStatusCallback(request,Completed,WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS|WINHTTP_CALLBACK_FLAG_HANDLES,0)!=WINHTTP_INVALID_STATUS_CALLBACK);request.completion=&completion;
    auto start=started;auto wait=[&](BOOL issued,DWORD expected){Need(issued||GetLastError()==ERROR_IO_PENDING,local?"local_unavailable":"network_error");for(;;){Need(!stop.stop_requested(),"cancelled");Need(std::chrono::steady_clock::now()-start<std::chrono::seconds(plan.timeout),"timeout");auto ready=WaitForSingleObject(completion.event.get(),50);if(ready==WAIT_TIMEOUT)continue;Need(ready==WAIT_OBJECT_0);if(completion.status.load()==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR){auto error=completion.error.load();Fail(error==ERROR_WINHTTP_TIMEOUT?"timeout":error==ERROR_WINHTTP_SECURE_FAILURE?"tls_error":local?"local_unavailable":"network_error");}Need(completion.status.load()==expected);ResetEvent(completion.event.get());return completion.count.load();}};
    std::wstring headers;for(auto& [name,value]:plan.headers)headers+=Wide(name+": "+value+"\r\n");struct Wipe{std::wstring& s;~Wipe(){SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));}}wipe{headers};
    wait(WinHttpSendRequest(request,headers.c_str(),static_cast<DWORD>(headers.size()),plan.body.empty()?nullptr:plan.body.data(),static_cast<DWORD>(plan.body.size()),static_cast<DWORD>(plan.body.size()),ctx),WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE);wait(WinHttpReceiveResponse(request,nullptr),WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
    DWORD status{},size=sizeof(status);Need(WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr)!=FALSE);Need(status<300||status>=400,"redirect_denied");std::string bytes;char buffer[16384];DWORD count{};do{count=wait(WinHttpReadData(request,buffer,sizeof(buffer),nullptr),WINHTTP_CALLBACK_STATUS_READ_COMPLETE);Need(bytes.size()+count<=plan.responseLimit,"output_too_large");bytes.append(buffer,count);}while(count);if(!bytes.empty())Wide(bytes);return {status,std::move(bytes)};
}
}
