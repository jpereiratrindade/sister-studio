#include "sister/animation.hpp"
#include "sister_video/animation.hpp"

#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string read_stdin_bounded() {
    std::string body;
    char buf[4096];
    while (std::cin.read(buf, sizeof(buf)) || std::cin.gcount()) {
        body.append(buf, static_cast<std::size_t>(std::cin.gcount()));
        if (body.size() > 8 * 1024 * 1024) {
            throw sister::animation::AnimationError(413, "payload_too_large", "Corpo da requisição excede 8 MiB.");
        }
    }
    return body;
}

void write_atomic_json(const fs::path& path, const nlohmann::json& obj) {
    const auto data = obj.dump(2) + "\n";
    const auto tmp = path.string() + "." + std::to_string(getpid()) + ".tmp";
    const int fd = open(tmp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return;
    }
    std::size_t off = 0;
    while (off < data.size()) {
        const auto n = ::write(fd, data.data() + off, data.size() - off);
        if (n <= 0) {
            close(fd);
            std::error_code ec;
            fs::remove(tmp, ec);
            return;
        }
        off += static_cast<std::size_t>(n);
    }
    fsync(fd);
    close(fd);
    fs::rename(tmp, path);
}

struct ScopedWorkDir {
    fs::path path;
    ~ScopedWorkDir() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
};

std::string mime_for_asset_path(const fs::path& p) {
    const auto ext = p.extension().string();
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".wav") return "audio/wav";
    if (ext == ".ogg" || ext == ".oga") return "audio/ogg";
    return "application/octet-stream";
}

} // namespace

int main(int argc, char** argv) {
    fs::path active_job_file;
    fs::path active_cancel_file;
    nlohmann::json active_job;
    auto finish_job = [&](const nlohmann::json& result, bool failed) {
        if (active_job_file.empty()) return;
        const bool cancelled = result.value("cancelled", false);
        active_job["status"] = cancelled ? "cancelled" : failed ? "error" : "done";
        active_job["phase"] = failed ? result.value("error", "Falha na renderização.") : "Renderização concluída.";
        active_job["finished_at"] = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        active_job.erase("snapshot");
        if (failed) {
            active_job["error"] = result.value("error", "Falha na renderização.");
            active_job["code"] = result.value("code", "runtime_error");
        } else {
            active_job["report"] = result;
            active_job["progress"] = 1.0;
        }
        write_atomic_json(active_job_file, active_job);
        std::error_code ec;
        if (!active_cancel_file.empty()) fs::remove(active_cancel_file, ec);
    };
    try {
        if (argc < 2) {
            std::cout << nlohmann::json{{"error", "Uso: sister_animation <subcomando> ..."}, {"status", 400}}.dump()
                      << '\n';
            return 1;
        }
        const std::string cmd = argv[1];

        if (cmd == "jobs" || cmd == "job-create" || cmd == "job-cancel") {
            if (argc < 4) throw sister::animation::AnimationError(400, "missing_argument", "Informe workspace e proprietário.");
            nlohmann::json result;
            if (cmd == "jobs") result = sister::animation::animation_jobs(argv[2], argv[3]);
            else if (cmd == "job-create" && argc == 6)
                result = sister::animation::create_animation_job(argv[2], argv[3], argv[4], argv[5]);
            else if (cmd == "job-cancel" && argc == 5)
                result = sister::animation::cancel_animation_job(argv[2], argv[3], argv[4]);
            else throw sister::animation::AnimationError(400, "missing_argument", "Argumentos inválidos para trabalho.");
            std::cout << result.dump() << '\n';
            return 0;
        }

        if (cmd == "validate") {
            if (argc < 3) {
                throw sister::animation::AnimationError(400, "missing_argument", "Informe o caminho do pacote .sisvideo.");
            }
            const fs::path pkg = argv[2];
            const fs::path tmp_base =
                sister::animation::runtime_data_dir();
            fs::create_directories(tmp_base);
            std::string pattern = (tmp_base / "anim-val-XXXXXX").string();
            std::vector<char> buf(pattern.begin(), pattern.end());
            buf.push_back('\0');
            if (!mkdtemp(buf.data())) {
                throw sister::animation::AnimationError(503, "tmpdir_failed", "Falha ao criar staging de validação.");
            }
            ScopedWorkDir work{fs::path(buf.data())};

            const auto val = sister::animation::validate_sisvideo_archive(pkg, work.path, true);
            nlohmann::json assets = nlohmann::json::array();
            for (const auto& a : val.probed_assets) {
                assets.push_back({{"id", a.id},
                                  {"path", a.path},
                                  {"kind", a.kind},
                                  {"codec", a.codec},
                                  {"sha256", a.sha256},
                                  {"width", a.width},
                                  {"height", a.height},
                                  {"channels", a.channels},
                                  {"sample_rate", a.sample_rate},
                                  {"duration_seconds", a.duration_seconds}});
            }
            std::cout << nlohmann::json{{"ok", true},
                                        {"schema", val.manifest.schema},
                                        {"title", val.manifest.title},
                                        {"package_sha256", val.package_sha256},
                                        {"canonical_manifest_sha256", val.canonical_manifest_sha256},
                                        {"compressed_bytes", val.compressed_bytes},
                                        {"extracted_bytes", val.extracted_bytes},
                                        {"entry_count", val.entry_count},
                                        {"takes", val.manifest.takes.size()},
                                        {"total_frames", val.timeline.total_frames},
                                        {"fps", val.timeline.fps},
                                        {"duration_seconds", val.timeline.duration_seconds},
                                        {"assets", assets}}
                             .dump()
                      << '\n';
            return 0;
        }

        if (cmd == "import") {
            if (argc < 5) {
                throw sister::animation::AnimationError(400, "missing_argument",
                                                        "Uso: import <users_root> <owner_uuid> <package.sisvideo>");
            }
            const fs::path users_root = argv[2];
            const std::string owner = argv[3];
            const fs::path pkg = argv[4];
            std::string title_override;
            bool allow_duplicate = false;
            for (int i = 5; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--title" && i + 1 < argc) {
                    title_override = argv[++i];
                } else if (arg == "--allow-duplicate") {
                    allow_duplicate = true;
                }
            }
            const auto out =
                sister::animation::import_sisvideo_package(users_root, owner, pkg, title_override, allow_duplicate);
            std::cout << out.dump() << '\n';
            return 0;
        }

        if (cmd == "inspect") {
            if (argc < 5) {
                throw sister::animation::AnimationError(400, "missing_argument",
                                                        "Uso: inspect <users_root> <owner_uuid> <project_id>");
            }
            std::cout << sister::animation::inspect_animation_project(argv[2], argv[3], argv[4]).dump() << '\n';
            return 0;
        }

        if (cmd == "update") {
            if (argc < 5) {
                throw sister::animation::AnimationError(400, "missing_argument",
                                                        "Uso: update <users_root> <owner_uuid> <project_id>");
            }
            const auto body = read_stdin_bounded();
            const auto payload = body.empty() ? nlohmann::json::object() : nlohmann::json::parse(body);
            std::cout << sister::animation::update_animation_project(argv[2], argv[3], argv[4], payload).dump() << '\n';
            return 0;
        }

        if (cmd == "asset-path") {
            if (argc < 6) {
                throw sister::animation::AnimationError(400, "missing_argument",
                                                        "Uso: asset-path <users_root> <owner_uuid> <project_id> <asset_id>");
            }
            const auto path = sister::animation::resolve_animation_asset_path(argv[2], argv[3], argv[4], argv[5]);
            std::cout << nlohmann::json{{"path", path.string()}, {"mime", mime_for_asset_path(path)}}.dump() << '\n';
            return 0;
        }

        if (cmd == "render") {
            if (argc < 5) {
                throw sister::animation::AnimationError(
                    400, "missing_argument",
                    "Uso: render <users_root> <owner_uuid> <project_id> --mode <preview|final>");
            }
            const fs::path users_root = argv[2];
            const std::string owner = argv[3];
            const std::string project_id = argv[4];
            std::string mode_str = "final";
            fs::path job_file;
            fs::path cancel_file;
            nlohmann::json policy_override = nlohmann::json::object();

            for (int i = 5; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--mode" && i + 1 < argc) {
                    mode_str = argv[++i];
                } else if (arg == "--job-file" && i + 1 < argc) {
                    job_file = argv[++i];
                } else if (arg == "--cancel-file" && i + 1 < argc) {
                    cancel_file = argv[++i];
                } else if (arg == "--codec" && i + 1 < argc) {
                    policy_override["codec"] = argv[++i];
                } else if (arg == "--acceleration" && i + 1 < argc) {
                    policy_override["acceleration"] = argv[++i];
                }
            }
            if (mode_str != "preview" && mode_str != "final") {
                throw sister::animation::AnimationError(400, "invalid_mode", "Modo inválido: use preview ou final.");
            }

            nlohmann::json inspected;
            if (!job_file.empty() && fs::is_regular_file(job_file)) {
                std::ifstream state_input(job_file);
                state_input >> active_job;
                if (active_job.value("project_id", "") != project_id || active_job.value("mode", "") != mode_str)
                    throw sister::animation::AnimationError(400, "invalid_job", "Trabalho incompatível com projeto.");
                active_job_file = job_file;
                active_cancel_file = cancel_file;
                active_job["pid"] = getpid();
                inspected = active_job.at("snapshot");
                write_atomic_json(job_file, active_job);
            } else {
                inspected = sister::animation::inspect_animation_project(users_root, owner, project_id);
                if (!job_file.empty()) {
                    active_job_file = job_file;
                    active_cancel_file = cancel_file;
                    active_job = {{"project_id", project_id}, {"mode", mode_str}, {"status", "running"}, {"pid", getpid()}};
                }
            }
            const auto project_dir = fs::canonical(users_root) / owner / "projects" / project_id;
            const auto anim_dir = project_dir / "animation";
            const auto work_dir = anim_dir / "work" / ("job-" + std::to_string(getpid()));
            fs::create_directories(work_dir);
            fs::permissions(work_dir, fs::perms::owner_all);
            ScopedWorkDir scoped_work{work_dir};

            // Immutable snapshot of manifest and record revision for the job.
            const auto manifest = sister::animation::parse_and_validate_manifest(inspected.at("manifest"));
            const auto timeline = sister::animation::compile_timeline(manifest);
            const auto mode =
                (mode_str == "preview") ? sister::animation::RenderMode::Preview : sister::animation::RenderMode::Final;
            const auto plan = sister::animation::build_render_plan(manifest, timeline, mode, policy_override);
            write_atomic_json(work_dir / "snapshot.manifest.json", inspected.at("manifest"));

            const auto outputs_dir = anim_dir / "outputs";
            const fs::path output_mp4 = outputs_dir / (mode_str == "preview" ? "preview.mp4" : "final.mp4");
            const fs::path report_path = outputs_dir / (mode_str == "preview" ? "preview.report.json" : "final.report.json");

            const int revision = inspected.at("record").value("revision", 1);

            sister_video::AnimationRenderCallbacks cb;
            cb.cancelled = [&]() -> bool {
                return !cancel_file.empty() && fs::exists(cancel_file);
            };
            cb.progress = [&](int cur, int total, const std::string& phase) {
                if (!job_file.empty()) {
                    active_job["current_frame"] = cur;
                    active_job["total_frames"] = total;
                    active_job["progress"] = total > 0 ? static_cast<double>(cur) / total : 0.0;
                    active_job["phase"] = phase;
                    write_atomic_json(job_file, active_job);
                }
            };

            auto report = sister_video::render_animation(manifest, timeline, plan, anim_dir / "assets", work_dir,
                                                         output_mp4, cb);
            report["project_id"] = project_id;
            report["revision"] = revision;
            report["package_sha256"] = inspected.at("record").value("package_sha256", "");
            report["canonical_manifest_sha256"] = sister::animation::sha256_bytes(
                sister::animation::serialize_manifest(manifest).dump());
            write_atomic_json(report_path, report);
            finish_job(report, false);
            std::cout << report.dump() << '\n';
            return 0;
        }

        if (cmd == "render-package") {
            if (argc < 4) {
                throw sister::animation::AnimationError(400, "missing_argument",
                                                        "Uso: render-package <package.sisvideo> <output.mp4>");
            }
            const fs::path pkg = argv[2];
            const fs::path output_mp4 = fs::absolute(argv[3]);
            std::string mode_str = "final";
            fs::path report_path;
            nlohmann::json policy_override = nlohmann::json::object();

            for (int i = 4; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--mode" && i + 1 < argc) {
                    mode_str = argv[++i];
                } else if (arg == "--report" && i + 1 < argc) {
                    report_path = argv[++i];
                } else if (arg == "--codec" && i + 1 < argc) {
                    policy_override["codec"] = argv[++i];
                } else if (arg == "--acceleration" && i + 1 < argc) {
                    policy_override["acceleration"] = argv[++i];
                }
            }
            if (mode_str != "preview" && mode_str != "final") {
                throw sister::animation::AnimationError(400, "invalid_mode", "Modo inválido: use preview ou final.");
            }

            const fs::path tmp_base =
                sister::animation::runtime_data_dir();
            fs::create_directories(tmp_base);
            std::string pattern = (tmp_base / "anim-pkg-XXXXXX").string();
            std::vector<char> buf(pattern.begin(), pattern.end());
            buf.push_back('\0');
            if (!mkdtemp(buf.data())) {
                throw sister::animation::AnimationError(503, "tmpdir_failed", "Falha ao criar staging de render.");
            }
            ScopedWorkDir scoped_work{fs::path(buf.data())};
            const fs::path assets_dir = scoped_work.path / "assets";
            const fs::path work_dir = scoped_work.path / "work";
            fs::create_directories(assets_dir);
            fs::create_directories(work_dir);

            const auto val = sister::animation::validate_sisvideo_archive(pkg, assets_dir, true);
            const auto mode =
                (mode_str == "preview") ? sister::animation::RenderMode::Preview : sister::animation::RenderMode::Final;
            const auto plan = sister::animation::build_render_plan(val.manifest, val.timeline, mode, policy_override);
            auto report = sister_video::render_animation(val.manifest, val.timeline, plan, assets_dir, work_dir,
                                                         output_mp4);
            report["package_sha256"] = val.package_sha256;
            report["canonical_manifest_sha256"] = val.canonical_manifest_sha256;
            if (!report_path.empty()) {
                fs::create_directories(fs::absolute(report_path).parent_path());
                write_atomic_json(report_path, report);
            }
            std::cout << report.dump() << '\n';
            return 0;
        }

        throw sister::animation::AnimationError(400, "unknown_command", "Subcomando desconhecido: " + cmd);
    } catch (const sister::animation::AnimationError& err) {
        nlohmann::json out = {{"error", err.what()}, {"status", err.status}, {"code", err.code}};
        if (err.code == "cancelled") {
            out["cancelled"] = true;
        }
        if (err.extra.is_object()) {
            for (const auto& [k, v] : err.extra.items()) {
                out[k] = v;
            }
        }
        finish_job(out, true);
        std::cout << out.dump() << '\n';
        return 1;
    } catch (const std::exception& err) {
        const std::string msg = err.what();
        const bool media_unavailable = msg.find("MEDIA_CAPABILITY_UNAVAILABLE") != std::string::npos;
        const nlohmann::json failure = {{"error", msg}, {"code", "runtime_error"}};
        finish_job(failure, true);
        std::cout << nlohmann::json{{"error", msg},
                                    {"status", media_unavailable ? 503 : 400},
                                    {"code", media_unavailable ? "media_capability_unavailable" : "runtime_error"}}
                         .dump()
                  << '\n';
        return media_unavailable ? 77 : 1;
    }
}
