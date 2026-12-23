#include "web_request.hpp"
#include <iostream>
#include <fstream>
#include <wincred.h>
using namespace zbox;
void Require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
template<class F> void Denied(F f,const char* expected){try{f();}catch(const std::exception& e){Require(std::string(e.what())==expected,e.what());return;}throw std::runtime_error("expected rejection");}

// HasKey reports availability. For deletion, only ERROR_NOT_FOUND proves
// absence. Check the exact test target before and after removal.
bool FixtureCredentialExists(const std::string& app,const models::Model& model){
    Require(app.starts_with("dev.translator-test-")&&!model.credential.empty(),"invalid credential fixture");
    const auto target=L"zBox/"+Wide(app)+L"/models/"+Wide(model.credential);
    PCREDENTIALW credential{};
    if(!CredReadW(target.c_str(),CRED_TYPE_GENERIC,0,&credential)){
        const auto error=GetLastError();
        if(error==ERROR_NOT_FOUND)return false;
        throw std::runtime_error("CredReadW on fixture failed (Win32 "+std::to_string(error)+")");
    }
    if(credential->CredentialBlobSize)SecureZeroMemory(credential->CredentialBlob,credential->CredentialBlobSize);
    CredFree(credential);
    return true;
}

void VerifyWithoutCredentials(const std::filesystem::path& root,const std::string& app){
    models::Model local;
    local.name="Local";local.url="http://127.0.0.1:11434/v1/chat/completions";
    local.model="test";local.authentication="none";
    auto saved=models::Save(root,app,local,"");
    Require(saved.credential.empty()&&models::Key(app,saved).empty(),"unexpected local credential");
    Require(models::Read(root,app)==std::vector<models::Model>{saved},"local configuration round trip");
    auto body=models::SampleBody(saved);
    models::ValidateBody(saved,body);
    auto invalid=body;invalid.replace(invalid.find("false"),5,"true");
    Denied([&]{models::ValidateBody(saved,invalid);},"invalid_arguments");
    auto changed=saved;changed.url="http://192.168.1.1/chat/completions";
    Denied([&]{models::Save(root,app,changed,"");},"invalid_url");
    changed=saved;changed.authentication="apiKey";
    Denied([&]{models::Save(root,app,changed,"");},"credential_missing");
    Require(models::Read(root,app)==std::vector<models::Model>{saved},"rejected save changed configuration");
    changed=saved;changed.timeout=90;
    auto revised=models::Save(root,app,changed,"");
    Require(revised.revision==saved.revision+1&&revised.timeout==90,"local model revision");
    Denied([&]{models::Save(root,app,saved,"");},"configuration_changed");
    Require(models::Read(root,app)==std::vector<models::Model>{revised},"stale save changed configuration");
    models::Delete(root,app,revised.id);
    models::Cleanup(root,app);
    Require(models::Read(root,app).empty(),"local model deletion");
    webrequest::Client client;webrequest::Plan plan;plan.url="https://127.0.0.2/chat/completions";plan.model=true;Denied([&]{client.Send(plan);},"address_denied");
    Require(models::Translation("{\"choices\":[{\"message\":{\"content\":\"你好\"},\"finish_reason\":\"stop\"}]}",200)=="你好","model response");Denied([&]{models::Translation("{}",429);},"rate_limited");
    std::cout<<"PASS credential-free model persistence, revisions, deletion, request and address policy\n";
}

int main(int argc,char** argv){try{
    const bool logic=argc==2&&std::string_view(argv[1])=="--logic";
    if(argc!=1&&!logic)return 64;
    ComApartment apartment;
    auto root=std::filesystem::temp_directory_path()/(L"zbox-translator-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    Require(std::filesystem::create_directory(root),"create isolated model fixture");
    auto app="dev.translator-test-"+std::to_string(GetCurrentProcessId());
    struct Cleanup {
        std::filesystem::path root;
        std::string app;
        ~Cleanup(){
            try{
                models::Clear(root,app);
                const auto directory=root/L"business"/Wide(app);
                std::filesystem::remove(directory/L"settings.json");
                std::filesystem::remove(directory);
                std::filesystem::remove(root/L"business");
                std::filesystem::remove(root);
            }catch(...){}
        }
    } cleanup{root,app};
    VerifyWithoutCredentials(root,app);
    if(logic)return 0;
    models::Model m;m.name="Test model";m.url="https://example.com/v1/chat/completions";m.model="test";
    auto before=ReadLightAppSettings(root,app);
    models::Model saved;
    try{saved=models::Save(root,app,m,"fixture-key-only");}
    catch(const std::runtime_error& e){
        if(std::string_view(e.what())=="credential_write_failed"){
            Require(ReadLightAppSettings(root,app)==before,"failed credential write changed model settings");
            std::cout<<"PASS failed CredWriteW preserved settings and stored no plaintext fallback\n";
        }
        throw;
    }
    Require(FixtureCredentialExists(app,saved)&&models::Key(app,saved)=="fixture-key-only","native credential round trip");
    Require(models::Read(root,app)==std::vector<models::Model>{saved},"configuration round trip");
    auto page=models::Settings(root,app);Require(page.find("fixture-key-only")==page.npos&&page.find(saved.credential)==page.npos,"page credential exposure");
    std::ifstream file(root/L"business"/Wide(app)/L"settings.json");Require(bool(file),"read settings after credential save");std::string stored((std::istreambuf_iterator<char>(file)),{});Require(stored.find("fixture-key-only")==stored.npos,"key stored in JSON");file.close();
    auto body=models::SampleBody(saved);models::ValidateBody(saved,body);auto invalid=body;invalid.replace(invalid.find("false"),5,"true");Denied([&]{models::ValidateBody(saved,invalid);},"invalid_arguments");
    auto changed=saved;changed.url="https://example.org/v1/chat/completions";
    Denied([&]{models::Save(root,app,changed,"");},"credential_missing");
    Require(models::Read(root,app)==std::vector<models::Model>{saved},"failed save changed configuration");
    auto replacement=models::Save(root,app,saved,"replacement-fixture-key");
    Require(replacement.revision==saved.revision+1&&replacement.credential!=saved.credential,"revision and key rotation");
    Denied([&]{models::Save(root,app,saved,"stale");},"configuration_changed");
    models::Cleanup(root,app);
    Require(!FixtureCredentialExists(app,saved)&&!models::HasKey(app,saved),"old key not retired");
    Require(models::Read(root,app)==std::vector<models::Model>{replacement},"replacement configuration round trip");
    Require(FixtureCredentialExists(app,replacement)&&models::Key(app,replacement)=="replacement-fixture-key","replacement credential round trip");
    models::Delete(root,app,replacement.id);
    models::Cleanup(root,app);
    Require(models::Read(root,app).empty()&&!FixtureCredentialExists(app,replacement)&&!models::HasKey(app,replacement),"model deletion");
    std::cout<<"PASS model persistence, credential isolation, revisions, request limits and address policy\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
