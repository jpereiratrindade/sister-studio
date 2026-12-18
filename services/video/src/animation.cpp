#include "sister_video/animation.hpp"
#include "sister_media/capabilities.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <numbers>
#include <utility>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <openssl/evp.h>
#include <poll.h>
#include <stdexcept>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

namespace sister_video {

namespace {

std::string read_text_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        return "";
    }
    return {std::istreambuf_iterator<char>(in), {}};
}

void write_atomic_file(const fs::path& path, std::string_view data) {
    const auto tmp = path.string() + "." + std::to_string(getpid()) + ".tmp";
    const int fd = open(tmp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw std::runtime_error("Cannot create private file");
    }
    std::size_t off = 0;
    while (off < data.size()) {
        const auto n = ::write(fd, data.data() + off, data.size() - off);
        if (n <= 0) {
            close(fd);
            std::error_code ec;
            fs::remove(tmp, ec);
            throw std::runtime_error("Cannot write private file");
        }
        off += static_cast<std::size_t>(n);
    }
    const int synced = fsync(fd);
    close(fd);
    if (synced != 0) {
        std::error_code ec;
        fs::remove(tmp, ec);
        throw std::runtime_error("Cannot sync private file");
    }
    fs::rename(tmp, path);
}

std::vector<std::uint8_t> run_capture_stdout_bytes(const std::vector<std::string>& args,
                                                   const fs::path& work_dir,
                                                   int timeout_seconds) {
    const fs::path err_path = work_dir / "proc.err";
    const int devnull = open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int err_fd = open(err_path.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    int pipefd[2]{-1, -1};
    if (devnull < 0 || err_fd < 0 || pipe(pipefd) != 0) {
        if (devnull >= 0) close(devnull);
        if (err_fd >= 0) close(err_fd);
        if (pipefd[0] >= 0) close(pipefd[0]);
        if (pipefd[1] >= 0) close(pipefd[1]);
        throw std::runtime_error("Failed to create pipe for media decode");
    }
    fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
    fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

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
        dup2(pipefd[1], 1);
        dup2(err_fd, 2);
        close(devnull);
        close(err_fd);
        close(pipefd[0]);
        close(pipefd[1]);
        execv(argv[0], argv.data());
        _exit(127);
    }
    close(devnull);
    close(err_fd);
    close(pipefd[1]);
    if (pid < 0) {
        close(pipefd[0]);
        throw std::runtime_error("Failed to fork media decode");
    }
    setpgid(pid, pid);

    std::vector<std::uint8_t> output;
    std::array<std::uint8_t, 65536> buf{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
    while (true) {
        if (std::chrono::steady_clock::now() > deadline) {
            close(pipefd[0]);
            kill(-pid, SIGKILL);
            int st = 0;
            waitpid(pid, &st, 0);
            throw std::runtime_error("Media decode timed out");
        }
        pollfd readable{pipefd[0], POLLIN, 0};
        const int ready = poll(&readable, 1, 100);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) continue;
        const auto n = ::read(pipefd[0], buf.data(), buf.size());
        if (n > 0) {
            output.insert(output.end(), buf.data(), buf.data() + n);
            if (output.size() > 512ULL * 1024ULL * 1024ULL) {
                close(pipefd[0]);
                kill(-pid, SIGKILL);
                int st = 0;
                waitpid(pid, &st, 0);
                throw std::runtime_error("Decoded media buffer exceeded 512 MiB limit");
            }
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(pipefd[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        const auto err_txt = read_text_file(err_path);
        throw std::runtime_error("Media decode failed: " + err_txt.substr(0, 400));
    }
    return output;
}

RgbaImage decode_image_asset(const fs::path& asset_path, const fs::path& work_dir,
                             const std::string& ffprobe_exe, const std::string& ffmpeg_exe) {
    const auto probe = sister::animation::run_subprocess(
        {ffprobe_exe, "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
         "-of", "json", asset_path.string()},
        30);
    if (probe.at("exit_code").get<int>() != 0) {
        throw sister::animation::AnimationError(400, "invalid_image",
                                                "Falha ao inspecionar imagem: " + asset_path.filename().string());
    }
    const auto meta = nlohmann::json::parse(probe.at("stdout").get<std::string>());
    const auto streams = meta.value("streams", nlohmann::json::array());
    if (streams.empty()) {
        throw sister::animation::AnimationError(400, "invalid_image", "Imagem sem fluxo de vídeo.");
    }
    const int width = streams.at(0).value("width", 0);
    const int height = streams.at(0).value("height", 0);
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) >
            sister::animation::kMaxImagePixels) {
        throw sister::animation::AnimationError(413, "invalid_image_dimensions",
                                                "Dimensões de imagem inválidas.");
    }

    const auto raw = run_capture_stdout_bytes(
        {ffmpeg_exe, "-nostdin", "-v", "error", "-i", asset_path.string(), "-frames:v", "1", "-f", "rawvideo",
         "-pix_fmt", "rgba", "pipe:1"},
        work_dir, 60);

    const std::size_t expected = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4ULL;
    if (raw.size() != expected) {
        throw sister::animation::AnimationError(400, "image_decode_mismatch",
                                                "Tamanho RGBA inesperado ao decodificar imagem " + asset_path.filename().string() +
                                                    ": esperados " + std::to_string(expected) +
                                                    " bytes, recebidos " + std::to_string(raw.size()) + ".");
    }
    return make_premultiplied_rgba(width, height, raw);
}

struct AudioMixReport {
    bool has_audio{false};
    fs::path wav_path;
    int tracks_mixed{0};
    double peak_before_clip{0.0};
    std::uint64_t clipped_samples{0};
};

void write_pcm_wav_s16_stereo(const fs::path& wav_path, const std::vector<float>& interleaved, int sample_rate,
                              double& peak_out, std::uint64_t& clipped_out) {
    const std::size_t total_samples = interleaved.size();
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(total_samples * sizeof(std::int16_t));
    const std::uint32_t riff_size = 36U + data_bytes;

    std::vector<std::uint8_t> out(44 + data_bytes);
    auto put_u32 = [&](std::size_t pos, std::uint32_t v) {
        out[pos + 0] = static_cast<std::uint8_t>(v & 0xffU);
        out[pos + 1] = static_cast<std::uint8_t>((v >> 8) & 0xffU);
        out[pos + 2] = static_cast<std::uint8_t>((v >> 16) & 0xffU);
        out[pos + 3] = static_cast<std::uint8_t>((v >> 24) & 0xffU);
    };
    auto put_u16 = [&](std::size_t pos, std::uint16_t v) {
        out[pos + 0] = static_cast<std::uint8_t>(v & 0xffU);
        out[pos + 1] = static_cast<std::uint8_t>((v >> 8) & 0xffU);
    };

    std::memcpy(out.data() + 0, "RIFF", 4);
    put_u32(4, riff_size);
    std::memcpy(out.data() + 8, "WAVE", 4);
    std::memcpy(out.data() + 12, "fmt ", 4);
    put_u32(16, 16);
    put_u16(20, 1); // PCM
    put_u16(22, 2); // Stereo
    put_u32(24, static_cast<std::uint32_t>(sample_rate));
    put_u32(28, static_cast<std::uint32_t>(sample_rate * 4));
    put_u16(32, 4);
    put_u16(34, 16);
    std::memcpy(out.data() + 36, "data", 4);
    put_u32(40, data_bytes);

    peak_out = 0.0;
    clipped_out = 0;
    for (std::size_t i = 0; i < total_samples; ++i) {
        const double val = static_cast<double>(interleaved[i]);
        peak_out = std::max(peak_out, std::abs(val));
        double clamped = val;
        if (val > 1.0) {
            clamped = 1.0;
            ++clipped_out;
        } else if (val < -1.0) {
            clamped = -1.0;
            ++clipped_out;
        }
        const auto s16 = static_cast<std::int16_t>(std::llround(clamped * 32767.0));
        put_u16(44 + i * 2, static_cast<std::uint16_t>(s16));
    }

    const int fd = open(wav_path.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw std::runtime_error("Cannot create mixed WAV file");
    }
    std::size_t off = 0;
    while (off < out.size()) {
        const auto n = ::write(fd, out.data() + off, out.size() - off);
        if (n <= 0) {
            close(fd);
            throw std::runtime_error("Failed writing mixed WAV file");
        }
        off += static_cast<std::size_t>(n);
    }
    close(fd);
}

AudioMixReport mix_audio_tracks(const sister::animation::Manifest& manifest,
                                const sister::animation::Timeline& timeline,
                                const fs::path& assets_dir, const fs::path& work_dir,
                                const std::string& ffmpeg_exe) {
    AudioMixReport report;
    if (manifest.audio.empty()) {
        return report;
    }

    constexpr int kSampleRate = 48000;
    const std::size_t total_frames_audio =
        static_cast<std::size_t>(std::max<long long>(1, std::llround(timeline.duration_seconds * kSampleRate)));
    std::vector<float> mix_buffer(total_frames_audio * 2ULL, 0.0f);

    for (const auto& track : manifest.audio) {
        const auto* asset = manifest.find_asset(track.asset);
        if (!asset || asset->kind != "audio") {
            throw sister::animation::AnimationError(400, "missing_audio_asset",
                                                    "Ativo de áudio não encontrado: " + track.asset);
        }
        const fs::path src = assets_dir / asset->path;
        const auto raw_bytes = run_capture_stdout_bytes(
            {ffmpeg_exe, "-nostdin", "-v", "error", "-i", src.string(), "-vn", "-ar", "48000", "-ac", "2",
             "-f", "f32le", "pipe:1"},
            work_dir, 60);

        const std::size_t sample_count = raw_bytes.size() / sizeof(float);
        const std::size_t audio_frames = sample_count / 2ULL;
        const std::size_t start_audio_frame = static_cast<std::size_t>(std::max<long long>(
            0, std::llround((static_cast<double>(track.start_frame) / static_cast<double>(timeline.fps)) *
                            kSampleRate)));

        const float gain = static_cast<float>(track.gain);
        const auto samples_per_frame = static_cast<std::size_t>(kSampleRate / timeline.fps);
        const auto source_start = static_cast<std::size_t>(track.source_frame) * samples_per_frame;
        if (manifest.schema == "sister.animation/2.0" && source_start >= audio_frames)
            throw sister::animation::AnimationError(400, "invalid_audio_source", "Offset de áudio fora do ativo: " + track.asset);
        const std::size_t available = audio_frames > source_start ? audio_frames - source_start : 0;
        if (available == 0 || start_audio_frame >= total_frames_audio) continue;
        std::size_t count = total_frames_audio - start_audio_frame;
        if (track.duration_frames > 0) count = std::min(count, static_cast<std::size_t>(track.duration_frames) * samples_per_frame);
        if (!track.loop) count = std::min(count, available);
        const auto fade_in = static_cast<std::size_t>(track.fade_in_frames) * samples_per_frame;
        const auto fade_out = static_cast<std::size_t>(track.fade_out_frames) * samples_per_frame;
        const float left_gain = gain * static_cast<float>(1 - std::max(0.0, track.pan));
        const float right_gain = gain * static_cast<float>(1 + std::min(0.0, track.pan));
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t dst_frame = start_audio_frame + i;
            if (dst_frame >= total_frames_audio) {
                break;
            }
            float l = 0.0f;
            float r = 0.0f;
            const std::size_t src_index = source_start + (track.loop ? i % available : i);
            std::memcpy(&l, raw_bytes.data() + (src_index * 2ULL) * sizeof(float), sizeof(float));
            std::memcpy(&r, raw_bytes.data() + (src_index * 2ULL + 1ULL) * sizeof(float), sizeof(float));
            double env = 1;
            if (fade_in) env = std::min(env, double(i) / fade_in);
            if (fade_out) env = std::min(env, double(count - 1 - i) / fade_out);
            mix_buffer[dst_frame * 2ULL] += l * left_gain * static_cast<float>(env);
            mix_buffer[dst_frame * 2ULL + 1ULL] += r * right_gain * static_cast<float>(env);
        }
        ++report.tracks_mixed;
    }

    report.has_audio = true;
    report.wav_path = work_dir / "audio_mix.wav";
    write_pcm_wav_s16_stereo(report.wav_path, mix_buffer, kSampleRate, report.peak_before_clip,
                             report.clipped_samples);
    return report;
}

std::string hex_digest(EVP_MD_CTX* ctx) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &len) != 1) {
        return "";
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

bool write_all_pipe(int fd, const std::uint8_t* data, std::size_t size, pid_t pid,
                    const AnimationRenderCallbacks& callbacks) {
    std::size_t off = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    while (off < size) {
        if (std::chrono::steady_clock::now() > deadline) {
            kill(-pid, SIGKILL);
            return false;
        }
        if (callbacks.cancelled && callbacks.cancelled()) {
            kill(-pid, SIGKILL);
            return false;
        }
        const auto n = ::write(fd, data + off, size - off);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
        } else if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            pollfd writable{fd, POLLOUT, 0};
            poll(&writable, 1, 100);
            continue;
        } else {
            return false;
        }
    }
    return true;
}

} // namespace

RgbaImage make_premultiplied_rgba(int width, int height, const std::vector<std::uint8_t>& straight_rgba) {
    RgbaImage img;
    img.width = width;
    img.height = height;
    img.premul_rgba.resize(straight_rgba.size());
    for (std::size_t i = 0; i + 3 < straight_rgba.size(); i += 4) {
        const std::uint16_t a = straight_rgba[i + 3];
        if (a == 255) {
            img.premul_rgba[i + 0] = straight_rgba[i + 0];
            img.premul_rgba[i + 1] = straight_rgba[i + 1];
            img.premul_rgba[i + 2] = straight_rgba[i + 2];
            img.premul_rgba[i + 3] = 255;
        } else if (a == 0) {
            img.premul_rgba[i + 0] = 0;
            img.premul_rgba[i + 1] = 0;
            img.premul_rgba[i + 2] = 0;
            img.premul_rgba[i + 3] = 0;
        } else {
            img.premul_rgba[i + 0] = static_cast<std::uint8_t>((straight_rgba[i + 0] * a + 127) / 255);
            img.premul_rgba[i + 1] = static_cast<std::uint8_t>((straight_rgba[i + 1] * a + 127) / 255);
            img.premul_rgba[i + 2] = static_cast<std::uint8_t>((straight_rgba[i + 2] * a + 127) / 255);
            img.premul_rgba[i + 3] = static_cast<std::uint8_t>(a);
        }
    }
    return img;
}

namespace {

using Pixel = std::array<double, 4>;

Pixel sample_premul(const RgbaImage& img, double x, double y) {
    // Guard before conversion to integer (tiny scales, off-screen actors).
    if (x <= -1.0 || y <= -1.0 || x >= img.width || y >= img.height) return {};
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const double fx = x - ix, fy = y - iy;
    Pixel sum{};
    for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
        const int sx = ix + i, sy = iy + j;
        if (sx < 0 || sx >= img.width || sy < 0 || sy >= img.height) continue;
        const double weight = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
        const auto off = (static_cast<std::size_t>(sy) * img.width + sx) * 4;
        for (int c = 0; c < 4; ++c) sum[c] += img.premul_rgba[off + c] * weight;
    }
    return sum;
}

std::uint8_t cinema_byte(double v) {
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

void composite_cinematic(int width, int height, const sister::animation::ResolvedFrame& frame,
                         double sx, double sy, const std::unordered_map<std::string, RgbaImage>& images,
                         std::vector<std::uint8_t>& out) {
    out.assign(static_cast<std::size_t>(width) * height * 4, 0);
    for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    for (const auto& l : frame.layers) {
        if (l.opacity <= 0 || l.scale <= 0) continue;
        const auto it = images.find(l.asset);
        if (it == images.end()) continue;
        const auto& img = it->second;
        if (img.width <= 0 || img.height <= 0) continue;
        const double x = width * 0.5 + l.x * sx, y = height * 0.5 + l.y * sy;
        const double eff = l.scale * (l.native_fit ? sx : std::max(double(width) / img.width, double(height) / img.height));
        const double a = l.rotation * std::numbers::pi / 180.0;
        const double cs = std::cos(a), sn = std::sin(a);
        const double px = img.width * l.pivot_x, py = img.height * l.pivot_y;
        const double wind = l.wind_offset * sx;
        const double blur = l.blur * sx;
        // A soft ground-contact ellipse is intentionally not a simulated 3D cast shadow.
        if (l.shadow.opacity > 0) {
            const auto& sh = l.shadow;
            const double mx = x + sh.x * l.scale * sx, my = y + sh.y * l.scale * sy;
            const double rx = sh.radius_x * l.scale * sx, ry = sh.radius_y * l.scale * sy;
            for (int yy = std::max(0, int(std::floor(my - ry))); yy < std::min(height, int(std::ceil(my + ry))); ++yy)
                for (int xx = std::max(0, int(std::floor(mx - rx))); xx < std::min(width, int(std::ceil(mx + rx))); ++xx) {
                    const double u = (xx + 0.5 - mx) / rx, v = (yy + 0.5 - my) / ry;
                    const double d = std::max(0.0, 1.0 - u*u - v*v);
                    const double factor = 1.0 - sh.opacity * l.opacity * d*d;
                    auto* dst = &out[(static_cast<std::size_t>(yy) * width + xx) * 4];
                    for (int c = 0; c < 3; ++c) dst[c] = cinema_byte(dst[c] * factor);
                }
        }
        // Clip rotated bounds, including the sampling fringe, wind and soft-focus radius.
        double minx = x, maxx = x, miny = y, maxy = y;
        for (double cx : {-px, img.width - px}) for (double cy : {-py, img.height - py}) {
            const double dx = x + eff * (cs * cx - sn * cy), dy = y + eff * (sn * cx + cs * cy);
            minx = std::min(minx, dx); maxx = std::max(maxx, dx);
            miny = std::min(miny, dy); maxy = std::max(maxy, dy);
        }
        const double pad = std::abs(wind) + blur + 2 * eff + 2;
        const int x0 = int(std::clamp(std::floor(minx - pad), 0.0, double(width)));
        const int x1 = int(std::clamp(std::ceil(maxx + pad), 0.0, double(width)));
        const int y0 = int(std::clamp(std::floor(miny - pad), 0.0, double(height)));
        const int y1 = int(std::clamp(std::ceil(maxy + pad), 0.0, double(height)));
        const double inv = 1.0 / eff;
        for (int yy = y0; yy < y1; ++yy) for (int xx = x0; xx < x1; ++xx) {
            const double dx = xx + 0.5 - x, dy = yy + 0.5 - y;
            double u = px + (cs * dx + sn * dy) * inv - 0.5;
            const double v = py + (-sn * dx + cs * dy) * inv - 0.5;
            // Bottom anchored bend: top moves, roots stay fixed. Work in local image coordinates.
            const double h = std::clamp(1.0 - (v + 0.5) / img.height, 0.0, 1.0);
            u -= wind * inv * h * h;
            auto p = sample_premul(img, u, v);
            if (blur > 0) {
                const double r = blur * inv;
                for (const auto& [ox, oy] : std::array<std::pair<double,double>,4>{{{r,0},{-r,0},{0,r},{0,-r}}}) {
                    const auto q = sample_premul(img, u + ox, v + oy);
                    for (int c = 0; c < 4; ++c) p[c] += q[c];
                }
                for (double& value : p) value *= 0.2;
            }
            const double alpha = p[3] * l.opacity;
            if (alpha <= 0.001) continue;
            auto* dst = &out[(static_cast<std::size_t>(yy) * width + xx) * 4];
            for (int c = 0; c < 3; ++c)
                dst[c] = cinema_byte(std::min(p[3], p[c] * l.light) * l.opacity + dst[c] * (1 - alpha / 255.0));
        }
    }
    const auto& g = frame.look;
    if (g.exposure == 0 && g.contrast == 1 && g.saturation == 1 && g.warmth == 0 && g.vignette == 0) return;
    const double exposure = std::exp2(g.exposure);
    for (int yy = 0; yy < height; ++yy) for (int xx = 0; xx < width; ++xx) {
        auto* p = &out[(static_cast<std::size_t>(yy) * width + xx) * 4];
        const double lum = 0.2126*p[0] + 0.7152*p[1] + 0.0722*p[2];
        const double u = (xx + 0.5) / width * 2 - 1, v = (yy + 0.5) / height * 2 - 1;
        const double falloff = 1 - 0.6 * g.vignette * std::min(1.0, (u*u + v*v)*0.5);
        for (int c = 0; c < 3; ++c) {
            const double tint = c == 0 ? 1 + 0.20*g.warmth : c == 2 ? 1 - 0.20*g.warmth : 1.0;
            const double value = ((lum + (p[c] - lum)*g.saturation)*exposure*tint - 128)*g.contrast + 128;
            p[c] = cinema_byte(value * falloff);
        }
    }
}
} // namespace

void composite_frame(int target_width, int target_height, const sister::animation::ResolvedFrame& frame,
                     double coord_scale_x, double coord_scale_y,
                     const std::unordered_map<std::string, RgbaImage>& images,
                     std::vector<std::uint8_t>& out_rgba) {
    if (frame.cinematic) {
        composite_cinematic(target_width, target_height, frame, coord_scale_x, coord_scale_y, images, out_rgba);
        return;
    }
    const std::size_t pixel_count = static_cast<std::size_t>(target_width) * static_cast<std::size_t>(target_height);
    out_rgba.resize(pixel_count * 4ULL);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        out_rgba[i * 4ULL + 0] = 0;
        out_rgba[i * 4ULL + 1] = 0;
        out_rgba[i * 4ULL + 2] = 0;
        out_rgba[i * 4ULL + 3] = 255;
    }

    for (const auto& layer : frame.layers) {
        const double opacity = std::clamp(layer.opacity, 0.0, 1.0);
        if (opacity <= 0.0) {
            continue;
        }
        auto it = images.find(layer.asset);
        if (it == images.end()) {
            continue;
        }
        const RgbaImage& img = it->second;
        if (img.width <= 0 || img.height <= 0) {
            continue;
        }

        const double base_scale = std::max(static_cast<double>(target_width) / static_cast<double>(img.width),
                                           static_cast<double>(target_height) / static_cast<double>(img.height));
        const double eff_scale = base_scale * layer.scale;
        if (eff_scale <= 0.0) {
            continue;
        }
        const double inv_scale = 1.0 / eff_scale;
        const double cx_dst = static_cast<double>(target_width) * 0.5 + layer.x * coord_scale_x;
        const double cy_dst = static_cast<double>(target_height) * 0.5 + layer.y * coord_scale_y;
        const double half_src_w = static_cast<double>(img.width) * 0.5;
        const double half_src_h = static_cast<double>(img.height) * 0.5;

        const int dx0 = std::max(
            0, static_cast<int>(std::floor(cx_dst + (-1.0 + 0.5 - half_src_w) * eff_scale - 0.5)));
        const int dx1 = std::min(
            target_width,
            static_cast<int>(std::ceil(cx_dst + (static_cast<double>(img.width) + 0.5 - half_src_w) * eff_scale - 0.5)));
        const int dy0 = std::max(
            0, static_cast<int>(std::floor(cy_dst + (-1.0 + 0.5 - half_src_h) * eff_scale - 0.5)));
        const int dy1 = std::min(
            target_height,
            static_cast<int>(std::ceil(cy_dst + (static_cast<double>(img.height) + 0.5 - half_src_h) * eff_scale - 0.5)));

        const int src_w = img.width;
        const int src_h = img.height;
        const std::uint8_t* src_px = img.premul_rgba.data();

        for (int dy = dy0; dy < dy1; ++dy) {
            const double sy = half_src_h + (static_cast<double>(dy) + 0.5 - cy_dst) * inv_scale - 0.5;
            const int iy0 = static_cast<int>(std::floor(sy));
            const int iy1 = iy0 + 1;
            const double fy = sy - static_cast<double>(iy0);
            const double wy0 = 1.0 - fy;
            const double wy1 = fy;
            const bool y0_ok = (iy0 >= 0 && iy0 < src_h);
            const bool y1_ok = (iy1 >= 0 && iy1 < src_h);
            const std::uint8_t* row0 = y0_ok ? src_px + static_cast<std::size_t>(iy0) * static_cast<std::size_t>(src_w) * 4ULL : nullptr;
            const std::uint8_t* row1 = y1_ok ? src_px + static_cast<std::size_t>(iy1) * static_cast<std::size_t>(src_w) * 4ULL : nullptr;

            std::uint8_t* dst_row =
                out_rgba.data() + static_cast<std::size_t>(dy) * static_cast<std::size_t>(target_width) * 4ULL;

            for (int dx = dx0; dx < dx1; ++dx) {
                const double sx = half_src_w + (static_cast<double>(dx) + 0.5 - cx_dst) * inv_scale - 0.5;
                const int ix0 = static_cast<int>(std::floor(sx));
                const int ix1 = ix0 + 1;
                const double fx = sx - static_cast<double>(ix0);
                const double wx0 = 1.0 - fx;
                const double wx1 = fx;
                const bool x0_ok = (ix0 >= 0 && ix0 < src_w);
                const bool x1_ok = (ix1 >= 0 && ix1 < src_w);

                double sr = 0.0;
                double sg = 0.0;
                double sb = 0.0;
                double sa = 0.0;

                if (row0) {
                    if (x0_ok) {
                        const double w = wx0 * wy0;
                        const std::uint8_t* p = row0 + static_cast<std::size_t>(ix0) * 4ULL;
                        sr += p[0] * w;
                        sg += p[1] * w;
                        sb += p[2] * w;
                        sa += p[3] * w;
                    }
                    if (x1_ok) {
                        const double w = wx1 * wy0;
                        const std::uint8_t* p = row0 + static_cast<std::size_t>(ix1) * 4ULL;
                        sr += p[0] * w;
                        sg += p[1] * w;
                        sb += p[2] * w;
                        sa += p[3] * w;
                    }
                }
                if (row1) {
                    if (x0_ok) {
                        const double w = wx0 * wy1;
                        const std::uint8_t* p = row1 + static_cast<std::size_t>(ix0) * 4ULL;
                        sr += p[0] * w;
                        sg += p[1] * w;
                        sb += p[2] * w;
                        sa += p[3] * w;
                    }
                    if (x1_ok) {
                        const double w = wx1 * wy1;
                        const std::uint8_t* p = row1 + static_cast<std::size_t>(ix1) * 4ULL;
                        sr += p[0] * w;
                        sg += p[1] * w;
                        sb += p[2] * w;
                        sa += p[3] * w;
                    }
                }

                sa *= opacity;
                if (sa <= 0.001) {
                    continue;
                }
                sr *= opacity;
                sg *= opacity;
                sb *= opacity;

                std::uint8_t* dst = dst_row + static_cast<std::size_t>(dx) * 4ULL;
                const double inv_a = 1.0 - std::min(1.0, sa / 255.0);
                dst[0] = static_cast<std::uint8_t>(std::clamp(std::llround(sr + static_cast<double>(dst[0]) * inv_a), 0LL, 255LL));
                dst[1] = static_cast<std::uint8_t>(std::clamp(std::llround(sg + static_cast<double>(dst[1]) * inv_a), 0LL, 255LL));
                dst[2] = static_cast<std::uint8_t>(std::clamp(std::llround(sb + static_cast<double>(dst[2]) * inv_a), 0LL, 255LL));
                dst[3] = 255;
            }
        }
    }
}

nlohmann::json render_animation(const sister::animation::Manifest& manifest,
                                const sister::animation::Timeline& timeline,
                                const sister::animation::RenderPlan& plan,
                                const fs::path& assets_dir,
                                const fs::path& work_dir,
                                const fs::path& output_mp4,
                                const AnimationRenderCallbacks& callbacks) {
    // Ignore SIGPIPE so failed FFmpeg writes return EPIPE cleanly instead of terminating process.
    std::signal(SIGPIPE, SIG_IGN);

    fs::create_directories(work_dir);
    fs::permissions(work_dir, fs::perms::owner_all);
    fs::create_directories(output_mp4.parent_path());

    sister_media::MediaCapabilityManager manager;
    const auto ffmpeg_exe = sister_media::MediaCapabilityManager::executable("ffmpeg");
    const auto ffprobe_exe = sister_media::MediaCapabilityManager::executable("ffprobe");

    if (callbacks.progress) {
        callbacks.progress(0, timeline.total_frames, "Decodificando ativos de imagem e áudio");
    }

    std::unordered_map<std::string, RgbaImage> images;
    for (const auto& asset : manifest.assets) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            throw sister::animation::AnimationError(499, "cancelled", "Renderização cancelada pelo operador.");
        }
        if (asset.kind == "image") {
            images.emplace(asset.id, decode_image_asset(assets_dir / asset.path, work_dir, ffprobe_exe, ffmpeg_exe));
        }
    }

    const AudioMixReport audio_mix = mix_audio_tracks(manifest, timeline, assets_dir, work_dir, ffmpeg_exe);

    const fs::path tmp_mp4 = work_dir / "render.tmp.mp4";
    nlohmann::json policy = plan.media_policy;

    struct EncodingAttemptFailure : std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    nlohmann::json runtime_fallbacks = nlohmann::json::array();

    while (true) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            throw sister::animation::AnimationError(499, "cancelled", "Renderização cancelada pelo operador.");
        }

        const auto selection = manager.select(policy);
        std::error_code rm_ec;
        fs::remove(tmp_mp4, rm_ec);

        try {
            // IMPORTANT: Use -pixel_format rgba on rawvideo input so MediaCapabilityManager::apply
            // only strips the output -pix_fmt yuv420p when uploading to VA-API.
            std::vector<std::string> cmd = {
                ffmpeg_exe,
                "-hide_banner",
                "-y",
                "-threads",
                "1",
                "-filter_threads",
                "1",
                "-filter_complex_threads",
                "1",
                "-f",
                "rawvideo",
                "-pixel_format",
                "rgba",
                "-video_size",
                std::to_string(plan.target_width) + "x" + std::to_string(plan.target_height),
                "-framerate",
                std::to_string(plan.fps),
                "-i",
                "pipe:0",
            };
            if (audio_mix.has_audio) {
                cmd.insert(cmd.end(), {"-i", audio_mix.wav_path.string()});
            }
            cmd.insert(cmd.end(), {"-map", "0:v:0"});
            if (audio_mix.has_audio) {
                cmd.insert(cmd.end(), {"-map", "1:a:0", "-c:a", "aac", "-b:a", "192k", "-shortest"});
            } else {
                cmd.push_back("-an");
            }
            cmd.insert(cmd.end(), {"-pix_fmt", "yuv420p", "-map_metadata", "-1", "-movflags", "+faststart",
                                   tmp_mp4.string()});
            cmd = sister_media::MediaCapabilityManager::apply(std::move(cmd), selection);

            const fs::path out_log = work_dir / "ffmpeg.out";
            const fs::path err_log = work_dir / "ffmpeg.err";
            const int out_fd = open(out_log.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
            const int err_fd = open(err_log.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
            int in_pipe[2]{-1, -1};
            if (out_fd < 0 || err_fd < 0 || pipe(in_pipe) != 0) {
                if (out_fd >= 0) close(out_fd);
                if (err_fd >= 0) close(err_fd);
                if (in_pipe[0] >= 0) close(in_pipe[0]);
                if (in_pipe[1] >= 0) close(in_pipe[1]);
                throw std::runtime_error("Cannot open pipes for FFmpeg encode");
            }
            fcntl(in_pipe[0], F_SETFD, FD_CLOEXEC);
            fcntl(in_pipe[1], F_SETFD, FD_CLOEXEC);

            std::vector<char*> argv;
            argv.reserve(cmd.size() + 1);
            for (const auto& arg : cmd) {
                argv.push_back(const_cast<char*>(arg.c_str()));
            }
            argv.push_back(nullptr);

            const pid_t pid = fork();
            if (pid == 0) {
                setpgid(0, 0);
                dup2(in_pipe[0], 0);
                dup2(out_fd, 1);
                dup2(err_fd, 2);
                close(in_pipe[0]);
                close(in_pipe[1]);
                close(out_fd);
                close(err_fd);
                execv(argv[0], argv.data());
                _exit(127);
            }
            close(in_pipe[0]);
            close(out_fd);
            close(err_fd);
            if (pid < 0) {
                close(in_pipe[1]);
                throw std::runtime_error("Failed to start FFmpeg process");
            }
            setpgid(pid, pid);

            EVP_MD_CTX* md_ctx = EVP_MD_CTX_new();
            if (!md_ctx || EVP_DigestInit_ex(md_ctx, EVP_sha256(), nullptr) != 1) {
                if (md_ctx) EVP_MD_CTX_free(md_ctx);
                close(in_pipe[1]);
                kill(-pid, SIGKILL);
                int st = 0;
                waitpid(pid, &st, 0);
                throw std::runtime_error("Failed to initialize raw frame hash");
            }

            std::vector<std::uint8_t> frame_rgba;
            bool aborted_by_cancel = false;
            bool write_failed = false;

            for (int f = 0; f < timeline.total_frames; ++f) {
                if (callbacks.cancelled && callbacks.cancelled()) {
                    aborted_by_cancel = true;
                    break;
                }
                const auto& rf = timeline.resolve_frame(f);
                composite_frame(plan.target_width, plan.target_height, rf, plan.coord_scale_x, plan.coord_scale_y,
                                images, frame_rgba);
                EVP_DigestUpdate(md_ctx, frame_rgba.data(), frame_rgba.size());
                if (!write_all_pipe(in_pipe[1], frame_rgba.data(), frame_rgba.size(), pid, callbacks)) {
                    if (callbacks.cancelled && callbacks.cancelled()) {
                        aborted_by_cancel = true;
                    } else {
                        write_failed = true;
                    }
                    break;
                }
                if (callbacks.progress && (f == 0 || f + 1 == timeline.total_frames || (f + 1) % 6 == 0)) {
                    callbacks.progress(f + 1, timeline.total_frames,
                                       "Compondo e codificando quadro " + std::to_string(f + 1) + "/" +
                                           std::to_string(timeline.total_frames));
                }
            }

            close(in_pipe[1]);
            const std::string raw_frames_sha256 = hex_digest(md_ctx);
            EVP_MD_CTX_free(md_ctx);

            if (aborted_by_cancel) {
                kill(-pid, SIGKILL);
                int st = 0;
                waitpid(pid, &st, 0);
                throw sister::animation::AnimationError(499, "cancelled",
                                                        "Renderização cancelada pelo operador.");
            }

            int status = 0;
            const auto encode_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            while (waitpid(pid, &status, WNOHANG) == 0) {
                if (std::chrono::steady_clock::now() > encode_deadline ||
                    (callbacks.cancelled && callbacks.cancelled())) {
                    kill(-pid, SIGKILL);
                    waitpid(pid, &status, 0);
                    write_failed = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (callbacks.cancelled && callbacks.cancelled()) {
                throw sister::animation::AnimationError(499, "cancelled", "Renderização cancelada pelo operador.");
            }
            if (write_failed || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                const auto err_txt = read_text_file(err_log);
                throw EncodingAttemptFailure("FFmpeg encode failed: " + err_txt.substr(0, 600));
            }

            auto validation = manager.validate(tmp_mp4.string(), selection.container, selection.codec);
            if (!validation.value("valid", false)) {
                throw EncodingAttemptFailure("Media validation failed for encoded output");
            }

            const auto count_probe = sister::animation::run_subprocess(
                {ffprobe_exe, "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                 "stream=nb_read_frames,width,height", "-of", "json", tmp_mp4.string()},
                60);
            if (count_probe.at("exit_code").get<int>() != 0) {
                throw EncodingAttemptFailure("FFprobe frame count check failed");
            }
            const auto count_json = nlohmann::json::parse(count_probe.at("stdout").get<std::string>());
            const auto v_streams = count_json.value("streams", nlohmann::json::array());
            if (v_streams.empty()) {
                throw EncodingAttemptFailure("Missing video stream in encoded output");
            }
            const int out_w = v_streams.at(0).value("width", 0);
            const int out_h = v_streams.at(0).value("height", 0);
            const std::string nb_str = v_streams.at(0).value("nb_read_frames", "0");
            const int nb_frames = nb_str.empty() ? 0 : std::stoi(nb_str);
            if (out_w != plan.target_width || out_h != plan.target_height || nb_frames != timeline.total_frames) {
                throw EncodingAttemptFailure("Frame count or dimension mismatch in encoded output");
            }

            double audio_duration = 0.0;
            if (audio_mix.has_audio) {
                const auto a_probe = sister::animation::run_subprocess(
                    {ffprobe_exe, "-v", "error", "-select_streams", "a:0", "-show_entries",
                     "stream=codec_name,duration", "-of", "json", tmp_mp4.string()},
                    30);
                if (a_probe.at("exit_code").get<int>() != 0) {
                    throw EncodingAttemptFailure("Missing audio stream after mux");
                }
                const auto a_json = nlohmann::json::parse(a_probe.at("stdout").get<std::string>());
                const auto a_streams = a_json.value("streams", nlohmann::json::array());
                if (a_streams.empty()) {
                    throw EncodingAttemptFailure("No audio stream in muxed output");
                }
                try {
                    audio_duration = std::stod(a_streams.at(0).value("duration", "0"));
                } catch (...) {
                    audio_duration = 0.0;
                }
                const double frame_tol = 1.0 / static_cast<double>(timeline.fps) + 0.01;
                if (std::abs(audio_duration - timeline.duration_seconds) > frame_tol) {
                    throw EncodingAttemptFailure("Audio duration outside 1-frame tolerance");
                }
            }

            fs::rename(tmp_mp4, output_mp4);
            fs::permissions(output_mp4, fs::perms::owner_read | fs::perms::owner_write);

            auto provenance = manager.provenance(selection);
            provenance["validation"] = validation;
            if (!runtime_fallbacks.empty()) {
                provenance["runtime_fallbacks"] = runtime_fallbacks;
            }
            write_atomic_file(output_mp4.string() + ".media.json", provenance.dump(2) + "\n");

            return {
                {"schema", "sister.animation-render-report/1.0"},
                {"mode", plan.mode == sister::animation::RenderMode::Preview ? "preview" : "final"},
                {"backend", "ffmpeg-cpp20-layered"},
                {"width", plan.target_width},
                {"height", plan.target_height},
                {"fps", plan.fps},
                {"frames", timeline.total_frames},
                {"duration_seconds", timeline.duration_seconds},
                {"raw_frames_sha256", raw_frames_sha256},
                {"animation_schema", manifest.schema},
                {"output_sha256", sister::animation::sha256_file(output_mp4)},
                {"output_bytes", fs::file_size(output_mp4)},
                {"encoder", selection.encoder},
                {"codec", selection.codec},
                {"container", selection.container},
                {"device", selection.device},
                {"audio",
                 {{"present", audio_mix.has_audio},
                  {"tracks_mixed", audio_mix.tracks_mixed},
                  {"duration_seconds", audio_duration},
                  {"peak_before_clip", audio_mix.peak_before_clip},
                  {"clipped_samples", audio_mix.clipped_samples}}},
                {"media_provenance", provenance},
            };
        } catch (const EncodingAttemptFailure& err) {
            if (!policy.contains("exclude") || !policy["exclude"].is_array()) {
                policy["exclude"] = nlohmann::json::array();
            }
            policy["exclude"].push_back(selection.encoder + "@" + selection.device);
            runtime_fallbacks.push_back(
                {{"encoder", selection.encoder}, {"device", selection.device}, {"reason", err.what()}});
        }
    }
}

} // namespace sister_video
