#include "web_request.hpp"
#include <iostream>
#include <fstream>
using namespace zbox;
void Require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
template<class F> void Denied(F f,const char* expected){try{f();}catch(const std::exception& e){Require(std::string(e.what())==expected,e.what());return;}throw std::runtime_error("expected rejection");}
int main(){try{
    ComApartment apartment;auto root=std::filesystem::temp_directory_path()/(L"zbox-translator-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directory(root);
    auto app="dev.translator-test-"+std::to_string(GetCurrentProcessId());
    struct Cleanup {std::filesystem::path root;std::string app;~Cleanup(){try{models::Clear(root,app);}catch(...){}}} cleanup{root,app};
    models::Model m;m.name="Test model";m.url="https://example.com/v1/chat/completions";m.model="test";
    auto saved=models::Save(root,app,m,"fixture-key-only");Require(models::Key(app,saved)=="fixture-key-only","native credential round trip");Require(models::Read(root,app).front()==saved,"configuration round trip");
    auto page=models::Settings(root,app);Require(page.find("fixture-key-only")==page.npos&&page.find(saved.credential)==page.npos,"page credential exposure");
    std::ifstream file(root/L"business"/Wide(app)/L"settings.json");std::string stored((std::istreambuf_iterator<char>(file)),{});Require(stored.find("fixture-key-only")==stored.npos,"key stored in JSON");file.close();
    auto body=models::SampleBody(saved);models::ValidateBody(saved,body);auto invalid=body;invalid.replace(invalid.find("false"),5,"true");Denied([&]{models::ValidateBody(saved,invalid);},"invalid_arguments");
    auto changed=saved;changed.url="https://example.org/v1/chat/completions";Denied([&]{models::Save(root,app,changed,"");},"credential_missing");Require(models::Read(root,app).front()==saved,"failed save changed configuration");
    auto replacement=models::Save(root,app,saved,"replacement-fixture-key");Require(replacement.revision==saved.revision+1,"revision");Denied([&]{models::Save(root,app,saved,"stale");},"configuration_changed");models::Cleanup(root,app);Require(!models::HasKey(app,saved),"old key not retired");
    models::Model local;local.id="custom-local";local.name="Local";local.url="http://127.0.0.1:11434/v1/chat/completions";local.model="test";local.authentication="none";models::Validate(local);local.url="http://192.168.1.1/chat/completions";Denied([&]{models::Validate(local);},"invalid_url");
    webrequest::Client client;webrequest::Plan plan;plan.url="https://127.0.0.2/chat/completions";plan.model=true;Denied([&]{client.Send(plan);},"address_denied");
    Require(models::Translation("{\"choices\":[{\"message\":{\"content\":\"你好\"},\"finish_reason\":\"stop\"}]}",200)=="你好","model response");Denied([&]{models::Translation("{}",429);},"rate_limited");
    models::Delete(root,app,replacement.id);models::Cleanup(root,app);Require(models::Read(root,app).empty()&&!models::HasKey(app,replacement),"model deletion");
    std::cout<<"PASS model persistence, credential isolation, revisions, request limits and address policy\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
