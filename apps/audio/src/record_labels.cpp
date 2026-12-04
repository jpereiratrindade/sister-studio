// Titles are content metadata, independent from generated evidence and media.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
namespace fs=std::filesystem;
using nlohmann::json;
std::string read(const fs::path& p){std::ifstream f(p);return {std::istreambuf_iterator<char>(f),{}};}
bool uuid(const std::string& v){return std::regex_match(v,std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"));}
int main(int argc,char** argv){
 int lock=-1;
 struct RecordGuard{int fd=-1;~RecordGuard(){if(fd>=0)close(fd);}} record_guard;
 try{
  if(argc<5||!uuid(argv[2]))throw std::runtime_error("owner");
  const std::string kind=argv[3],action=argv[4];if(kind!="generation"&&kind!="transcription")throw std::runtime_error("kind");
  const auto owner=fs::path(argv[1])/argv[2];if(fs::is_symlink(owner))throw std::runtime_error("scope");
  if(action=="list"&&!fs::exists(owner)){std::cout<<"{}\n";return 0;}
  if(action=="rename"&&kind=="generation"&&!fs::exists(owner)){fs::create_directories(owner);fs::permissions(owner,fs::perms::owner_all);}
  if(!fs::is_directory(owner))throw std::runtime_error("scope");
  lock=open((owner/".labels.lock").c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);if(lock<0||flock(lock,LOCK_EX)!=0)throw std::runtime_error("lock");
  // Generation ownership is verified by the authoritative DB adapter. Legacy
  // media can have a different basename; labels always use the opaque record ID.
  auto source=[&](const std::string& id){if(kind=="generation")return true;const auto p=owner/id/"state";return !fs::is_symlink(owner/id)&&!fs::is_symlink(p)&&fs::is_regular_file(p);};
  auto label=[&](const std::string& id){return kind=="generation"?owner/(id+".label.json"):owner/id/"label.json";};
  if(action=="list"){
   json result=json::object();for(const auto& item:fs::directory_iterator(owner)){
    std::string key=item.path().filename().string();if(kind=="generation"){if(!key.ends_with(".label.json"))continue;key.resize(key.size()-11);}
    if(!uuid(key)||!source(key)||fs::is_symlink(label(key))||!fs::is_regular_file(label(key)))continue;
    const auto value=json::parse(read(label(key)),nullptr,false);if(value.is_object()&&value.contains("title")&&value["title"].is_string())result[key]=value;
   }std::cout<<result.dump()<<'\n';close(lock);return 0;
  }
  if(action!="rename"||argc!=6||!uuid(argv[5]))throw std::runtime_error("missing");
  if(kind=="generation"){
   record_guard.fd=open((owner/(std::string(argv[5])+".fidelity.lock")).c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
   if(record_guard.fd<0||flock(record_guard.fd,LOCK_EX|LOCK_NB)!=0){std::cout<<"{\"status\":409,\"error\":\"O registro está em uso. Tente novamente ao concluir.\"}\n";close(lock);return 1;}
  }
  if(!source(argv[5]))throw std::runtime_error("missing");
  std::string body;char buffer[4096];while(std::cin.read(buffer,sizeof(buffer))||std::cin.gcount()){body.append(buffer,static_cast<std::size_t>(std::cin.gcount()));if(body.size()>8192)throw std::runtime_error("size");}
  const auto input=json::parse(body);const auto title=input.at("title").get<std::string>();
  const auto characters=std::count_if(title.begin(),title.end(),[](unsigned char c){return (c&0xc0)!=0x80;});
  if(title.empty()||characters>160||title.size()>640||title.find_first_not_of(' ')==std::string::npos||std::any_of(title.begin(),title.end(),[](unsigned char c){return c<32;}))throw std::runtime_error("title");
  const auto target=label(argv[5]);if(fs::is_symlink(target))throw std::runtime_error("scope");
  const auto previous=fs::exists(target)?json::parse(read(target)).value("version",0u):0u;
  if(input.at("version").get<unsigned>()!=previous){std::cout<<"{\"status\":409,\"error\":\"O registro mudou. Atualize a biblioteca.\"}\n";close(lock);return 1;}
  const json value={{"title",title},{"version",previous+1}};const auto data=value.dump();
  const auto temporary=target.string()+"."+std::to_string(getpid())+".tmp";const int fd=open(temporary.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW|O_CLOEXEC,0600);if(fd<0)throw std::runtime_error("write");
  std::size_t offset=0;while(offset<data.size()){const auto n=write(fd,data.data()+offset,data.size()-offset);if(n<=0){close(fd);fs::remove(temporary);throw std::runtime_error("write");}offset+=static_cast<std::size_t>(n);}
  const auto synced=fsync(fd);close(fd);if(synced!=0){fs::remove(temporary);throw std::runtime_error("write");}fs::rename(temporary,target);std::cout<<value.dump()<<'\n';close(lock);return 0;
 }catch(const std::exception&){if(lock>=0)close(lock);std::cout<<"{\"status\":400,\"error\":\"Registro ou título inválido.\"}\n";return 1;}
}
