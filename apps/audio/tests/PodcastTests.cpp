#include "sister_audio/podcast.hpp"
#include "sister_audio/audio.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <unistd.h>
using namespace sister_audio;
using json = nlohmann::json;
namespace fs = std::filesystem;
namespace {
void require(bool condition, const std::string& message) { if (!condition) { throw std::runtime_error(message); } }
std::string read(const fs::path& file) { std::ifstream stream(file, std::ios::binary); return {std::istreambuf_iterator<char>(stream), {}}; }
struct Browser {
    PodcastStudio& studio;
    std::string cookie;
    PodcastResponse call(const std::string& method, const std::string& path, const std::string& body = "") {
        auto result = studio.handle({method, "/api/podcast" + path, body, {{"host", "localhost"}, {"origin", "http://localhost"}, {"cookie", cookie}, {"x-audio-name", "fala.wav"}}});
        if (cookie.empty() && result.headers.find("Set-Cookie: ") == 0) { cookie = result.headers.substr(12, result.headers.find(';') - 12); }
        return result;
    }
    json good(const std::string& method, const std::string& path, const std::string& body = "") {
        auto result = call(method, path, body); require(result.status < 400, result.body); return json::parse(result.body);
    }
    json wait(const std::string& job) {
        for (int i = 0; i < 400; ++i) {
            auto state = good("GET", "/jobs/" + job);
            if (state["status"] == "completed" || state["status"] == "cancelled" || state["status"] == "failed") return state;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        throw std::runtime_error("Render timed out");
    }
};
}
int main() {
    const auto root = fs::path(PODCAST_TEST_ROOT) / ("podcast-" + std::to_string(getpid()));
    fs::create_directories(root);
    std::string saved_cookie, saved_job;
    try {
        PcmAudio audio; audio.sample_rate = 16000; audio.channels = 1; audio.samples.resize(48000);
        for (std::size_t i = 0; i < audio.samples.size(); ++i) { audio.samples[i] = static_cast<std::int16_t>(1500 * std::sin(2 * 3.141592653589793 * 440 * i / 16000)); }
        write_wav(root / "quiet.wav", audio); const auto quiet = read(root / "quiet.wav");
        audio.sample_rate = 24000; audio.channels = 2; audio.samples.resize(144000);
        for (std::size_t i = 0; i < audio.samples.size(); ++i) { audio.samples[i] = static_cast<std::int16_t>(15000 * std::sin(2 * 3.141592653589793 * 660 * (i / 2) / 24000)); }
        write_wav(root / "loud.wav", audio); const auto loud = read(root / "loud.wav");
        audio.samples.assign(144000, 0); write_wav(root / "silence.wav", audio);
        const std::string owner = "00000000-0000-4000-8000-000000000001";
        {
            PodcastStudio studio(root / "data", root / "repo", owner);
            Browser first{studio, ""}, second{studio, ""};
            require(first.call("GET", "/jobs").status == 401, "Session required");
            first.good("GET", "/session"); second.good("GET", "/session");
            require(first.cookie != second.cookie, "Independent sessions");
            require(studio.handle({"POST", "/api/podcast/jobs", "{}", {{"host","localhost"},{"origin","https://evil.invalid"},{"cookie",first.cookie}}}).status == 403, "Cross-site write denied");
            require(first.call("POST", "/assets/upload", "invalid audio").status == 400, "Probe validates content");
            auto a = first.good("POST", "/assets/upload", quiet), b = first.good("POST", "/assets/upload", loud);
            require(second.call("GET", "/assets/" + a["id"].get<std::string>() + "/audio").status == 404, "Asset isolation");
            json recipe{{"request_id","00000000-0000-4000-8000-000000000002"},{"title","Contribuições"},{"clips",json::array({
                {{"asset_id",a["id"]},{"participant","Ana"},{"in",0.25},{"out",2.75},{"pause_ms",300}},
                {{"asset_id",b["id"]},{"participant","Bruno"},{"in",0.5},{"out",2.5},{"transition","crossfade"},{"crossfade_ms",100}},
                {{"asset_id",a["id"]},{"in",0},{"out",2}}
            })}};
            auto job = first.good("POST", "/jobs", recipe.dump()); const auto job_id = job["id"].get<std::string>();
            require(first.good("POST", "/jobs", recipe.dump())["id"] == job_id, "Retry does not duplicate render");
            auto changed = recipe; changed["title"] = "Different"; require(first.call("POST", "/jobs", changed.dump()).status == 409, "Idempotency conflict");
            require(second.call("GET", "/jobs/" + job_id).status == 404, "Job isolation");
            require(first.call("DELETE", "/assets/" + a["id"].get<std::string>()).status == 409, "Original used by recipe protected");
            const auto state = first.wait(job_id); require(state["status"] == "completed", state.dump());
            const auto report = first.good("GET", "/jobs/" + job_id + "/report");
            require(std::abs(report["duration_seconds"].get<double>() - 6.7) < 0.02, "Cuts, pause and crossfade duration");
            require(report["true_peak_target_met"] == true && report["loudness_target_met"] == true, "WAV loudness and peak independently verified");
            require(report["contributions"][1]["before"]["integrated_lufs"].get<double>() - report["contributions"][0]["before"]["integrated_lufs"].get<double>() > 15, "Test signals have different levels");
            require(report["exports"][0] == "wav", "WAV master always available");
            for (const auto& format : report["exports"]) {
                require(fs::is_regular_file(first.call("GET", "/jobs/" + job_id + "/" + format.get<std::string>()).media), "Advertised export exists");
                if (format != "wav") { require(report["encoded_metrics"].contains(format.get<std::string>()), "Encoded export independently measured"); }
            }
            require(fs::is_regular_file(first.call("GET", "/jobs/" + job_id + "/wav").media), "Completed media available");
            require(read(root / "quiet.wav") == quiet && read(root / "loud.wav") == loud, "Original files unchanged");
            // A live voice worker keeps the podcast queued; cancellation still works.
            const auto voice = root / "repo/var/run/voice_jobs/test"; fs::create_directories(voice);
            std::ofstream(voice / "state") << "running"; std::ofstream(voice / "pid") << getpid();
            recipe["request_id"] = "00000000-0000-4000-8000-000000000003";
            auto queued = first.good("POST", "/jobs", recipe.dump()); const auto queued_id = queued["id"].get<std::string>();
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            require(first.good("GET", "/jobs/" + queued_id)["status"] == "queued", "Voice has priority");
            first.good("POST", "/jobs/" + queued_id + "/cancel", "{}");
            require(first.wait(queued_id)["status"] == "cancelled", "Queued cancellation"); fs::remove_all(voice);
            auto silent = first.good("POST", "/assets/upload", read(root / "silence.wav"));
            recipe["request_id"] = "00000000-0000-4000-8000-000000000004";
            recipe["clips"] = json::array({{{"asset_id",silent["id"]}},{{"asset_id",silent["id"]}}});
            const auto silent_id = first.good("POST", "/jobs", recipe.dump())["id"].get<std::string>();
            auto silent_state = first.wait(silent_id); require(silent_state["status"] == "completed", silent_state.dump());
            require(first.good("GET", "/jobs/" + silent_id + "/report")["loudness_target_met"].is_null(), "Silence is not an asserted quality score");
            first.good("DELETE", "/jobs/" + silent_id); first.good("DELETE", "/assets/" + silent["id"].get<std::string>());
            saved_cookie = first.cookie; saved_job = job_id;
        }
        {
            PodcastStudio restarted(root / "data", root / "repo", owner); Browser browser{restarted,saved_cookie};
            require(browser.good("GET", "/jobs/" + saved_job)["status"] == "completed", "Session and job recovered after restart");
        }
        fs::remove_all(root); std::cout << "Podcast integration tests passed\n"; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; fs::remove_all(root); return 1; }
}
