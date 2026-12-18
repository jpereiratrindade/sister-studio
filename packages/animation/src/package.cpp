#include "sister/animation.hpp"
#include "sister_media/capabilities.hpp"

#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <openssl/evp.h>
#include <regex>
#include <set>
#include <sstream>
#include <sys/file.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace fs = std::filesystem;

namespace sister::animation {

namespace {

long long now_epoch() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string read_file_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        throw AnimationError(404, "file_not_found", "Arquivo não encontrado: " + p.filename().string());
    }
    return {std::istreambuf_iterator<char>(in), {}};
}

void write_atomic_0600(const fs::path& path, std::string_view data) {
    const auto temporary = path.string() + "." + std::to_string(getpid()) + ".tmp";
    const int fd = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw AnimationError(503, "write_failed", "Não foi possível criar arquivo privado.");
    }
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto n = ::write(fd, data.data() + offset, data.size() - offset);
        if (n <= 0) {
            close(fd);
            std::error_code ignored;
            fs::remove(temporary, ignored);
            throw AnimationError(503, "write_failed", "Não foi possível gravar arquivo privado.");
        }
        offset += static_cast<std::size_t>(n);
    }
    const int synced = fsync(fd);
    close(fd);
    if (synced != 0) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw AnimationError(503, "write_failed", "Falha ao sincronizar arquivo privado.");
    }
    fs::rename(temporary, path);
}

bool valid_uuid(const std::string& v) {
    static const std::regex kUuid("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$");
    return std::regex_match(v, kUuid);
}

bool valid_project_id(const std::string& v) {
    static const std::regex kId("^[0-9a-f]{32}$");
    return std::regex_match(v, kId);
}

std::string random_hex_id() {
    unsigned char bytes[16];
    std::ifstream random("/dev/urandom", std::ios::binary);
    random.read(reinterpret_cast<char*>(bytes), sizeof(bytes));
    if (!random) {
        throw AnimationError(503, "rng_unavailable", "Identificador aleatório indisponível.");
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(32);
    for (unsigned char b : bytes) {
        result.push_back(kHex[b >> 4]);
        result.push_back(kHex[b & 15]);
    }
    return result;
}

struct OwnerLock {
    int fd{-1};
    explicit OwnerLock(const fs::path& p)
        : fd(open(p.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600)) {
        if (fd < 0 || flock(fd, LOCK_EX) != 0) {
            if (fd >= 0) {
                close(fd);
                fd = -1;
            }
            throw AnimationError(503, "catalog_busy", "Catálogo ocupado.");
        }
    }
    ~OwnerLock() {
        if (fd >= 0) {
            close(fd);
        }
    }
    OwnerLock(const OwnerLock&) = delete;
    OwnerLock& operator=(const OwnerLock&) = delete;
};

struct TempDir {
    fs::path path;
    explicit TempDir(const fs::path& parent, const std::string& prefix) {
        std::error_code ec;
        fs::create_directories(parent, ec);
        fs::permissions(parent, fs::perms::owner_all, ec);
        std::string pattern = (parent / (prefix + "-XXXXXX")).string();
        std::vector<char> buf(pattern.begin(), pattern.end());
        buf.push_back('\0');
        if (!mkdtemp(buf.data())) {
            throw AnimationError(503, "tmpdir_failed", "Não foi possível criar diretório temporário privado.");
        }
        path = buf.data();
    }
    ~TempDir() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool forbidden_extension(const std::string& rel_path) {
    const auto lower = to_lower_ascii(fs::path(rel_path).extension().string());
    static const std::set<std::string> kForbidden = {
        ".sh",  ".bash", ".zsh", ".py",  ".pyc", ".js",   ".mjs", ".cjs", ".ts",   ".exe",
        ".bat", ".cmd",  ".ps1", ".dll", ".so",  ".dylib", ".zip", ".tar", ".gz",   ".tgz",
        ".bz2", ".xz",   ".7z",  ".rar", ".jar", ".sisvideo",
    };
    return kForbidden.contains(lower);
}

std::string validate_archive_entry_path(const std::string& raw, bool is_dir) {
    std::string p = raw;
    if (is_dir) {
        while (!p.empty() && p.back() == '/') {
            p.pop_back();
        }
    }
    if (p.empty() || p.size() > 512 || p.front() == '/' || (!is_dir && p.back() == '/')) {
        throw AnimationError(400, "unsafe_archive_path", "Caminho inválido no pacote.");
    }
    for (unsigned char c : p) {
        if (c < 32 || c == 127 || c == '\\') {
            throw AnimationError(400, "unsafe_archive_path", "Caractere inválido no caminho do pacote.");
        }
    }
    std::size_t start = 0;
    while (start <= p.size()) {
        const auto slash = p.find('/', start);
        const auto len = (slash == std::string::npos) ? (p.size() - start) : (slash - start);
        if (len == 0) {
            throw AnimationError(400, "unsafe_archive_path", "Caminho ambíguo no pacote.");
        }
        const auto seg = std::string_view(p).substr(start, len);
        if (seg == "." || seg == "..") {
            throw AnimationError(400, "unsafe_archive_path", "Path traversal recusado no pacote.");
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    if (!is_dir && forbidden_extension(p)) {
        throw AnimationError(400, "forbidden_entry_type", "Tipo de arquivo não permitido no pacote: " + p);
    }
    return p;
}

void ensure_safe_parent_dirs(const fs::path& root, const std::string& rel_path, bool include_self) {
    const fs::path rel(rel_path);
    fs::path cur = root;
    const auto target = include_self ? rel : rel.parent_path();
    for (const auto& part : target) {
        cur /= part;
        if (fs::is_symlink(cur)) {
            throw AnimationError(400, "unsafe_symlink", "Link simbólico detectado durante extração.");
        }
        if (!fs::exists(cur)) {
            fs::create_directory(cur);
            fs::permissions(cur, fs::perms::owner_all);
        } else if (!fs::is_directory(cur)) {
            throw AnimationError(400, "archive_path_conflict", "Conflito de diretório durante extração.");
        }
    }
}

AssetProbeInfo probe_media_asset(const fs::path& file_path, const Asset& asset,
                                 const std::string& ffprobe_exe, const std::string& ffmpeg_exe) {
    AssetProbeInfo info;
    info.id = asset.id;
    info.path = asset.path;
    info.kind = asset.kind;
    info.size_bytes = fs::file_size(file_path);
    info.sha256 = sha256_file(file_path);

    const auto probe =
        run_subprocess({ffprobe_exe, "-v", "error", "-show_streams", "-show_format", "-of", "json", file_path.string()},
                       30);
    if (probe.at("exit_code").get<int>() != 0) {
        throw AnimationError(400, "invalid_media",
                             "Mídia ilegível pelo FFprobe (" + asset.path + ").");
    }
    nlohmann::json meta;
    try {
        meta = nlohmann::json::parse(probe.at("stdout").get<std::string>());
    } catch (const std::exception&) {
        throw AnimationError(400, "invalid_media", "Metadados inválidos para " + asset.path);
    }

    const auto format_name = meta.value("format", nlohmann::json::object()).value("format_name", "");
    info.format = format_name;
    try {
        const auto dur_str = meta.value("format", nlohmann::json::object()).value("duration", "0");
        info.duration_seconds = std::stod(dur_str);
    } catch (...) {
        info.duration_seconds = 0.0;
    }

    const auto streams = meta.value("streams", nlohmann::json::array());
    if (asset.kind == "image") {
        bool found = false;
        for (const auto& s : streams) {
            if (s.value("codec_type", "") == "video") {
                info.codec = s.value("codec_name", "");
                info.width = s.value("width", 0);
                info.height = s.value("height", 0);
                found = true;
                break;
            }
        }
        if (!found || (info.codec != "png" && info.codec != "mjpeg")) {
            throw AnimationError(400, "unsupported_image_format",
                                 "Imagem deve ser PNG ou JPEG real (" + asset.path + ").");
        }
        if (info.width <= 0 || info.height <= 0 ||
            static_cast<std::uint64_t>(info.width) * static_cast<std::uint64_t>(info.height) > kMaxImagePixels) {
            throw AnimationError(413, "image_dimensions_exceeded",
                                 "Dimensões da imagem inválidas ou acima de 32 MP (" + asset.path + ").");
        }
        const auto dec = run_subprocess(
            {ffmpeg_exe, "-nostdin", "-v", "error", "-i", file_path.string(), "-frames:v", "1", "-f", "null", "-"},
            30);
        if (dec.at("exit_code").get<int>() != 0) {
            throw AnimationError(400, "corrupt_image", "Falha ao decodificar imagem (" + asset.path + ").");
        }
    } else {
        bool found = false;
        for (const auto& s : streams) {
            if (s.value("codec_type", "") == "audio") {
                info.codec = s.value("codec_name", "");
                info.channels = s.value("channels", 0);
                try {
                    const auto sr = s.value("sample_rate", "0");
                    info.sample_rate = sr.empty() ? 0 : std::stoi(sr);
                } catch (...) {
                    info.sample_rate = 0;
                }
                found = true;
                break;
            }
        }
        const bool is_wav = (format_name.find("wav") != std::string::npos) && info.codec.starts_with("pcm_");
        const bool is_ogg =
            (format_name.find("ogg") != std::string::npos) && (info.codec == "vorbis" || info.codec == "opus");
        if (!found || (!is_wav && !is_ogg) || info.channels <= 0 || info.sample_rate <= 0) {
            throw AnimationError(400, "unsupported_audio_format",
                                 "Áudio deve ser WAV PCM ou OGG Vorbis/Opus válido (" + asset.path + ").");
        }
        const auto dec = run_subprocess(
            {ffmpeg_exe, "-nostdin", "-v", "error", "-i", file_path.string(), "-map", "0:a:0", "-f", "null", "-"},
            60);
        if (dec.at("exit_code").get<int>() != 0) {
            throw AnimationError(400, "corrupt_audio", "Falha ao decodificar áudio (" + asset.path + ").");
        }
    }
    return info;
}

fs::path require_animation_project_dir(const fs::path& users_root, const std::string& owner_uuid,
                                      const std::string& project_id) {
    if (!valid_uuid(owner_uuid)) {
        throw AnimationError(400, "invalid_owner", "Proprietário inválido.");
    }
    if (!valid_project_id(project_id)) {
        throw AnimationError(404, "project_not_found", "Projeto de animação não encontrado.");
    }
    const auto root = fs::canonical(users_root);
    const auto owner = root / owner_uuid;
    if (fs::is_symlink(owner) || !fs::is_directory(owner)) {
        throw AnimationError(404, "workspace_not_found", "Workspace não encontrado.");
    }
    const auto project_dir = owner / "projects" / project_id;
    if (fs::is_symlink(project_dir) || !fs::is_directory(project_dir)) {
        throw AnimationError(404, "project_not_found", "Projeto de animação não encontrado.");
    }
    const auto record_path = project_dir / "record.json";
    const auto anim_dir = project_dir / "animation";
    const auto manifest_path = anim_dir / "manifest.json";
    if (fs::is_symlink(record_path) || fs::is_symlink(anim_dir) || fs::is_symlink(manifest_path) ||
        !fs::is_regular_file(record_path) || !fs::is_regular_file(manifest_path)) {
        throw AnimationError(400, "invalid_project", "Estrutura do projeto de animação inválida.");
    }
    const auto rec = nlohmann::json::parse(read_file_text(record_path));
    if (rec.value("kind", "video") != "animation") {
        throw AnimationError(400, "wrong_project_kind", "O registro selecionado não é um projeto de animação.");
    }
    return project_dir;
}

nlohmann::json inspect_animation_project_unlocked(const fs::path& root, const std::string& owner_uuid,
                                                  const std::string& project_id) {
    const auto project_dir = require_animation_project_dir(root, owner_uuid, project_id);

    const auto record = nlohmann::json::parse(read_file_text(project_dir / "record.json"));
    const auto manifest_raw = nlohmann::json::parse(read_file_text(project_dir / "animation/manifest.json"));
    const auto manifest = parse_and_validate_manifest(manifest_raw);
    const auto timeline = compile_timeline(manifest);

    nlohmann::json provenance = nlohmann::json::object();
    const auto prov_path = project_dir / "animation/provenance.json";
    if (!fs::is_symlink(prov_path) && fs::is_regular_file(prov_path)) {
        provenance = nlohmann::json::parse(read_file_text(prov_path));
    }

    const auto outputs = project_dir / "animation/outputs";
    const bool preview_ready =
        !fs::is_symlink(outputs / "preview.mp4") && fs::is_regular_file(outputs / "preview.mp4");
    const bool final_ready =
        !fs::is_symlink(outputs / "final.mp4") && fs::is_regular_file(outputs / "final.mp4");

    nlohmann::json last_preview_report = nlohmann::json::object();
    if (!fs::is_symlink(outputs / "preview.report.json") && fs::is_regular_file(outputs / "preview.report.json")) {
        last_preview_report = nlohmann::json::parse(read_file_text(outputs / "preview.report.json"));
    }
    nlohmann::json last_final_report = nlohmann::json::object();
    if (!fs::is_symlink(outputs / "final.report.json") && fs::is_regular_file(outputs / "final.report.json")) {
        last_final_report = nlohmann::json::parse(read_file_text(outputs / "final.report.json"));
    }

    nlohmann::json spans = nlohmann::json::array();
    for (const auto& sp : timeline.spans) {
        spans.push_back({{"take_index", sp.take_index},
                         {"id", sp.id},
                         {"title", sp.title},
                         {"start_frame", sp.start_frame},
                         {"frames", sp.frames},
                         {"duration_seconds", static_cast<double>(sp.frames) / static_cast<double>(timeline.fps)}});
    }

    return {{"record",
             {{"id", project_id},
              {"kind", "animation"},
              {"title", record.value("title", manifest.title)},
              {"created_at", record.value("created_at", 0)},
              {"updated_at", record.value("updated_at", 0)},
              {"version", record.value("version", 1)},
              {"revision", record.value("revision", 1)},
              {"package_sha256", record.value("package_sha256", "")},
              {"preview_ready", preview_ready},
              {"video_ready", final_ready}}},
            {"manifest", serialize_manifest(manifest)},
            {"timeline",
             {{"width", timeline.width},
              {"height", timeline.height},
              {"fps", timeline.fps},
              {"total_frames", timeline.total_frames},
              {"duration_seconds", timeline.duration_seconds},
              {"spans", spans}}},
            {"provenance", provenance},
            {"reports", {{"preview", last_preview_report}, {"final", last_final_report}}}};
}

} // namespace

std::string sha256_bytes(std::string_view data) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw AnimationError(503, "hash_error", "Falha ao inicializar SHA-256.");
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    const bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
                    EVP_DigestUpdate(ctx, data.data(), data.size()) == 1 &&
                    EVP_DigestFinal_ex(ctx, digest, &len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) {
        throw AnimationError(503, "hash_error", "Falha ao calcular SHA-256.");
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out.push_back(kHex[digest[i] >> 4]);
        out.push_back(kHex[digest[i] & 15]);
    }
    return out;
}

std::string sha256_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw AnimationError(404, "file_not_found", "Arquivo ausente para hash.");
    }
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw AnimationError(503, "hash_error", "Falha ao inicializar SHA-256.");
    }
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        throw AnimationError(503, "hash_error", "Falha ao iniciar SHA-256.");
    }
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        if (EVP_DigestUpdate(ctx, buf.data(), static_cast<std::size_t>(in.gcount())) != 1) {
            EVP_MD_CTX_free(ctx);
            throw AnimationError(503, "hash_error", "Falha ao atualizar SHA-256.");
        }
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw AnimationError(503, "hash_error", "Falha ao finalizar SHA-256.");
    }
    EVP_MD_CTX_free(ctx);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out.push_back(kHex[digest[i] >> 4]);
        out.push_back(kHex[digest[i] & 15]);
    }
    return out;
}

fs::path runtime_data_dir() {
    const auto* configured = std::getenv("SISTER_MEDIA_DATA_DIR");
    fs::path path = configured && *configured ? configured : SISTER_ANIMATION_DEFAULT_DATA;
    fs::create_directories(path);
    return path;
}

nlohmann::json run_subprocess(const std::vector<std::string>& args, int timeout_seconds) {
    if (args.empty()) {
        throw AnimationError(500, "invalid_command", "Comando vazio.");
    }
    const fs::path tmp_base = runtime_data_dir();
    TempDir work(tmp_base, "anim-proc");
    const int out = open((work.path / "out").c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    const int err = open((work.path / "err").c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    const int devnull = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (out < 0 || err < 0 || devnull < 0) {
        if (out >= 0) close(out);
        if (err >= 0) close(err);
        if (devnull >= 0) close(devnull);
        throw AnimationError(503, "subprocess_io_failed", "Falha ao preparar E/S de subprocesso.");
    }
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        dup2(devnull, 0);
        dup2(out, 1);
        dup2(err, 2);
        close(devnull);
        close(out);
        close(err);
        execv(argv[0], argv.data());
        _exit(127);
    }
    close(devnull);
    close(out);
    close(err);
    if (pid < 0) {
        throw AnimationError(503, "fork_failed", "Falha ao iniciar subprocesso.");
    }
    setpgid(pid, pid);

    int status = 0;
    bool timed_out = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
    while (true) {
        const pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) {
            break;
        }
        if (waited < 0) {
            if (errno == EINTR) {
                continue;
            }
            kill(-pid, SIGKILL);
            waitpid(pid, &status, 0);
            throw AnimationError(503, "wait_failed", "Erro ao aguardar subprocesso.");
        }
        if (std::chrono::steady_clock::now() > deadline) {
            timed_out = true;
            kill(-pid, SIGKILL);
            waitpid(pid, &status, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    const std::string out_str = read_file_text(work.path / "out");
    const std::string err_str = read_file_text(work.path / "err").substr(0, 16000);
    const int exit_code = (!timed_out && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
    return {{"exit_code", exit_code}, {"timeout", timed_out}, {"stdout", out_str}, {"stderr", err_str}};
}

PackageValidation validate_sisvideo_archive(const fs::path& archive_path, const fs::path& extract_dir,
                                            bool verify_media) {
    if (fs::is_symlink(archive_path) || !fs::is_regular_file(archive_path)) {
        throw AnimationError(400, "invalid_package_file", "Arquivo .sisvideo inválido.");
    }
    const auto compressed_bytes = fs::file_size(archive_path);
    if (compressed_bytes == 0) {
        throw AnimationError(400, "empty_package", "Pacote .sisvideo vazio.");
    }
    if (compressed_bytes > kMaxCompressedBytes) {
        throw AnimationError(413, "package_too_large", "O pacote excede o limite de 150 MiB.");
    }
    if (fs::is_symlink(extract_dir)) {
        throw AnimationError(400, "unsafe_extract_dir", "Diretório de extração inválido.");
    }
    fs::create_directories(extract_dir);
    fs::permissions(extract_dir, fs::perms::owner_all);

    PackageValidation result;
    result.compressed_bytes = compressed_bytes;
    result.package_sha256 = sha256_file(archive_path);

    std::unique_ptr<archive, decltype(&archive_read_free)> a(archive_read_new(), archive_read_free);
    if (!a) {
        throw AnimationError(503, "archive_init_failed", "Falha ao inicializar leitor ZIP.");
    }
    archive_read_support_filter_none(a.get());
    archive_read_support_format_zip(a.get());
    if (archive_read_open_filename(a.get(), archive_path.c_str(), 16384) != ARCHIVE_OK) {
        throw AnimationError(400, "invalid_zip", "O arquivo não é um pacote ZIP .sisvideo válido.");
    }

    std::set<std::string> seen_exact;
    std::set<std::string> seen_lower;
    std::set<std::string> extracted_files;
    archive_entry* entry = nullptr;
    int rc = ARCHIVE_OK;

    while ((rc = archive_read_next_header(a.get(), &entry)) == ARCHIVE_OK) {
        if (++result.entry_count > kMaxEntries) {
            throw AnimationError(413, "too_many_entries", "O pacote excede o limite de 1000 entradas.");
        }
        if (archive_entry_is_encrypted(entry) || archive_read_has_encrypted_entries(a.get()) > 0) {
            throw AnimationError(400, "encrypted_archive", "Pacotes ZIP criptografados não são aceitos.");
        }
        if (archive_entry_hardlink(entry) != nullptr || archive_entry_symlink(entry) != nullptr) {
            throw AnimationError(400, "unsafe_link", "Links físicos ou simbólicos não são permitidos no pacote.");
        }
        const mode_t filetype = archive_entry_filetype(entry);
        if (filetype != AE_IFREG && filetype != AE_IFDIR) {
            throw AnimationError(400, "unsafe_entry_type", "Tipo de entrada não permitido no pacote.");
        }
        const char* raw_name = archive_entry_pathname(entry);
        const std::string raw_path = raw_name ? raw_name : "";
        const bool is_dir = (filetype == AE_IFDIR);
        const std::string clean_path = validate_archive_entry_path(raw_path, is_dir);

        if (!seen_exact.insert(clean_path).second || !seen_lower.insert(to_lower_ascii(clean_path)).second) {
            throw AnimationError(400, "duplicate_archive_entry", "Entrada duplicada ou ambígua: " + clean_path);
        }

        if (is_dir) {
            ensure_safe_parent_dirs(extract_dir, clean_path, true);
            archive_read_data_skip(a.get());
            continue;
        }

        ensure_safe_parent_dirs(extract_dir, clean_path, false);
        const fs::path dest = extract_dir / clean_path;
        if (fs::exists(dest) || fs::is_symlink(dest)) {
            throw AnimationError(400, "archive_path_conflict", "Conflito ao extrair entrada: " + clean_path);
        }

        const int out_fd = open(dest.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (out_fd < 0) {
            throw AnimationError(503, "extract_write_failed", "Falha ao gravar arquivo extraído.");
        }

        std::array<char, 16384> buf{};
        la_ssize_t n = 0;
        while ((n = archive_read_data(a.get(), buf.data(), buf.size())) > 0) {
            result.extracted_bytes += static_cast<std::uintmax_t>(n);
            if (result.extracted_bytes > kMaxExtractedBytes) {
                close(out_fd);
                throw AnimationError(413, "extracted_size_exceeded",
                                     "O conteúdo extraído excede o limite de 500 MiB.");
            }
            std::size_t written = 0;
            const auto chunk_len = static_cast<std::size_t>(n);
            while (written < chunk_len) {
                const auto w = ::write(out_fd, buf.data() + written, chunk_len - written);
                if (w <= 0) {
                    close(out_fd);
                    throw AnimationError(503, "extract_write_failed", "Falha ao gravar bytes extraídos.");
                }
                written += static_cast<std::size_t>(w);
            }
        }
        close(out_fd);
        if (n < 0) {
            throw AnimationError(400, "corrupt_archive_entry", "Falha ao ler entrada do pacote ZIP: " + clean_path);
        }
        extracted_files.insert(clean_path);
    }

    if (rc != ARCHIVE_EOF) {
        throw AnimationError(400, "truncated_archive", "Pacote ZIP truncado ou corrompido.");
    }

    if (!extracted_files.contains("manifest.json")) {
        throw AnimationError(400, "missing_manifest", "O pacote não contém manifest.json na raiz.");
    }
    const auto manifest_text = read_file_text(extract_dir / "manifest.json");
    if (manifest_text.size() > 8 * 1024 * 1024) {
        throw AnimationError(413, "manifest_too_large", "manifest.json excede o tamanho permitido.");
    }
    nlohmann::json manifest_json;
    try {
        manifest_json = nlohmann::json::parse(manifest_text);
    } catch (const std::exception&) {
        throw AnimationError(400, "invalid_manifest_json", "manifest.json não é um JSON UTF-8 válido.");
    }

    result.manifest = parse_and_validate_manifest(manifest_json);
    result.timeline = compile_timeline(result.manifest);
    result.canonical_manifest_sha256 = sha256_bytes(serialize_manifest(result.manifest).dump());

    std::set<std::string> declared_paths;
    for (const auto& asset : result.manifest.assets) {
        declared_paths.insert(asset.path);
        if (!extracted_files.contains(asset.path)) {
            throw AnimationError(400, "missing_declared_asset", "Ativo declarado ausente no pacote: " + asset.path);
        }
    }
    for (const auto& file_rel : extracted_files) {
        if (file_rel != "manifest.json" && !declared_paths.contains(file_rel)) {
            throw AnimationError(400, "undeclared_archive_file",
                                 "Arquivo não declarado no manifesto encontrado no pacote: " + file_rel);
        }
    }

    if (verify_media) {
        const auto ffprobe_exe = sister_media::MediaCapabilityManager::executable("ffprobe");
        const auto ffmpeg_exe = sister_media::MediaCapabilityManager::executable("ffmpeg");
        std::uint64_t image_pixels = 0;
        for (const auto& asset : result.manifest.assets) {
            auto info = probe_media_asset(extract_dir / asset.path, asset, ffprobe_exe, ffmpeg_exe);
            image_pixels += static_cast<std::uint64_t>(info.width) * static_cast<std::uint64_t>(info.height);
            if (image_pixels > kMaxTotalImagePixels) {
                throw AnimationError(413, "image_budget_exceeded", "Imagens excedem o orçamento total de 64 MP.");
            }
            result.probed_assets.push_back(std::move(info));
        }
    } else {
        for (const auto& asset : result.manifest.assets) {
            AssetProbeInfo info;
            info.id = asset.id;
            info.path = asset.path;
            info.kind = asset.kind;
            info.size_bytes = fs::file_size(extract_dir / asset.path);
            info.sha256 = sha256_file(extract_dir / asset.path);
            result.probed_assets.push_back(std::move(info));
        }
    }

    return result;
}

nlohmann::json import_sisvideo_package(const fs::path& users_root, const std::string& owner_uuid,
                                       const fs::path& package_path, const std::string& title_override,
                                       bool allow_duplicate) {
    if (!valid_uuid(owner_uuid)) {
        throw AnimationError(400, "invalid_owner", "Proprietário inválido.");
    }
    const auto root = fs::canonical(users_root);
    const auto owner = root / owner_uuid;
    if (fs::is_symlink(owner) || !fs::is_directory(owner)) {
        throw AnimationError(404, "workspace_not_found", "Workspace não encontrado.");
    }
    if (fs::is_symlink(owner / "projects")) {
        throw AnimationError(400, "invalid_catalog", "Diretório de projetos inválido.");
    }

    OwnerLock lock(owner / ".records.lock");
    fs::create_directories(owner / "projects");

    const std::string pkg_hash = sha256_file(package_path);

    unsigned project_count = 0;
    for (const auto& item : fs::directory_iterator(owner / "projects")) {
        if (item.is_symlink() || !item.is_directory()) {
            continue;
        }
        const auto name = item.path().filename().string();
        if (!valid_project_id(name)) {
            continue;
        }
        ++project_count;
        const auto rec_path = item.path() / "record.json";
        if (!allow_duplicate && !fs::is_symlink(rec_path) && fs::is_regular_file(rec_path)) {
            try {
                const auto rec = nlohmann::json::parse(read_file_text(rec_path));
                if (rec.value("kind", "video") == "animation" && rec.value("package_sha256", "") == pkg_hash) {
                    throw AnimationError(
                        409, "duplicate_package",
                        "Este pacote .sisvideo já foi importado (" + rec.value("title", name) + ").",
                        {{"existing_id", name},
                         {"existing_title", rec.value("title", name)},
                         {"package_sha256", pkg_hash}});
                }
            } catch (const AnimationError&) {
                throw;
            } catch (const std::exception&) {
            }
        }
    }
    if (project_count >= kMaxProjectsPerOwner) {
        throw AnimationError(409, "project_limit_reached", "Limite de 200 projetos atingido.");
    }

    const std::string next_id = random_hex_id();
    const fs::path dest = owner / "projects" / next_id;
    const fs::path staging = owner / "projects" / (".pending-" + next_id);

    try {
        fs::create_directories(staging);
        fs::permissions(staging, fs::perms::owner_all);
        const fs::path anim_dir = staging / "animation";
        const fs::path source_dir = anim_dir / "source";
        const fs::path assets_dir = anim_dir / "assets";
        const fs::path work_dir = anim_dir / "work";
        const fs::path outputs_dir = anim_dir / "outputs";
        for (const auto& d : {anim_dir, source_dir, assets_dir, work_dir, outputs_dir}) {
            fs::create_directories(d);
            fs::permissions(d, fs::perms::owner_all);
        }

        PackageValidation val = validate_sisvideo_archive(package_path, assets_dir, true);
        std::error_code ec;
        fs::remove(assets_dir / "manifest.json", ec);

        if (!title_override.empty()) {
            val.manifest.title = validate_title(title_override);
        }
        const auto canonical_manifest = serialize_manifest(val.manifest);
        const std::string manifest_dump = canonical_manifest.dump(2) + "\n";
        write_atomic_0600(anim_dir / "manifest.json", manifest_dump);

        const fs::path stored_pkg = source_dir / "package.sisvideo";
        fs::copy_file(package_path, stored_pkg, fs::copy_options::overwrite_existing);
        fs::permissions(stored_pkg, fs::perms::owner_read | fs::perms::owner_write);

        nlohmann::json asset_inventory = nlohmann::json::array();
        for (const auto& probe : val.probed_assets) {
            asset_inventory.push_back({{"id", probe.id},
                                       {"path", probe.path},
                                       {"kind", probe.kind},
                                       {"codec", probe.codec},
                                       {"format", probe.format},
                                       {"sha256", probe.sha256},
                                       {"size_bytes", probe.size_bytes},
                                       {"width", probe.width},
                                       {"height", probe.height},
                                       {"channels", probe.channels},
                                       {"sample_rate", probe.sample_rate},
                                       {"duration_seconds", probe.duration_seconds}});
        }

        const auto ts = now_epoch();
        const nlohmann::json provenance = {
            {"schema", "sister.animation-provenance/1.0"},
            {"imported_at", ts},
            {"package_sha256", val.package_sha256},
            {"canonical_manifest_sha256", sha256_bytes(canonical_manifest.dump())},
            {"compressed_bytes", val.compressed_bytes},
            {"extracted_bytes", val.extracted_bytes},
            {"entry_count", val.entry_count},
            {"assets", asset_inventory},
            {"declared",
             {{"source", val.manifest.provenance.source},
              {"artist", val.manifest.provenance.artist},
              {"license", val.manifest.provenance.license},
              {"notes", val.manifest.provenance.notes}}},
        };
        write_atomic_0600(anim_dir / "provenance.json", provenance.dump(2) + "\n");

        const nlohmann::json record = {
            {"id", next_id},
            {"kind", "animation"},
            {"title", val.manifest.title},
            {"created_at", ts},
            {"updated_at", ts},
            {"version", 1},
            {"revision", 1},
            {"package_sha256", val.package_sha256},
        };
        write_atomic_0600(staging / "record.json", record.dump());
        fs::rename(staging, dest);

        return inspect_animation_project_unlocked(root, owner_uuid, next_id);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        throw;
    }
}

nlohmann::json inspect_animation_project(const fs::path& users_root, const std::string& owner_uuid,
                                         const std::string& project_id) {
    const auto root = fs::canonical(users_root);
    const auto owner = root / owner_uuid;
    OwnerLock lock(owner / ".records.lock");
    return inspect_animation_project_unlocked(root, owner_uuid, project_id);
}

nlohmann::json update_animation_project(const fs::path& users_root, const std::string& owner_uuid,
                                        const std::string& project_id, const nlohmann::json& payload) {
    if (!payload.is_object()) {
        throw AnimationError(400, "invalid_payload", "Corpo JSON inválido.");
    }
    const auto root = fs::canonical(users_root);
    const auto owner = root / owner_uuid;
    OwnerLock lock(owner / ".records.lock");
    const auto project_dir = require_animation_project_dir(root, owner_uuid, project_id);

    auto record = nlohmann::json::parse(read_file_text(project_dir / "record.json"));
    if (!payload.contains("version") || !payload.at("version").is_number_unsigned() ||
        payload.at("version").get<unsigned>() != record.at("version").get<unsigned>()) {
        throw AnimationError(409, "version_conflict",
                             "O projeto foi alterado em outra operação. Recarregue antes de salvar.");
    }

    auto current_manifest_json = nlohmann::json::parse(read_file_text(project_dir / "animation/manifest.json"));
    if (payload.contains("manifest")) {
        if (!payload.at("manifest").is_object()) {
            throw AnimationError(400, "invalid_manifest", "Manifesto inválido.");
        }
        current_manifest_json = payload.at("manifest");
    }
    if (payload.contains("title") && payload.at("title").is_string()) {
        current_manifest_json["title"] = payload.at("title");
    }

    const Manifest updated = parse_and_validate_manifest(current_manifest_json);
    const auto original = nlohmann::json::parse(read_file_text(project_dir / "animation/manifest.json"));
    if (serialize_manifest(updated).at("assets") != original.at("assets")) {
        throw AnimationError(400, "immutable_assets", "Inventário de ativos só pode ser definido na importação.");
    }
    const fs::path assets_root = fs::canonical(project_dir / "animation/assets");
    for (const auto& asset : updated.assets) {
        const fs::path candidate = assets_root / asset.path;
        if (fs::is_symlink(candidate) || !fs::is_regular_file(candidate)) {
            throw AnimationError(400, "missing_asset_file",
                                 "Arquivo de ativo ausente no workspace: " + asset.path);
        }
    }

    (void)compile_timeline(updated); // Reject invalid accumulated transforms before committing the revision.
    const auto canonical = serialize_manifest(updated);
    write_atomic_0600(project_dir / "animation/manifest.json", canonical.dump(2) + "\n");

    record["title"] = updated.title;
    record["version"] = record.at("version").get<unsigned>() + 1;
    record["revision"] = record.value("revision", 1U) + 1;
    record["updated_at"] = now_epoch();
    write_atomic_0600(project_dir / "record.json", record.dump());

    return {{"record", record}, {"manifest", canonical}};
}

fs::path resolve_animation_asset_path(const fs::path& users_root, const std::string& owner_uuid,
                                      const std::string& project_id, const std::string& asset_id) {
    const auto root = fs::canonical(users_root);
    const auto owner = root / owner_uuid;
    OwnerLock lock(owner / ".records.lock");
    const auto project_dir = require_animation_project_dir(root, owner_uuid, project_id);

    const auto manifest = parse_and_validate_manifest(
        nlohmann::json::parse(read_file_text(project_dir / "animation/manifest.json")));
    const Asset* asset = manifest.find_asset(asset_id);
    if (!asset) {
        throw AnimationError(404, "asset_not_found", "Ativo não encontrado: " + asset_id);
    }
    const fs::path assets_root = fs::canonical(project_dir / "animation/assets");
    const fs::path candidate = fs::weakly_canonical(assets_root / asset->path);
    const auto rel = candidate.lexically_relative(assets_root);
    if (rel.empty() || rel.native().starts_with("..") || fs::is_symlink(assets_root / asset->path) ||
        !fs::is_regular_file(candidate)) {
        throw AnimationError(404, "asset_not_found", "Arquivo de ativo indisponível.");
    }
    return candidate;
}


namespace {
fs::path jobs_dir(const fs::path& users_root, const std::string& owner) {
    if (!valid_uuid(owner)) throw AnimationError(400, "invalid_owner", "Proprietário inválido.");
    const auto parent = fs::canonical(users_root) / owner;
    if (fs::is_symlink(parent) || !fs::is_directory(parent))
        throw AnimationError(404, "workspace_not_found", "Workspace não encontrado.");
    const auto dir = parent / ".animation-jobs";
    if (fs::is_symlink(dir)) throw AnimationError(400, "invalid_jobs", "Diretório de trabalhos inválido.");
    fs::create_directories(dir);
    fs::permissions(dir, fs::perms::owner_all);
    return dir;
}

nlohmann::json jobs_unlocked(const fs::path& users_root, const std::string& owner, const fs::path& dir) {
    auto jobs = nlohmann::json::array();
    for (const auto& item : fs::directory_iterator(dir)) {
        if (item.is_symlink() || item.path().extension() != ".json") continue;
        nlohmann::json data;
        try { data = nlohmann::json::parse(read_file_text(item.path())); }
        catch (const std::exception&) { continue; }
        const int pid = data.value("pid", 0);
        if (data.value("status", "") == "running" && (pid <= 0 || (kill(pid, 0) < 0 && errno == ESRCH))) {
            data["status"] = "interrupted";
            data["finished_at"] = now_epoch();
            data["phase"] = "Render interrompido; última saída válida preservada.";
            data["error"] = data["phase"];
            data.erase("snapshot");
            write_atomic_0600(item.path(), data.dump());
            const auto id = data.value("project_id", "");
            if (valid_project_id(id)) {
                const auto work = fs::canonical(users_root) / owner / "projects" / id / "animation" / "work";
                if (fs::is_directory(work) && !fs::is_symlink(work)) {
                    fs::remove_all(work);
                    fs::create_directories(work);
                    fs::permissions(work, fs::perms::owner_all);
                }
            }
            std::error_code ec;
            auto cancel = item.path();
            cancel.replace_extension(".cancel");
            fs::remove(cancel, ec);
        }
        jobs.push_back(std::move(data));
    }
    return jobs;
}
} // namespace

nlohmann::json animation_jobs(const fs::path& users_root, const std::string& owner) {
    const auto dir = jobs_dir(users_root, owner);
    OwnerLock lock(dir / ".lock");
    return jobs_unlocked(users_root, owner, dir);
}

nlohmann::json create_animation_job(const fs::path& users_root, const std::string& owner,
                                    const std::string& project_id, const std::string& mode) {
    if (mode != "preview" && mode != "final") throw AnimationError(400, "invalid_mode", "Modo inválido.");
    const auto dir = jobs_dir(users_root, owner);
    OwnerLock lock(dir / ".lock");
    for (const auto& job : jobs_unlocked(users_root, owner, dir)) {
        if (job.value("status", "") == "running") throw AnimationError(409, "render_busy", "Renderização em andamento.");
    }
    const auto snapshot = inspect_animation_project(users_root, owner, project_id);
    const auto id = random_hex_id();
    nlohmann::json job = {{"job_id", id}, {"project_id", project_id}, {"mode", mode},
        {"status", "running"}, {"pid", getppid()}, {"started_at", now_epoch()},
        {"phase", "Iniciando motor de animação…"}, {"current_frame", 0}, {"progress", 0.0},
        {"revision", snapshot.at("record").at("revision")},
        {"total_frames", snapshot.at("timeline").at("total_frames")}, {"snapshot", snapshot}};
    write_atomic_0600(dir / (id + ".json"), job.dump());
    return job;
}

nlohmann::json cancel_animation_job(const fs::path& users_root, const std::string& owner,
                                    const std::string& job_id) {
    if (!valid_project_id(job_id)) throw AnimationError(404, "job_not_found", "Trabalho não encontrado.");
    const auto dir = jobs_dir(users_root, owner);
    OwnerLock lock(dir / ".lock");
    const auto file = dir / (job_id + ".json");
    if (fs::is_symlink(file) || !fs::is_regular_file(file)) throw AnimationError(404, "job_not_found", "Trabalho não encontrado.");
    write_atomic_0600(dir / (job_id + ".cancel"), "1");
    return {{"ok", true}, {"job_id", job_id}, {"cancelling", true}};
}

} // namespace sister::animation
