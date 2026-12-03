#include "sister_media/capabilities.hpp"
#include "sister_audio/voice_speakers.hpp"
#include "voice_review.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <vector>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;
namespace {
std::string read(std::istream& stream, std::size_t limit) {
    std::string result;
    char buffer[4096];
    while (stream.read(buffer, sizeof(buffer)) || stream.gcount()) {
        result.append(buffer, static_cast<std::size_t>(stream.gcount()));
        if (result.size() > limit) { throw std::runtime_error("Input too large"); }
    }
    return result;
}
struct Work {
    fs::path path;
    explicit Work(const fs::path& owner) {
        auto pattern = (owner / ".speakers-XXXXXX").string();
        std::vector<char> name(pattern.begin(), pattern.end()); name.push_back('\0');
        if (!mkdtemp(name.data())) { throw std::runtime_error("Cannot create workspace"); }
        path = name.data();
    }
    ~Work() { std::error_code error; fs::remove_all(path, error); }
};
json infer(const Work& work, const std::string& socket, const std::string& endpoint, const json& request) {
    const auto input = work.path / "request.json";
    {
        std::ofstream file(input);
        file << request.dump();
        if (!file) { throw std::runtime_error("Cannot write request"); }
    }
    fs::permissions(input, fs::perms::owner_read | fs::perms::owner_write);
    int response_pipe[2];
    if (pipe2(response_pipe, O_CLOEXEC) != 0) { throw std::runtime_error("Cannot create inference pipe"); }
    const auto pid = fork();
    if (pid == 0) {
        const auto null = open("/dev/null", O_WRONLY);
        if (null < 0) { _exit(127); }
        dup2(response_pipe[1], STDOUT_FILENO); dup2(null, STDERR_FILENO);
        close(response_pipe[0]); close(response_pipe[1]); close(null);
        const auto data = "@" + input.string(), url = "http://worker/" + endpoint;
        execlp("curl", "curl", "--silent", "--fail", "--noproxy", "*", "--max-time", "1800",
               "--unix-socket", socket.c_str(), "-H", "Content-Type: application/json",
               "--data-binary", data.c_str(), url.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(response_pipe[1]);
    if (pid < 0) { close(response_pipe[0]); throw std::runtime_error("Cannot start inference"); }
    std::string response;
    char buffer[4096];
    bool valid = true;
    while (true) {
        const auto count = ::read(response_pipe[0], buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) { continue; }
        if (count <= 0) { valid = count == 0; break; }
        response.append(buffer, static_cast<std::size_t>(count));
        if (response.size() > 64 * 1024 * 1024) { valid = false; kill(pid, SIGKILL); break; }
    }
    close(response_pipe[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) { if (errno != EINTR) { throw std::runtime_error("Inference lost"); } }
    if (!valid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) { throw std::runtime_error("Inference unavailable"); }
    return json::parse(response);
}
json local_reference_features(const Work& work,const fs::path& executable,const fs::path& audio,const fs::path& models,const json& plan,const std::string& cancel) {
    const auto wav=work.path/"reference-audio.wav",request=work.path/"reference-ranges.json";
    {std::ofstream output(request);output<<plan.dump();}fs::permissions(request,fs::perms::owner_read|fs::perms::owner_write);
    const auto ffmpeg = sister_media::MediaCapabilityManager::executable("ffmpeg");
    auto pid=fork();
    if(pid==0){const auto fd=open("/dev/null",O_WRONLY);dup2(fd,STDOUT_FILENO);dup2(fd,STDERR_FILENO);execl(ffmpeg.c_str(),"ffmpeg","-v","error","-nostdin","-i",audio.c_str(),"-map","0:a:0","-ac","1","-ar","16000","-c:a","pcm_s16le",wav.c_str(),static_cast<char*>(nullptr));_exit(127);}
    if(pid<0)throw std::runtime_error("Cannot normalize references");
    int state=0;while(waitpid(pid,&state,0)<0)if(errno!=EINTR)throw std::runtime_error("Normalization lost");
    if(!WIFEXITED(state)||WEXITSTATUS(state)!=0)throw std::runtime_error("Normalization failed");
    fs::permissions(wav,fs::perms::owner_read|fs::perms::owner_write);
    int descriptors[2];if(pipe2(descriptors,O_CLOEXEC)!=0)throw std::runtime_error("Cannot open feature pipe");
    pid=fork();
    if(pid==0){const auto fd=open("/dev/null",O_WRONLY);dup2(descriptors[1],STDOUT_FILENO);dup2(fd,STDERR_FILENO);close(descriptors[0]);close(descriptors[1]);const auto model=(models/"identity-campplus.onnx").string();execl(executable.c_str(),executable.c_str(),wav.c_str(),model.c_str(),request.c_str(),cancel.c_str(),static_cast<char*>(nullptr));_exit(127);}
    close(descriptors[1]);if(pid<0){close(descriptors[0]);throw std::runtime_error("Cannot start reference inference");}
    std::string output;char buffer[8192];bool valid=true;
    while(true){const auto count=::read(descriptors[0],buffer,sizeof(buffer));if(count<0&&errno==EINTR)continue;if(count<=0){valid=count==0;break;}output.append(buffer,static_cast<std::size_t>(count));if(output.size()>64*1048576){valid=false;kill(pid,SIGKILL);break;}}
    close(descriptors[0]);while(waitpid(pid,&state,0)<0)if(errno!=EINTR)throw std::runtime_error("Reference inference lost");
    if(!valid||!WIFEXITED(state)||WEXITSTATUS(state)!=0)throw std::runtime_error("Reference inference failed");
    return json::parse(output);
}
json native_diarization(const Work& work, const fs::path& binary, const fs::path& audio, const fs::path& models,
                       unsigned expected, const std::string& cancel) {
    const auto wav = work.path / "diarization.wav";
    const auto ffmpeg = sister_media::MediaCapabilityManager::executable("ffmpeg");
    auto pid = fork();
    if (pid == 0) {
        const auto null=open("/dev/null",O_WRONLY); dup2(null,STDOUT_FILENO);dup2(null,STDERR_FILENO);
        execl(ffmpeg.c_str(),"ffmpeg","-v","error","-nostdin","-i",audio.c_str(),"-map","0:a:0","-ac","1","-ar","16000","-c:a","pcm_s16le",wav.c_str(),static_cast<char*>(nullptr));_exit(127);
    }
    if(pid<0)throw std::runtime_error("Cannot normalize diarization audio");
    int status=0;while(waitpid(pid,&status,0)<0)if(errno!=EINTR)throw std::runtime_error("Normalization lost");
    if(!WIFEXITED(status)||WEXITSTATUS(status)!=0)throw std::runtime_error("Normalization failed");
    fs::permissions(wav,fs::perms::owner_read|fs::perms::owner_write);
    if(!cancel.empty()&&fs::exists(cancel))throw std::runtime_error("Cancelled");
    const auto output=work.path/"turns.json";
    const auto count=std::to_string(expected);
    pid=fork();
    if(pid==0) {
        const auto fd=open(output.c_str(),O_CREAT|O_EXCL|O_WRONLY,0600),null=open("/dev/null",O_WRONLY);
        if(fd<0||null<0)_exit(127);
        dup2(fd,STDOUT_FILENO);dup2(null,STDERR_FILENO);
        execl(binary.c_str(),binary.c_str(),wav.c_str(),models.c_str(),count.c_str(),cancel.c_str(),static_cast<char*>(nullptr));_exit(127);
    }
    if(pid<0)throw std::runtime_error("Cannot start native diarization");
    while(waitpid(pid,&status,0)<0)if(errno!=EINTR)throw std::runtime_error("Diarization lost");
    if(!WIFEXITED(status)||WEXITSTATUS(status)!=0)throw std::runtime_error("Diarization failed");
    std::ifstream input(output);return json::parse(read(input,16*1048576));
}
}
int main(int argc, char** argv) {
    try {
        const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
        if (argc != 5 || !std::regex_match(argv[2], uuid)) { throw std::runtime_error("Invalid arguments"); }
        const auto root = fs::canonical(argv[1]), owner = fs::canonical(root / argv[2]);
        if (owner.parent_path() != root) { throw std::runtime_error("Invalid owner"); }
        const auto request = json::parse(read(std::cin, 32768));
        fs::path audio, source_job;
        json asr;
        const auto source_id = request.value("source_job_id",std::string{});
        if (!source_id.empty()) {
            if(!std::regex_match(source_id,uuid))throw std::runtime_error("Invalid source job");
            const auto jobs_owner=fs::canonical(fs::path(request.at("jobs_root").get<std::string>())/argv[2]);
            source_job=fs::canonical(jobs_owner/source_id);
            if(source_job.parent_path()!=jobs_owner)throw std::runtime_error("Invalid source scope");
            std::ifstream state(source_job/"state");if(read(state,32)!="completed")throw std::runtime_error("Source not completed");
            audio=fs::canonical(source_job/"audio.wav");
            const auto report=fs::canonical(source_job/"result.json");
            if(audio.parent_path()!=source_job||report.parent_path()!=source_job)throw std::runtime_error("Invalid source files");
            std::ifstream input(report);asr=json::parse(read(input,16*1048576));
            if(fs::is_symlink(source_job/"review.json"))throw std::runtime_error("Invalid review scope");
            if(request.value("identify_references",false)&&fs::is_regular_file(source_job/"review.json")) {
                std::ifstream saved(source_job/"review.json");sister_audio::apply_review(asr,json::parse(read(saved,2*1048576)));
            }
            asr["source_job_id"]=source_id;asr["transcription_reused"]=true;
        } else {
            audio=fs::canonical(request.at("audio_path").get<std::string>());
            if(audio.parent_path()!=owner)throw std::runtime_error("Invalid audio scope");
        }
        if(request.value("identify_references",false)) {
            if(source_job.empty())throw std::runtime_error("Saved source required");
            const auto refs=asr.at("speaker_analysis").value("confirmed_references",json::array());
            if(refs.empty()||refs.size()>60)throw std::runtime_error("Confirmed references required");
            Work work(owner);const auto plan=sister_audio::reference_windows(asr,refs);
            const auto executable=fs::canonical(argv[0]).parent_path()/"sister_voice_reference_features";
            const auto features=local_reference_features(work,executable,audio,fs::path(request.at("diarization_models").get<std::string>()),plan,request.value("cancel_file",std::string{}));
            auto result=sister_audio::identify_references(asr,refs,plan,features);
            result["review_version"]=0;
            result["srt"]=sister_audio::speaker_srt(result["speaker_analysis"]);
            std::cout<<result.dump()<<'\n';return 0;
        }
        const auto& profiles = request.at("profiles");
        if (!profiles.is_array() || (profiles.empty() && !request.value("diarize", false)) || profiles.size() > 12) { throw std::runtime_error("Invalid profiles"); }
        json references = json::array();
        for (const auto& profile : profiles) {
            if (!std::regex_match(profile.at("profile_id").get<std::string>(), uuid)) { throw std::runtime_error("Invalid profile"); }
            const auto reference = fs::canonical(profile.at("audio_path").get<std::string>());
            bool scoped = reference.parent_path() == owner || reference.parent_path() == root;
            if (!scoped && fs::is_directory(argv[4])) {
                const auto legacy = fs::canonical(argv[4]);
                scoped = reference.parent_path() == legacy || reference.parent_path() == legacy / argv[2];
            }
            if (!scoped) { throw std::runtime_error("Invalid reference scope"); }
            references.push_back(reference.string());
        }
        Work work(owner);
        if(request.value("diarize",false)) {
            const auto binary=fs::canonical(argv[0]).parent_path()/"sister_voice_neural_diarization";
            const auto model=fs::path(request.at("diarization_models").get<std::string>()).parent_path()/"nemotron-diarization/model.gguf";
            if(access(binary.c_str(),X_OK)!=0 || !fs::is_regular_file(model))
                throw std::runtime_error("Install native neural diarization before transcription");
            if(request.value("expected_speakers",0u)>8)throw std::runtime_error("Native model supports up to eight speakers");
        }
        if(asr.is_null())asr = infer(work, argv[3], "transcribe", {{"audio_path", audio.string()},
            {"language", request.value("language", "portuguese")}, {"word_timestamps", true}, {"cancel_file", request.value("cancel_file", std::string{})}});
        const auto cancel = request.value("cancel_file", std::string{});
        if (!cancel.empty() && fs::exists(cancel)) { throw std::runtime_error("Cancelled"); }
        json separated;
        json windows;
        if(request.value("diarize",false)) {
            const auto binary=fs::canonical(argv[0]).parent_path()/"sister_voice_neural_diarization";
            const auto models=fs::path(request.at("diarization_models").get<std::string>()).parent_path()/"nemotron-diarization/model.gguf";
            const auto expected=request.value("expected_speakers",0u);
            if(expected>8)throw std::runtime_error("Invalid expected count");
            json turns;
            const auto cached=source_job/("turns-"+std::to_string(expected)+"-nemotron3-0.3.0.json");
            if(!source_job.empty()&&fs::is_regular_file(cached)&&!fs::is_symlink(cached)) {
                std::ifstream input(cached);turns=json::parse(read(input,16*1048576));
                if(turns.value("runtime_version",std::string{})!="nemo-speech-0.3.0" || turns.value("method",std::string{})!="nemotron3_native_v1" || turns.value("expected_speakers",0u)!=expected)
                    throw std::runtime_error("Incompatible cached speaker turns");
            } else turns=native_diarization(work,binary,audio,models,expected,cancel);
            separated=sister_audio::align_speaker_turns(asr,turns);windows=separated["segments"];
        } else windows=sister_audio::speaker_windows(asr);
        json feature_request = {{"audio_path", audio.string()}, {"references", references}, {"cancel_file", cancel}, {"windows", json::array()}};
        for (const auto& window : windows) {
            feature_request["windows"].push_back({{"start_seconds", window["start_seconds"]}, {"end_seconds", window["end_seconds"]}});
        }
        json features;
        try {
            if(profiles.empty())throw std::runtime_error("Reference matching not requested");
            features = infer(work, argv[3], "speaker-features", feature_request);
        }
        catch (const std::exception&) {
            features = {{"references", json::array()}, {"windows", json::array()}};
            for (std::size_t i = 0; i < profiles.size(); ++i) { features["references"].push_back({{"available", false}}); }
            for (std::size_t i = 0; i < windows.size(); ++i) { features["windows"].push_back({{"available", false}}); }
            features["unavailable"] = true;
        }
        asr["speaker_analysis"] = sister_audio::match_speakers(windows, features, profiles);
        if (request.value("diarize", false)) {
            asr["speaker_analysis"]["diarization"] = separated["diarization"];
        }
        asr["srt"] = sister_audio::speaker_srt(asr["speaker_analysis"]);
        std::cout << asr.dump() << '\n';
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Cannot transcribe with speaker suggestions\n";
        return 1;
    }
}
