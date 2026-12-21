#include "../src/audio_intelligence.hpp"
#include <cassert>
#include <iostream>
#include <thread>
using namespace sister_audio::intelligence;
int main(int argc, char** argv) {
    assert(argc == 3);
    std::map<std::string,std::string> h{
        {"host","127.0.0.1:18013"},{"origin","http://127.0.0.1:18013"},
        {"x-sis-audio","exp01-b"},{"x-sis-job","0123456789abcdef0123456789abcdef"},
        {"x-sis-mode","dsp"},{"x-sis-prompt","Descreva%20o%20som"}};
    assert(local_request(true,h));
    assert(!local_request(false,h));
    h["origin"]="http://evil.test"; assert(!local_request(true,h));
    h["origin"]="http://127.0.0.1:18013";
    h["x-forwarded-proto"]="https"; assert(!local_request(true,h));h.erase("x-forwarded-proto");
    h["host"]="evil.test";assert(!local_request(true,h));h["host"]="127.0.0.1:18013";
    Coordinator c(argv[1]);
    const std::string prefix="/api/sound-lab/intelligence/";
    assert(c.handle("GET",prefix+"status","",h).body.find("\"available\":true")!=std::string::npos);
    assert(c.handle("POST",prefix+"analyze","invalid",h).status==400);
    std::ifstream file(argv[2],std::ios::binary);
    std::string wav((std::istreambuf_iterator<char>(file)),{});
    assert(c.handle("POST",prefix+"analyze",wav,h).status==202);
    assert(c.handle("POST",prefix+"analyze",wav,h).status==409);
    assert(c.handle("POST",prefix+"unload","",h).status==409);
    auto wrong=h;wrong["x-sis-job"]="0123456789abcdef0123456789abcdee";
    assert(c.handle("GET",prefix+"result","",wrong).status==404);
    for(int j=0;j<2;++j){
        Reply r{202,""};
        for(int i=0;i<200&&r.status==202;++i){
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            r=c.handle("GET",prefix+"result","",h);
        }
        assert(r.status==200);assert(r.body.find("sis.audio-ir/1.0")!=std::string::npos);
        assert(r.body.find("\"dominant_hz\": 440.0")!=std::string::npos);
        assert(c.handle("GET",prefix+"status","",h).body.find("\"resident_process\":true")!=std::string::npos);
        if(j==0) assert(c.handle("POST",prefix+"analyze",wav,h).status==202);
    }
    assert(c.handle("POST",prefix+"unload","",h).status==200);
    assert(c.handle("GET",prefix+"status","",h).body.find("\"resident_process\":false")!=std::string::npos);
    assert(c.handle("GET",prefix+"result","",h).status==404);
    std::cout<<"C++ IPC, origin, limits, busy, two real DSP jobs, unload: PASS\n";
}
