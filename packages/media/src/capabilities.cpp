#include "sister_media/capabilities.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <csignal>
#include <algorithm>
#include <cerrno>
namespace sister_media {
namespace fs = std::filesystem;
namespace {
std::string read(const fs::path& path) { std::ifstream in(path); return {std::istreambuf_iterator<char>(in),{}}; }
struct Work {
    fs::path path;
    Work() {
        fs::path root = std::getenv("SISTER_MEDIA_DATA_DIR") ? std::getenv("SISTER_MEDIA_DATA_DIR") : SISTER_MEDIA_DEFAULT_DATA;
        fs::create_directories(root); fs::permissions(root,fs::perms::owner_all);
        std::string pattern=(root/"probe-XXXXXX").string(); std::vector<char> name(pattern.begin(),pattern.end()); name.push_back(0);
        if (!mkdtemp(name.data())) throw std::runtime_error("Cannot create private media probe directory");
        path=name.data();
    }
    ~Work() { std::error_code ec; fs::remove_all(path,ec); }
};
Json run(const std::vector<std::string>& args, int timeout=30) {
    Work work;
    // Probes are autonomous jobs, never interactive terminal processes. A child
    // in its own process group can otherwise be stopped by SIGTTIN on stdin.
    const int in=open("/dev/null",O_RDONLY|O_CLOEXEC);
    const int out=open((work.path/"out").c_str(),O_CREAT|O_WRONLY|O_TRUNC|O_CLOEXEC,0600), err=open((work.path/"err").c_str(),O_CREAT|O_WRONLY|O_TRUNC|O_CLOEXEC,0600);
    if(in<0||out<0||err<0) {
        for(const int fd:{in,out,err}) if(fd>=0) close(fd);
        throw std::runtime_error("Cannot prepare non-interactive media process");
    }
    std::vector<char*> argv; for(const auto& arg:args) argv.push_back(const_cast<char*>(arg.c_str())); argv.push_back(nullptr);
    const auto pid=fork();
    if(pid==0) {
        if(setpgid(0,0)<0||dup2(in,STDIN_FILENO)<0||dup2(out,STDOUT_FILENO)<0||dup2(err,STDERR_FILENO)<0) _exit(126);
        for(const int fd:{in,out,err}) if(fd>STDERR_FILENO) close(fd);
        execv(argv[0],argv.data()); _exit(127);
    }
    close(in);close(out);close(err); if(pid<0) throw std::runtime_error("Cannot launch media process"); setpgid(pid,pid);
    int status=0, stop_signal=0; bool timedout=false;
    const auto terminate_and_reap=[&] {
        kill(-pid,SIGKILL);
        // Also target the child if process-group creation failed.
        kill(pid,SIGKILL);
        while(waitpid(pid,&status,0)<0&&errno==EINTR) {}
    };
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(timeout);
    while(true) {
        const auto waited=waitpid(pid,&status,WNOHANG|WUNTRACED);
        if(waited==pid) {
            if(WIFSTOPPED(status)) { stop_signal=WSTOPSIG(status); terminate_and_reap(); }
            break;
        }
        if(waited<0) {
            if(errno==EINTR)continue;
            if(errno!=ECHILD) terminate_and_reap();
            throw std::runtime_error("Cannot wait for media process");
        }
        if(std::chrono::steady_clock::now()>deadline) { timedout=true; terminate_and_reap(); break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return {{"exit_code",!timedout&&!stop_signal&&WIFEXITED(status)?WEXITSTATUS(status):-1},
            {"timeout",timedout},{"stop_signal",stop_signal},{"term_signal",WIFSIGNALED(status)?WTERMSIG(status):0},
            {"stdout",read(work.path/"out")},{"stderr",read(work.path/"err").substr(0,16000)}};
}
Json names(const std::string& listing) {
    Json result=Json::array(); std::istringstream input(listing); std::string line;
    while(std::getline(input,line)) { std::istringstream fields(line); std::string flags,name; fields>>flags>>name;
        if(!name.empty()&&flags.find_first_not_of(".ABCDEFGHIJKLMNOPQRSTUVWXYZ|")==std::string::npos && name!="=" && flags.size()<9) result.push_back(name);
    }
    return result;
}
bool contains(const Json& values,const std::string& name) { return std::find(values.begin(),values.end(),name)!=values.end(); }
Json devices() {
    Json result=Json::array(); if(!fs::exists("/sys/class/drm"))return result;
    for(const auto& entry:fs::directory_iterator("/sys/class/drm")) {
        const auto name=entry.path().filename().string(); if(name.rfind("renderD",0)!=0)continue;
        auto vendor=read(entry.path()/"device/vendor"); vendor.erase(std::remove(vendor.begin(),vendor.end(),'\n'),vendor.end());
        const auto node="/dev/dri/"+name;
        result.push_back({{"path",node},{"vendor_id",vendor},{"vendor",vendor=="0x1002"?"AMD":vendor=="0x8086"?"Intel":"Other"},{"accessible",access(node.c_str(),R_OK|W_OK)==0}});
    }
    return result;
}
std::vector<Selection> candidates(const Json& request) {
    if(request.value("media_type","video")=="audio") {
        const auto codec=request.value("codec","vorbis"), container=request.value("container","ogg");
        if(request.value("acceleration","cpu")=="gpu")throw std::runtime_error("Audio policy does not provide GPU encoding");
        if((codec=="vorbis"||codec=="opus")&&container!="ogg")throw std::runtime_error("Requested audio codec/container mismatch");
        std::vector<Selection> result;
        if(codec=="vorbis")result.push_back({"libvorbis",codec,container,"",{"-c:a","libvorbis","-q:a","5"},{}});
        else if(codec=="opus")result.push_back({"libopus",codec,container,"",{"-c:a","libopus","-b:a","128k"},{}});
        else if(codec=="mp3"&&container=="mp3")result.push_back({"libmp3lame",codec,container,"",{"-c:a","libmp3lame","-q:a","2"},{}});
        else if(codec=="aac"&&container=="mp4") {
            result.push_back({"aac",codec,container,"",{"-c:a","aac","-b:a","192k"},{}});
            result.push_back({"libfdk_aac",codec,container,"",{"-c:a","libfdk_aac","-b:a","192k"},{}});
        } else if(codec=="pcm_s24le"&&container=="wav")result.push_back({codec,codec,container,"",{"-c:a",codec},{}});
        else throw std::runtime_error("Unsupported requested audio format");
        return result;
    }
    const auto codec=request.value("codec","h264"), container=request.value("container","mp4"), accel=request.value("acceleration","auto"), purpose=request.value("purpose","distribution");
    const auto quality=request.value("quality",purpose=="archive"?"quality":purpose=="preview"?"speed":"balanced");
    const auto compatibility=request.value("compatibility","requested");
    if(compatibility!="requested"&&compatibility!="broad"&&compatibility!="modern")throw std::runtime_error("Invalid compatibility policy");
    if(compatibility=="broad"&&codec!="auto"&&codec!="h264"&&container=="mp4")throw std::runtime_error("Explicit codec conflicts with broad MP4 compatibility policy");
    if(container!="mp4"&&container!="webm")throw std::runtime_error("Unsupported requested container");
    if(codec!="h264"&&codec!="hevc"&&codec!="av1"&&codec!="vp9"&&codec!="auto")throw std::runtime_error("Unsupported requested video codec");
    if(accel!="auto"&&accel!="cpu"&&accel!="gpu")throw std::runtime_error("Invalid acceleration policy");
    if(quality!="balanced"&&quality!="quality"&&quality!="speed")throw std::runtime_error("Invalid quality policy");
    if(purpose!="distribution"&&purpose!="preview"&&purpose!="archive")throw std::runtime_error("Invalid operation purpose");
    std::vector<std::string> codecs=codec=="auto"?(container=="webm"?std::vector<std::string>{"vp9","av1"}:std::vector<std::string>{"h264","av1"}):std::vector<std::string>{codec};
    if(codec=="auto"&&compatibility=="broad"&&container=="mp4")codecs={"h264"};
    if(codec=="auto"&&compatibility=="modern")codecs={"av1"};
    std::vector<Selection> result;
    for(const auto& c:codecs) {
        if(container=="webm"&&c!="vp9"&&c!="av1")throw std::runtime_error("Requested codec incompatible with WebM; no format substitution permitted");
        if(container=="mp4"&&c=="vp9")throw std::runtime_error("VP9 policy requires WebM");
        const auto crf=quality=="quality"?"18":quality=="speed"||purpose=="preview"?"28":"23";
        if(accel!="cpu") for(const auto& dev:devices()) {
            if(!dev.at("accessible").get<bool>())continue;
            if(request.contains("device")&&request.at("device")!=dev.at("path"))continue;
            const std::string encoder=c=="h264"?"h264_vaapi":c=="hevc"?"hevc_vaapi":c=="vp9"?"vp9_vaapi":"av1_vaapi";
            result.push_back({encoder,c,container,dev.at("path"),{"-c:v",encoder,"-qp",quality=="quality"?"20":"26"},Json{}});
        }
        if(accel=="gpu")continue;
        if(c=="h264") {
            result.push_back({"libx264",c,container,"",{"-c:v","libx264","-preset",quality=="speed"?"ultrafast":"veryfast","-crf",crf},Json{}});
            result.push_back({"libopenh264",c,container,"",{"-c:v","libopenh264","-b:v",quality=="quality"?"8M":"4M"},Json{}});
        } else if(c=="av1") {
            result.push_back({"libsvtav1",c,container,"",{"-c:v","libsvtav1","-preset","10","-crf",quality=="quality"?"24":"32","-svtav1-params","lp=2"},Json{}});
            result.push_back({"libaom-av1",c,container,"",{"-c:v","libaom-av1","-cpu-used","8","-crf","32"},Json{}});
        } else if(c=="hevc") result.push_back({"libx265",c,container,"",{"-c:v","libx265","-preset","ultrafast","-x265-params","pools=1:frame-threads=1"},Json{}});
        else result.push_back({"libvpx-vp9",c,container,"",{"-c:v","libvpx-vp9","-deadline","realtime","-cpu-used","8","-crf","32","-b:v","0"},Json{}});
    }
    return result;
}
}
std::string MediaCapabilityManager::executable(const std::string& name) {
    if(name!="ffmpeg"&&name!="ffprobe")throw std::runtime_error("Unknown media executable");
    const char* configured=std::getenv(name=="ffmpeg"?"SISTER_MEDIA_FFMPEG":"SISTER_MEDIA_FFPROBE");
    if(!configured && name=="ffmpeg") configured=std::getenv("SISTER_AUDIO_FFMPEG");
    if(configured) { const auto path=fs::canonical(configured); if(access(path.c_str(),X_OK))throw std::runtime_error("Configured media executable is not executable"); return path.string(); }
    if(name=="ffprobe"&&std::getenv("SISTER_MEDIA_FFMPEG")) {
        auto path=fs::path(executable("ffmpeg")).parent_path()/"ffprobe"; if(access(path.c_str(),X_OK)==0)return fs::canonical(path).string();
        throw std::runtime_error("Configure SISTER_MEDIA_FFPROBE for the selected FFmpeg installation");
    }
    std::istringstream paths(std::getenv("PATH")?std::getenv("PATH"):"");std::string part;
    while(std::getline(paths,part,':')) { auto path=fs::path(part)/name;if(access(path.c_str(),X_OK)==0&&fs::is_regular_file(path))return fs::canonical(path).string(); }
    throw std::runtime_error("Media executable unavailable: "+name);
}
MediaCapabilityManager::MediaCapabilityManager():ffmpeg_(executable("ffmpeg")),ffprobe_(executable("ffprobe")) {
    const auto result=run({ffmpeg_,"-version"},10);
    if(result.at("exit_code")!=0)throw std::runtime_error("Selected FFmpeg cannot run");
    const auto output=result.at("stdout").get<std::string>(); auto config=output.find("configuration:");
    identity_={{"path",ffmpeg_},{"ffprobe",ffprobe_},{"version",output.substr(0,output.find('\n'))},{"build_configuration",config==std::string::npos?"":output.substr(config,output.find('\n',config)-config)}};
}
Json MediaCapabilityManager::inventory(bool test) {
    Json result{{"schema","sister.media-capabilities/1.0"},{"ffmpeg",identity_},{"devices",devices()},{"tests",Json::array()}};
    for(const auto& kind:{"encoders","decoders","filters","formats","hwaccels"}) {
        const auto listing=run({ffmpeg_,"-hide_banner",std::string("-")+kind},10);
        result[kind]=std::string(kind)=="hwaccels"?Json::array():names(listing.at("stdout"));
        if(std::string(kind)=="hwaccels") { std::istringstream lines(listing.at("stdout").get<std::string>());std::string line;while(std::getline(lines,line))if(!line.empty()&&line.find(' ')==std::string::npos)result[kind].push_back(line); }
        result[std::string(kind)+"_exit_code"]=listing.at("exit_code");
    }
    if(test) {
        for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"vorbis","ogg"},{"opus","ogg"},{"mp3","mp3"},{"aac","mp4"},{"pcm_s24le","wav"}})
            for(const auto& candidate:candidates({{"media_type","audio"},{"codec",pair.first},{"container",pair.second}}))
                if(contains(result.at("encoders"),candidate.encoder))result["tests"].push_back(sample(candidate));
        for(const auto& codec:{"h264","hevc","av1","vp9"}) for(auto candidate:candidates({{"codec",codec},{"container",std::string(codec)=="vp9"?"webm":"mp4"}})) {
            if(contains(result.at("encoders"),candidate.encoder))result["tests"].push_back(sample(candidate));
            else result["tests"].push_back({{"encoder",candidate.encoder},{"codec",candidate.codec},{"status","unavailable"},{"reason","encoder_not_advertised"}});
        }
    }
    return result;
}
std::vector<std::string> MediaCapabilityManager::apply(std::vector<std::string> args,const Selection& s) {
    args[0]=executable("ffmpeg");
    if(!s.device.empty()) {
        args.insert(args.begin()+1,{"-vaapi_device",s.device});
        bool transformed=false;
        for(std::size_t i=0;i+1<args.size();++i)if(args[i]=="-vf") {args[i+1]+=",format=nv12,hwupload";transformed=true;}
        if(!transformed) for(std::size_t i=0;i+1<args.size();++i)if(args[i]=="-filter_complex") {
            for(std::size_t j=i+2;j+1<args.size();++j)if(args[j]=="-map"&&args[j+1].front()=='[') {
                args[i+1]+=";"+args[j+1]+"format=nv12,hwupload[studio_gpu]";args[j+1]="[studio_gpu]";transformed=true;break;
            } break;
        }
        if(!transformed)args.insert(args.end()-1,{"-vf","format=nv12,hwupload"});
        for(std::size_t i=0;i+1<args.size();++i)if(args[i]=="-pix_fmt") {args.erase(args.begin()+i,args.begin()+i+2);break;}
    }
    args.insert(args.end()-1,s.options.begin(),s.options.end());return args;
}
Json MediaCapabilityManager::validate(const std::string& path,const std::string& container,const std::string& codec) {
    auto probe=run({ffprobe_,"-v","error","-show_streams","-show_format","-of","json",path});
    Json result{{"probe_exit_code",probe.at("exit_code")},{"valid",false}};
    if(probe.at("exit_code")!=0){result["error"]=probe.at("stderr");return result;}
    auto metadata=Json::parse(probe.at("stdout").get<std::string>()); bool found=false;
    const bool audio = codec != "h264" && codec != "hevc" && codec != "av1" && codec != "vp9";
    for(const auto& stream:metadata.at("streams"))if(stream.value("codec_type","")==(audio?"audio":"video")) {found=stream.value("codec_name","")==codec&&(audio?stream.value("channels",0)>0:stream.value("width",0)>0&&stream.value("height",0)>0); result[audio?"audio":"video"]={{"codec",stream.value("codec_name","")},{"width",stream.value("width",0)},{"height",stream.value("height",0)}};break;}
    const auto format=metadata.at("format").value("format_name","");
    double seconds=0; try { seconds=std::stod(metadata.at("format").value("duration","0")); } catch(...) {}
    auto decoded=run({ffmpeg_,"-v","error","-nostdin","-i",path,"-map",audio?"0:a:0":"0:v:0","-f","null","-"},std::max(60,static_cast<int>(std::min(3600.0,seconds*3+30))));
    result["format"]=format; result["duration"]=metadata.at("format").value("duration","");result["decode_exit_code"]=decoded.at("exit_code");
    result["valid"]=found&&decoded.at("exit_code")==0&&format.find(container)!=std::string::npos;
    result["decode_error"]=decoded.at("stderr"); return result;
}
Json MediaCapabilityManager::provenance(const Selection& s)const {return {{"ffmpeg",identity_},{"encoder",s.encoder},{"codec",s.codec},{"container",s.container},{"device",s.device},{"parameters",s.options},{"selection",s.evidence}};}
Json MediaCapabilityManager::sample(const Selection& s,const std::string& destination) {
    Work work;const auto output=destination.empty()?(work.path/("sample."+s.container)).string():destination;
    const bool audio=s.codec!="h264"&&s.codec!="hevc"&&s.codec!="av1"&&s.codec!="vp9";
    auto args=apply({ffmpeg_,"-v","error","-nostdin","-y","-f","lavfi","-i",audio?"sine=frequency=440:duration=0.3":"testsrc2=s=320x180:r=30:d=0.2",audio?"-vn":"-an","-threads","1",output},s);
    const auto encoded=run(args,30); Json result=provenance(s);result["encode_exit_code"]=encoded.at("exit_code"); result["error"]=encoded.at("stderr");
    result["encode_timeout"]=encoded.at("timeout");result["encode_stop_signal"]=encoded.at("stop_signal");result["encode_term_signal"]=encoded.at("term_signal");
    if(encoded.at("exit_code")!=0) {
        result["status"]="unavailable";
        result["reason"]=encoded.at("timeout").get<bool>()?"runtime_probe_timeout":encoded.at("stop_signal").get<int>()?"runtime_probe_stopped":encoded.at("term_signal").get<int>()?"runtime_probe_signalled":"runtime_probe_failed";
        return result;
    }
    result["validation"]=validate(output,s.container,s.codec);result["status"]=result.at("validation").at("valid").get<bool>()?"available":"validation_failed";return result;
}
Selection MediaCapabilityManager::select(const Json& request) {
    // Selection needs only the encoder listing and the real encode/decode probe.
    const auto listing=run({ffmpeg_,"-hide_banner","-encoders"},10);
    if(listing.at("exit_code")!=0)throw std::runtime_error("Could not enumerate media encoders: "+listing.at("stderr").get<std::string>());
    const auto encoders=names(listing.at("stdout"));Json attempts=Json::array();
    for(auto s:candidates(request)) {
        if(request.contains("exclude")&&contains(request.at("exclude"),s.encoder+"@"+s.device)) continue;
        if(request.contains("encoder")&&request.at("encoder")!=s.encoder)continue;
        if(!contains(encoders,s.encoder)){attempts.push_back({{"encoder",s.encoder},{"status","unavailable"},{"reason","encoder_not_advertised"}});continue;}
        auto test=sample(s);attempts.push_back(test);
        if(test.at("status")=="available") {s.evidence={{"request",request},{"attempts",attempts}};return s;}
        if(test.at("status")=="validation_failed")throw std::runtime_error("Encoder produced an invalid file: "+s.encoder);
    }
    throw std::runtime_error("MEDIA_CAPABILITY_UNAVAILABLE: no validated encoder satisfies "+request.dump()+"; attempts="+attempts.dump());
}
}
