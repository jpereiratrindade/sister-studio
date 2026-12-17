// Owner-scoped video & animation project catalog. Domain/persistence policy stays in C++20.
#include <algorithm>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <regex>
#include <stdexcept>
#include <string>
#include <sys/file.h>
#include <unistd.h>
#include <vector>

using nlohmann::json;
namespace fs = std::filesystem;

namespace {

struct Error : std::runtime_error {
    int code;
    Error(int c, const char* text) : std::runtime_error(text), code(c) {}
};

long long now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string read_text(const fs::path& p) {
    std::ifstream in(p);
    return {std::istreambuf_iterator<char>(in), {}};
}

void write_atomic(const fs::path& path, const std::string& data) {
    const auto temporary = path.string() + "." + std::to_string(getpid()) + ".tmp";
    const int fd = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw Error(503, "Não foi possível criar o registro.");
    }
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto n = ::write(fd, data.data() + offset, data.size() - offset);
        if (n <= 0) {
            close(fd);
            fs::remove(temporary);
            throw Error(503, "Não foi possível salvar o registro.");
        }
        offset += static_cast<std::size_t>(n);
    }
    const int synced = fsync(fd);
    close(fd);
    if (synced != 0) {
        fs::remove(temporary);
        throw Error(503, "Não foi possível salvar o registro.");
    }
    fs::rename(temporary, path);
}

bool valid_id(const std::string& v) {
    return std::regex_match(v, std::regex("[0-9a-f]{32}"));
}

std::string random_id() {
    unsigned char bytes[16];
    std::ifstream random("/dev/urandom", std::ios::binary);
    random.read(reinterpret_cast<char*>(bytes), sizeof(bytes));
    if (!random) {
        throw Error(503, "Identificador indisponível.");
    }
    const char* hex = "0123456789abcdef";
    std::string result;
    for (auto b : bytes) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

std::string validate_title(const json& input) {
    const auto v = input.at("title").get<std::string>();
    const auto chars = std::count_if(v.begin(), v.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
    if (v.empty() || chars > 160 || v.size() > 640 ||
        std::any_of(v.begin(), v.end(), [](unsigned char c) { return c < 32; }) ||
        v.find_first_not_of(' ') == std::string::npos) {
        throw Error(400, "Informe um nome de até 160 caracteres.");
    }
    return v;
}

fs::path resolve_folder(const fs::path& owner, const std::string& value) {
    if (value == "legacy") {
        return owner;
    }
    if (!valid_id(value)) {
        throw Error(404, "Projeto não encontrado.");
    }
    const auto p = owner / "projects" / value;
    if (fs::is_symlink(p) || !fs::is_directory(p)) {
        throw Error(404, "Projeto não encontrado.");
    }
    return p;
}

json metadata(const fs::path& p, const std::string& key) {
    json value;
    if (fs::is_symlink(p / "record.json") || fs::is_symlink(p / "project.json")) {
        throw Error(400, "Registro inválido.");
    }
    if (fs::is_regular_file(p / "record.json")) {
        value = json::parse(read_text(p / "record.json"));
    } else {
        value = {{"id", key}, {"title", "Projeto original"}, {"created_at", 0}, {"updated_at", 0}, {"version", 0}};
    }
    const std::string kind = value.value("kind", "video");
    value["kind"] = kind;

    if (kind == "animation") {
        const auto anim = p / "animation";
        const auto manifest_path = anim / "manifest.json";
        if (fs::is_symlink(anim) || fs::is_symlink(manifest_path) || !fs::is_regular_file(manifest_path)) {
            throw Error(400, "Manifesto de animação inválido.");
        }
        const auto manifest = json::parse(read_text(manifest_path));
        const auto takes = manifest.value("takes", json::array());
        int total_frames = 0;
        for (const auto& take : takes) {
            total_frames += take.value("frames", 0);
        }
        const auto fmt = manifest.value("format", json::object());
        value["scenes"] = 0;
        value["takes"] = takes.size();
        value["total_frames"] = total_frames;
        value["fps"] = fmt.value("fps", 24);
        value["width"] = fmt.value("width", 960);
        value["height"] = fmt.value("height", 540);
        value["revision"] = value.value("revision", 1);
        value["package_sha256"] = value.value("package_sha256", "");
        const auto outputs = anim / "outputs";
        const bool preview_ready =
            !fs::is_symlink(outputs) && !fs::is_symlink(outputs / "preview.mp4") &&
            fs::is_regular_file(outputs / "preview.mp4");
        const bool final_ready =
            !fs::is_symlink(outputs) && !fs::is_symlink(outputs / "final.mp4") &&
            fs::is_regular_file(outputs / "final.mp4");
        value["preview_ready"] = preview_ready;
        value["video_ready"] = final_ready;
        return value;
    }

    const auto project = json::parse(read_text(p / "project.json"));
    value["scenes"] = project.value("scenes", json::array()).size();
    value["video_ready"] = fs::is_regular_file(p / "output/prototipo_reconhecimento.mp4");
    return value;
}

void copy_assets(const fs::path& from, const fs::path& to) {
    std::uintmax_t total = 0;
    unsigned count = 0;
    if (!fs::is_directory(from)) {
        return;
    }
    for (const auto& item : fs::recursive_directory_iterator(from)) {
        if (item.is_symlink()) {
            throw Error(400, "Mídia inválida no projeto.");
        }
        const auto dest = to / fs::relative(item.path(), from);
        if (item.is_directory()) {
            fs::create_directories(dest);
            continue;
        }
        if (!item.is_regular_file()) {
            throw Error(400, "Mídia inválida no projeto.");
        }
        total += item.file_size();
        if (total > 2ULL * 1024 * 1024 * 1024 || ++count > 2000) {
            throw Error(413, "O projeto excede o limite de cópia de mídia.");
        }
        fs::create_directories(dest.parent_path());
        fs::copy_file(item.path(), dest);
        fs::permissions(dest, fs::perms::owner_read | fs::perms::owner_write);
    }
}

struct Lock {
    int fd;
    explicit Lock(const fs::path& p) : fd(open(p.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600)) {
        if (fd < 0 || flock(fd, LOCK_EX) != 0) {
            if (fd >= 0) {
                close(fd);
            }
            throw Error(503, "Catálogo ocupado.");
        }
    }
    ~Lock() {
        if (fd >= 0) {
            close(fd);
        }
    }
};

} // namespace

int main(int argc, char** argv) {
    fs::path partial;
    try {
        if (argc < 4 ||
            !std::regex_match(argv[2], std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"))) {
            throw Error(400, "Proprietário inválido.");
        }
        const auto root = fs::canonical(argv[1]);
        const auto owner = root / argv[2];
        if (fs::is_symlink(owner) || !fs::is_directory(owner)) {
            throw Error(404, "Workspace não encontrado.");
        }
        const Lock lock(owner / ".records.lock");
        const std::string action = argv[3];
        auto active = read_text(owner / ".active-project");
        if (active.empty()) {
            active = "legacy";
        }
        if (fs::is_symlink(owner / ".active-project") || fs::is_symlink(owner / "projects")) {
            throw Error(400, "Catálogo inválido.");
        }
        if (action == "resolve") {
            const std::string selected = argc >= 5 ? argv[4] : active;
            const auto target = resolve_folder(owner, selected);
            const auto meta = metadata(target, selected);
            std::cout << json{{"workspace", target.string()}, {"id", selected}, {"kind", meta.value("kind", "video")}}.dump()
                      << '\n';
            return 0;
        }
        if (action == "list") {
            json records = json::array();
            records.push_back(metadata(owner, "legacy"));
            if (fs::is_directory(owner / "projects")) {
                for (const auto& item : fs::directory_iterator(owner / "projects")) {
                    if (!item.is_symlink() && item.is_directory() && valid_id(item.path().filename().string())) {
                        records.push_back(metadata(item.path(), item.path().filename().string()));
                    }
                }
            }
            std::cout << json{{"records", records}, {"active_id", active}}.dump() << '\n';
            return 0;
        }
        std::string body;
        char buffer[4096];
        while (std::cin.read(buffer, sizeof(buffer)) || std::cin.gcount()) {
            body.append(buffer, static_cast<std::size_t>(std::cin.gcount()));
            if (body.size() > 2 * 1048576) {
                throw Error(413, "Pedido muito grande.");
            }
        }
        const auto input = body.empty() ? json::object() : json::parse(body);
        const std::string key = argc >= 5 ? argv[4] : active;
        if (action == "create" || action == "duplicate") {
            fs::create_directories(owner / "projects");
            unsigned count = 0;
            for (const auto& item : fs::directory_iterator(owner / "projects")) {
                if (item.is_directory() && valid_id(item.path().filename().string())) {
                    ++count;
                }
            }
            if (count >= 200) {
                throw Error(409, "Limite de 200 projetos atingido.");
            }
            const auto next = random_id();
            const auto dest = owner / "projects" / next;
            const auto staging = owner / "projects" / (".pending-" + next);
            partial = staging;
            fs::create_directories(staging);
            fs::permissions(staging, fs::perms::owner_all);

            if (action == "duplicate") {
                const auto source = resolve_folder(owner, key);
                const auto source_meta = metadata(source, key);
                const std::string kind = source_meta.value("kind", "video");
                const auto name = validate_title(input);
                if (kind == "animation") {
                    const auto src_anim = source / "animation";
                    if (fs::is_symlink(src_anim) || fs::is_symlink(src_anim / "manifest.json") ||
                        fs::is_symlink(src_anim / "provenance.json") || fs::is_symlink(src_anim / "source") ||
                        fs::is_symlink(src_anim / "assets")) {
                        throw Error(400, "Projeto inválido.");
                    }
                    const auto dst_anim = staging / "animation";
                    fs::create_directories(dst_anim / "source");
                    fs::create_directories(dst_anim / "assets");
                    fs::create_directories(dst_anim / "work");
                    fs::create_directories(dst_anim / "outputs");
                    fs::permissions(dst_anim, fs::perms::owner_all);
                    fs::permissions(dst_anim / "source", fs::perms::owner_all);
                    fs::permissions(dst_anim / "assets", fs::perms::owner_all);
                    fs::permissions(dst_anim / "work", fs::perms::owner_all);
                    fs::permissions(dst_anim / "outputs", fs::perms::owner_all);
                    copy_assets(src_anim / "assets", dst_anim / "assets");
                    copy_assets(src_anim / "source", dst_anim / "source");
                    auto manifest = json::parse(read_text(src_anim / "manifest.json"));
                    manifest["title"] = name;
                    write_atomic(dst_anim / "manifest.json", manifest.dump(2) + "\n");
                    if (fs::is_regular_file(src_anim / "provenance.json")) {
                        fs::copy_file(src_anim / "provenance.json", dst_anim / "provenance.json");
                        fs::permissions(dst_anim / "provenance.json",
                                        fs::perms::owner_read | fs::perms::owner_write);
                    }
                    const auto ts = now();
                    const json record = {
                        {"id", next},
                        {"kind", "animation"},
                        {"title", name},
                        {"created_at", ts},
                        {"updated_at", ts},
                        {"version", 1},
                        {"revision", 1},
                        {"package_sha256", source_meta.value("package_sha256", "")},
                    };
                    write_atomic(staging / "record.json", record.dump());
                    fs::rename(staging, dest);
                    partial.clear();
                    std::cout << metadata(dest, next).dump() << '\n';
                    return 0;
                }
            }

            fs::create_directories(staging / "assets");
            fs::create_directories(staging / "output");
            json project = {{"project", "novo_projeto"},
                            {"format", {{"width", 1920}, {"height", 1080}, {"fps", 30}}},
                            {"transition", {{"type", "fade"}, {"duration", 0.8}}},
                            {"audio", json::object()},
                            {"subtitles", {{"enabled", true}, {"font_size", 38}, {"alignment", 2}}},
                            {"scenes", json::array()}};
            if (action == "duplicate") {
                const auto source = resolve_folder(owner, key);
                if (fs::is_symlink(source / "project.json") || fs::is_symlink(source / "assets")) {
                    throw Error(400, "Projeto inválido.");
                }
                project = json::parse(read_text(source / "project.json"));
                copy_assets(source / "assets", staging / "assets");
            }
            const auto name = validate_title(input);
            project["project"] = name;
            write_atomic(staging / "project.json", project.dump());
            const auto ts = now();
            const json record = {
                {"id", next},
                {"kind", "video"},
                {"title", name},
                {"created_at", ts},
                {"updated_at", ts},
                {"version", 1},
            };
            write_atomic(staging / "record.json", record.dump());
            fs::rename(staging, dest);
            partial.clear();
            write_atomic(owner / ".active-project", next);
            std::cout << record.dump() << '\n';
            return 0;
        }
        const auto directory = resolve_folder(owner, key);
        auto record = metadata(directory, key);
        const std::string kind = record.value("kind", "video");
        if (action == "open") {
            if (kind == "video") {
                write_atomic(owner / ".active-project", key);
            }
            std::cout << record.dump() << '\n';
            return 0;
        }
        if (action == "save") {
            if (kind == "animation") {
                throw Error(400, "Use o editor de animação para salvar revisões.");
            }
            auto project = input;
            if (!project.is_object() || !project.contains("scenes") || !project["scenes"].is_array()) {
                throw Error(400, "Projeto inválido.");
            }
            const int width = project.at("format").at("width").get<int>();
            const int height = project.at("format").at("height").get<int>();
            const int fps = project.at("format").at("fps").get<int>();
            if (width < 2 || height < 2 || width > 7680 || height > 7680 || width % 2 || height % 2 || fps < 1 ||
                fps > 120 || project["scenes"].size() > 200) {
                throw Error(400, "Formato ou quantidade de cenas inválidos.");
            }
            project.erase("_studio_project_id");
            write_atomic(directory / "project.json", project.dump());
            record["updated_at"] = now();
            record["version"] = record.at("version").get<unsigned>() + 1;
            write_atomic(directory / "record.json", record.dump());
            std::cout << record.dump() << '\n';
            return 0;
        }
        if (action == "rename" || action == "delete") {
            if (input.at("version").get<unsigned>() != record.at("version").get<unsigned>()) {
                throw Error(409, "O projeto foi alterado. Atualize a lista.");
            }
        }
        if (action == "rename") {
            const auto next_title = validate_title(input);
            if (kind == "animation") {
                const auto manifest_path = directory / "animation/manifest.json";
                auto manifest = json::parse(read_text(manifest_path));
                manifest["title"] = next_title;
                write_atomic(manifest_path, manifest.dump(2) + "\n");
            }
            record["title"] = next_title;
            record["version"] = record.at("version").get<unsigned>() + 1;
            record["updated_at"] = now();
            write_atomic(directory / "record.json", record.dump());
            std::cout << record.dump() << '\n';
            return 0;
        }
        if (action == "delete") {
            if (key == "legacy") {
                throw Error(409, "O projeto original é preservado. Exclua cenas e resultados no editor.");
            }
            if (active == key) {
                write_atomic(owner / ".active-project", "legacy");
            }
            fs::remove_all(directory);
            if (kind == "animation") {
                const auto jobs = owner / ".animation-jobs";
                if (fs::is_directory(jobs) && !fs::is_symlink(jobs)) {
                    for (const auto& item : fs::directory_iterator(jobs)) {
                        if (item.is_symlink() || item.path().extension() != ".json") continue;
                        const auto job = json::parse(read_text(item.path()), nullptr, false);
                        if (job.is_object() && job.value("project_id", "") == key) {
                            auto cancel = item.path();
                            cancel.replace_extension(".cancel");
                            fs::remove(cancel);
                            fs::remove(item.path());
                        }
                    }
                }
            }
            std::cout << "{}\n";
            return 0;
        }
        throw Error(400, "Ação inválida.");
    } catch (const Error& error) {
        if (!partial.empty()) {
            std::error_code ignored;
            fs::remove_all(partial, ignored);
        }
        std::cout << json{{"error", error.what()}, {"status", error.code}}.dump() << '\n';
        return 1;
    } catch (const std::exception&) {
        if (!partial.empty()) {
            std::error_code ignored;
            fs::remove_all(partial, ignored);
        }
        std::cout << json{{"error", "Não foi possível gerenciar o projeto."}, {"status", 400}}.dump() << '\n';
        return 1;
    }
}
