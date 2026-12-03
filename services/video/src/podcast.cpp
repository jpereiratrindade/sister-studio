#include "sister_media/capabilities.hpp"
#include "sister_video/podcast.hpp"
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace sister_video {
namespace {
std::string number(double value) { std::ostringstream out; out << std::fixed << std::setprecision(6) << value; return out.str(); }
std::vector<std::string> ffmpeg() { return {"ffmpeg", "-hide_banner", "-nostdin", "-y", "-threads", "1", "-filter_threads", "1", "-filter_complex_threads", "1"}; }
}
nlohmann::json render_podcast(const std::vector<PodcastClip>& clips, const std::filesystem::path& work,
                    const std::filesystem::path& audio, double duration, const RenderCommand& run,
                    const std::function<bool(const std::vector<std::string>&)>& usable, const nlohmann::json& policy, const std::function<bool()>& cancelled) {
    (void)usable;
    sister_media::MediaCapabilityManager manager;
    const auto selection = manager.select(policy);
    struct EncodingFailure : std::runtime_error { using std::runtime_error::runtime_error; };
    const auto encode = [&](const auto& arguments, double seconds, const auto& phase) {
        try { run(arguments, seconds, phase); }
        catch (const std::exception& error) { if (cancelled()) throw; throw EncodingFailure(error.what()); }
    };
    try {
    std::vector<std::filesystem::path> parts;
    for (std::size_t index = 0; index < clips.size(); ++index) {
        const auto& clip = clips[index]; auto args = ffmpeg();
        const auto length = clip.duration + clip.pause;
        if (clip.video) args.insert(args.end(), {"-ss", number(clip.begin), "-t", number(clip.duration), "-i", clip.source.string()});
        else args.insert(args.end(), {"-f", "lavfi", "-i", "color=c=0x10283f:s=1280x720:r=30:d=" + number(length)});
        const auto file = work / ("video-" + std::to_string(index) + ".mp4"); parts.push_back(file);
        std::string filter = "setpts=PTS-STARTPTS,scale=1280:720:force_original_aspect_ratio=decrease,pad=1280:720:(ow-iw)/2:(oh-ih)/2:color=0x10283f,setsar=1,fps=30,format=yuv420p";
        // A neutral frame fills pauses rather than holding a participant's face.
        filter += ",tpad=stop_mode=add:color=0x10283f:stop_duration=" + number(clip.pause + 1.0 / 30);
        args.insert(args.end(), {"-map", "0:v:0", "-an", "-vf", filter, "-t", number(length), "-map_metadata", "-1", "-threads", "1"});
        args.push_back(file.string()); args = sister_media::MediaCapabilityManager::apply(std::move(args), selection);
        encode(args, length, "Preparando imagem do trecho " + std::to_string(index + 1));
    }
    auto args = ffmpeg();
    for (const auto& part : parts) args.insert(args.end(), {"-i", part.string()});
    args.insert(args.end(), {"-i", audio.string()});
    std::string graph = "[0:v]settb=AVTB,setpts=PTS-STARTPTS[v0];";
    double placement = clips[0].duration + clips[0].pause;
    for (std::size_t index = 1; index < clips.size(); ++index) {
        const auto previous = std::to_string(index - 1), current = std::to_string(index);
        graph += '[' + current + ":v]settb=AVTB,setpts=PTS-STARTPTS[p" + current + "];";
        if (clips[index - 1].overlap > 0) {
            graph += "[v" + previous + "][p" + current + "]xfade=transition=fade:duration=" + number(clips[index - 1].overlap) + ":offset=" + number(placement - clips[index - 1].overlap) + "[v" + current + "];";
            placement -= clips[index - 1].overlap;
        } else graph += "[v" + previous + "][p" + current + "]concat=n=2:v=1:a=0[v" + current + "];";
        placement += clips[index].duration + clips[index].pause;
    }
    graph.pop_back();
    args.insert(args.end(), {"-filter_complex", graph, "-map", "[v" + std::to_string(clips.size()-1) + "]", "-map", std::to_string(parts.size()) + ":a:0", "-t", number(duration), "-threads", "1", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k", "-map_metadata", "-1", "-movflags", "+faststart", (work / "podcast.mp4").string()});
    args = sister_media::MediaCapabilityManager::apply(std::move(args), selection);
    encode(args, duration, "Sincronizando vídeo com o áudio final");
    auto evidence = manager.provenance(selection);
    evidence["validation"] = manager.validate((work / "podcast.mp4").string(), selection.container, selection.codec);
    if (!evidence.at("validation").at("valid").get<bool>()) throw std::runtime_error("Final video validation failed");
    return evidence;
    } catch (const EncodingFailure& error) {
        auto retry = policy;
        if (!retry.contains("exclude")) retry["exclude"] = nlohmann::json::array();
        retry["exclude"].push_back(selection.encoder+"@"+selection.device);
        auto result = render_podcast(clips,work,audio,duration,run,usable,retry,cancelled);
        if (!result.contains("runtime_fallbacks")) result["runtime_fallbacks"] = nlohmann::json::array();
        result["runtime_fallbacks"].push_back({{"encoder",selection.encoder},{"device",selection.device},{"reason",error.what()}});
        return result;
    }
}
}
