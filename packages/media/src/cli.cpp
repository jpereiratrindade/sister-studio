#include "sister_media/capabilities.hpp"
#include <iostream>
#include <fstream>
using namespace sister_media;
int main(int argc,char** argv) {
    try {
        const std::string command=argc>1?argv[1]:"inventory";
        if(command=="resolve") {std::cout<<Json{{"ffmpeg",MediaCapabilityManager::executable("ffmpeg")},{"ffprobe",MediaCapabilityManager::executable("ffprobe")}}.dump();return 0;}
        MediaCapabilityManager manager; Json result;
        if(command=="inventory"||command=="diagnose")result=manager.inventory(command=="diagnose");
        else if(command=="select"&&argc==3) { auto s=manager.select(Json::parse(argv[2]));result=manager.provenance(s);result["sample"]=manager.sample(s); }
        else if(command=="demo"&&argc==4) {
            auto selection=manager.select(Json::parse(argv[3])); result=manager.sample(selection,argv[2]);
            std::ofstream report(std::string(argv[2])+".media.json"); report<<result.dump(2);
        }
        else if(command=="validate"&&argc==5)result=manager.validate(argv[2],argv[3],argv[4]);
        else if(command=="prepare"&&argc==3) {
            const auto input=Json::parse(argv[2]), value=input.at("selection");
            Selection s{value.at("encoder"),value.at("codec"),value.at("container"),value.value("device",""),value.at("parameters").get<std::vector<std::string>>(),{}};
            result=MediaCapabilityManager::apply(input.at("arguments").get<std::vector<std::string>>(),s);
        } else throw std::runtime_error("Usage: sister_media inventory|diagnose|resolve|select JSON|prepare JSON|validate FILE CONTAINER CODEC");
        std::cout<<result.dump(2)<<'\n';return result.contains("valid")&&!result.at("valid").get<bool>()?1:0;
    } catch(const std::exception& error) {
        const std::string message=error.what();bool unavailable=message.find("MEDIA_CAPABILITY_UNAVAILABLE:")==0;
        std::cout<<Json{{"error",message},{"status",unavailable?"unavailable":"failed"}}.dump()<<'\n';return unavailable?77:1;
    }
}
