// Owner-scoped video project catalog. Domain/persistence policy stays in C++20.
#include <nlohmann/json.hpp>
#include "video_production.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
using nlohmann::json;
namespace fs=std::filesystem;
namespace {
struct Error:std::runtime_error {int code;Error(int c,const char* text):std::runtime_error(text),code(c){}};
long long now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::string read(const fs::path& p){std::ifstream in(p);return {std::istreambuf_iterator<char>(in),{}};}
void write(const fs::path& path,const std::string& data){
 const auto temporary=path.string()+"."+std::to_string(getpid())+".tmp";
 const int fd=open(temporary.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW|O_CLOEXEC,0600);
 if(fd<0)throw Error(503,"Não foi possível criar o registro.");
 std::size_t offset=0;
 while(offset<data.size()){const auto n=::write(fd,data.data()+offset,data.size()-offset);if(n<=0){close(fd);fs::remove(temporary);throw Error(503,"Não foi possível salvar o registro.");}offset+=static_cast<std::size_t>(n);}
 const int synced=fsync(fd);close(fd);if(synced!=0){fs::remove(temporary);throw Error(503,"Não foi possível salvar o registro.");}fs::rename(temporary,path);
}
bool id(const std::string& v){return std::regex_match(v,std::regex("[0-9a-f]{32}"));}
std::string random_id(){unsigned char bytes[16];std::ifstream random("/dev/urandom",std::ios::binary);random.read(reinterpret_cast<char*>(bytes),sizeof(bytes));if(!random)throw Error(503,"Identificador indisponível.");const char* hex="0123456789abcdef";std::string result;for(auto b:bytes){result+=hex[b>>4];result+=hex[b&15];}return result;}
std::string title(const json& input){const auto v=input.at("title").get<std::string>();const auto chars=std::count_if(v.begin(),v.end(),[](unsigned char c){return (c&0xc0)!=0x80;});if(v.empty()||chars>160||v.size()>640||std::any_of(v.begin(),v.end(),[](unsigned char c){return c<32;})||v.find_first_not_of(' ')==std::string::npos)throw Error(400,"Informe um nome de até 160 caracteres.");return v;}
fs::path folder(const fs::path& owner,const std::string& value){if(value=="legacy")return owner;if(!id(value))throw Error(404,"Projeto não encontrado.");const auto p=owner/"projects"/value;if(fs::is_symlink(p)||!fs::is_directory(p))throw Error(404,"Projeto não encontrado.");return p;}
json metadata(const fs::path& p,const std::string& key){
 json value;
 if(fs::is_symlink(p/"record.json")||fs::is_symlink(p/"project.json"))throw Error(400,"Registro inválido.");
 if(fs::is_regular_file(p/"record.json"))value=json::parse(read(p/"record.json"));
 else value={{"id",key},{"title","Projeto original"},{"created_at",0},{"updated_at",0},{"version",0}};
 const auto project=json::parse(read(p/"project.json"));value["scenes"]=project.value("scenes",json::array()).size();value["video_ready"]=fs::is_regular_file(p/"output/prototipo_reconhecimento.mp4");return value;
}
void copy_assets(const fs::path& from,const fs::path& to){
 std::uintmax_t total=0;unsigned count=0;
 if(!fs::is_directory(from))return;
 for(const auto& item:fs::recursive_directory_iterator(from)){
  if(item.is_symlink())throw Error(400,"Mídia inválida no projeto.");
  const auto dest=to/fs::relative(item.path(),from);
  if(item.is_directory()){fs::create_directories(dest);continue;}
  if(!item.is_regular_file())throw Error(400,"Mídia inválida no projeto.");
  total+=item.file_size();if(total>2ULL*1024*1024*1024||++count>2000)throw Error(413,"O projeto excede o limite de cópia de mídia.");
  fs::create_directories(dest.parent_path());fs::copy_file(item.path(),dest);fs::permissions(dest,fs::perms::owner_read|fs::perms::owner_write);
 }
}
struct Lock{int fd;explicit Lock(const fs::path& p):fd(open(p.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600)){if(fd<0||flock(fd,LOCK_EX)!=0)throw Error(503,"Catálogo ocupado.");}~Lock(){close(fd);}};
}
int main(int argc,char** argv){
 fs::path partial;
 try{
  if(argc<4||!std::regex_match(argv[2],std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}")))throw Error(400,"Proprietário inválido.");
  const auto root=fs::canonical(argv[1]);const auto owner=root/argv[2];if(fs::is_symlink(owner)||!fs::is_directory(owner))throw Error(404,"Workspace não encontrado.");
  const Lock lock(owner/".records.lock");const std::string action=argv[3];
  auto active=read(owner/".active-project");if(active.empty())active="legacy";
  if(fs::is_symlink(owner/".active-project")||fs::is_symlink(owner/"projects"))throw Error(400,"Catálogo inválido.");
  if(action=="resolve"){const std::string selected=argc>=5?argv[4]:active;std::cout<<json{{"workspace",folder(owner,selected).string()},{"id",selected}}.dump()<<'\n';return 0;}
  if(action=="list"){
   json records=json::array();records.push_back(metadata(owner,"legacy"));
   if(fs::is_directory(owner/"projects"))for(const auto& item:fs::directory_iterator(owner/"projects"))if(!item.is_symlink()&&item.is_directory()&&id(item.path().filename().string()))records.push_back(metadata(item.path(),item.path().filename().string()));
   std::cout<<json{{"records",records},{"active_id",active}}.dump()<<'\n';return 0;
  }
  std::string body;char buffer[4096];while(std::cin.read(buffer,sizeof(buffer))||std::cin.gcount()){body.append(buffer,static_cast<std::size_t>(std::cin.gcount()));if(body.size()>2*1048576)throw Error(413,"Pedido muito grande.");}
  const auto input=body.empty()?json::object():json::parse(body);
  const std::string key=argc>=5?argv[4]:active;
  if(action.starts_with("production-")){std::cout<<video_production::run(owner,action,key,input).dump()<<'\n';return 0;}
  if(action=="create"||action=="duplicate"){
   fs::create_directories(owner/"projects");unsigned count=0;for(const auto& item:fs::directory_iterator(owner/"projects"))if(item.is_directory()&&id(item.path().filename().string()))++count;if(count>=200)throw Error(409,"Limite de 200 projetos atingido.");
   const auto next=random_id();const auto dest=owner/"projects"/next;const auto staging=owner/"projects"/(".pending-"+next);partial=staging;fs::create_directories(staging/"assets");fs::create_directories(staging/"output");fs::permissions(staging,fs::perms::owner_all);
   json project={{"project","novo_projeto"},{"format",{{"width",1920},{"height",1080},{"fps",30}}},{"transition",{{"type","fade"},{"duration",0.8}}},{"audio",json::object()},{"subtitles",{{"enabled",true},{"font_size",38},{"alignment",2}}},{"scenes",json::array()}};
   if(action=="duplicate"){const auto source=folder(owner,key);if(fs::is_symlink(source/"project.json")||fs::is_symlink(source/"assets"))throw Error(400,"Projeto inválido.");project=json::parse(read(source/"project.json"));copy_assets(source/"assets",staging/"assets");copy_assets(source/"provenance",staging/"provenance");}
   const auto name=title(input);project["project"]=name;write(staging/"project.json",project.dump());
   const json record={{"id",next},{"title",name},{"created_at",now()},{"updated_at",now()},{"version",1}};write(staging/"record.json",record.dump());fs::rename(staging,dest);partial.clear();
   write(owner/".active-project",next);std::cout<<record.dump()<<'\n';return 0;
  }
  const auto directory=folder(owner,key);
  if(action=="open"){write(owner/".active-project",key);std::cout<<metadata(directory,key).dump()<<'\n';return 0;}
  auto record=metadata(directory,key);
  if(action=="save"){
   auto project=input;if(!project.is_object()||!project.contains("scenes")||!project["scenes"].is_array())throw Error(400,"Projeto inválido.");
   const int width=project.at("format").at("width").get<int>(),height=project.at("format").at("height").get<int>(),fps=project.at("format").at("fps").get<int>();
   if(width<2||height<2||width>7680||height>7680||width%2||height%2||fps<1||fps>120||project["scenes"].size()>200)throw Error(400,"Formato ou quantidade de cenas inválidos.");
   project.erase("_studio_project_id");write(directory/"project.json",project.dump());record["updated_at"]=now();record["version"]=record.at("version").get<unsigned>()+1;write(directory/"record.json",record.dump());std::cout<<record.dump()<<'\n';return 0;
  }
  if(action=="rename"||action=="delete")if(input.at("version").get<unsigned>()!=record.at("version").get<unsigned>())throw Error(409,"O projeto foi alterado. Atualize a lista.");
  if(action=="rename"){record["title"]=title(input);record["version"]=record.at("version").get<unsigned>()+1;record["updated_at"]=now();write(directory/"record.json",record.dump());std::cout<<record.dump()<<'\n';return 0;}
  if(action=="delete"){
   if(key=="legacy")throw Error(409,"O projeto original é preservado. Exclua cenas e resultados no editor.");
   if(active==key){write(owner/".active-project","legacy");}
   fs::remove_all(directory);std::cout<<"{}\n";return 0;
  }
  throw Error(400,"Ação inválida.");
 }catch(const video_production::Error& error){std::cout<<json{{"error",error.what()},{"status",error.status}}.dump()<<'\n';return 1;}catch(const Error& error){if(!partial.empty())fs::remove_all(partial);std::cout<<json{{"error",error.what()},{"status",error.code}}.dump()<<'\n';return 1;}
 catch(const std::exception&){if(!partial.empty()){std::error_code ignored;fs::remove_all(partial,ignored);}std::cout<<json{{"error","Não foi possível gerenciar o projeto."},{"status",400}}.dump()<<'\n';return 1;}
}
