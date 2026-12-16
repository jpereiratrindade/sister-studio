#include "pack.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <boost/json.hpp>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <thread>

namespace learning {
namespace j = boost::json;
namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxAudioBytes = 8 * 1024 * 1024;
constexpr size_t kMaxPackParts = 2500;
constexpr size_t kMaxPackExpandedBytes = 128 * 1024 * 1024;

uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

bool safe_rel_path(const std::string& p) {
  if (p.empty() || p.size() > 256 || p.front() == '/' ||
      p.find('\0') != std::string::npos || p.find('\\') != std::string::npos) {
    return false;
  }
  size_t pos = 0;
  while (pos <= p.size()) {
    auto next = p.find('/', pos);
    auto seg = next == std::string::npos ? p.substr(pos) : p.substr(pos, next - pos);
    if (seg.empty() || seg == "." || seg == "..") return false;
    if (next == std::string::npos) break;
    pos = next + 1;
  }
  return true;
}

std::string jstr(const j::object& o, const char* key, const std::string& fallback = "") {
  auto* p = o.if_contains(key);
  if (!p) return fallback;
  if (!p->is_string()) throw std::runtime_error(std::string("Campo textual inválido: ") + key);
  return std::string(p->as_string());
}

int64_t jnum(const j::object& o, const char* key, int64_t fallback = 0) {
  auto* p = o.if_contains(key);
  if (!p) return fallback;
  if (!p->is_int64()) throw std::runtime_error(std::string("Campo numérico inválido: ") + key);
  return p->as_int64();
}

la_ssize_t zip_write_cb(struct archive*, void* client_data, const void* buffer, size_t length) {
  auto* out = static_cast<std::string*>(client_data);
  out->append(static_cast<const char*>(buffer), length);
  return static_cast<la_ssize_t>(length);
}

void write_zip_entry(struct archive* a, const std::string& name, const std::string& content) {
  std::unique_ptr<archive_entry, decltype(&archive_entry_free)> e(archive_entry_new(), archive_entry_free);
  archive_entry_set_pathname(e.get(), name.c_str());
  archive_entry_set_size(e.get(), static_cast<la_int64_t>(content.size()));
  archive_entry_set_filetype(e.get(), AE_IFREG);
  archive_entry_set_perm(e.get(), 0644);
  if (archive_write_header(a, e.get()) != ARCHIVE_OK) {
    throw std::runtime_error("Falha ao escrever cabeçalho ZIP");
  }
  size_t off = 0;
  while (off < content.size()) {
    auto written = archive_write_data(a, content.data() + off, content.size() - off);
    if (written <= 0) throw std::runtime_error("Falha ao gravar conteúdo ZIP");
    off += static_cast<size_t>(written);
  }
}

}  // namespace

std::string sha256_hex(std::string_view data) {
  static constexpr std::array<uint32_t, 64> k = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
      0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
      0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
      0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
      0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
      0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  std::array<uint32_t, 8> h = {
      0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

  std::vector<uint8_t> buf(data.begin(), data.end());
  const uint64_t bit_len = static_cast<uint64_t>(buf.size()) * 8ULL;
  buf.push_back(0x80);
  while (buf.size() % 64 != 56) buf.push_back(0);
  for (int i = 7; i >= 0; --i) {
    buf.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xffu));
  }

  for (size_t chunk = 0; chunk < buf.size(); chunk += 64) {
    std::array<uint32_t, 64> w{};
    for (size_t i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(buf[chunk + i * 4]) << 24) |
             (static_cast<uint32_t>(buf[chunk + i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(buf[chunk + i * 4 + 2]) << 8) |
             static_cast<uint32_t>(buf[chunk + i * 4 + 3]);
    }
    for (size_t i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto [a, b, c, d, e, f, g, hh] = h;
    for (size_t i = 0; i < 64; ++i) {
      const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch = (e & f) ^ ((~e) & g);
      const uint32_t temp1 = hh + S1 + ch + k[i] + w[i];
      const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t temp2 = S0 + maj;
      hh = g; g = f; f = e; e = d + temp1;
      d = c; c = b; b = a; a = temp1 + temp2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }

  static constexpr char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(64);
  for (uint32_t v : h) {
    for (int i = 7; i >= 0; --i) {
      out.push_back(hex[(v >> (i * 4)) & 0xfu]);
    }
  }
  return out;
}

std::string detect_audio_mime(std::string_view bytes) {
  if (bytes.size() >= 44 && bytes.substr(0, 4) == "RIFF" && bytes.substr(8, 4) == "WAVE") {
    return "audio/wav";
  }
  if (bytes.size() >= 64 && bytes.substr(0, 4) == "OggS") {
    return "audio/ogg";
  }
  return "";
}

bool audio_ok(std::string_view bytes, std::string_view mime) {
  if (bytes.empty() || bytes.size() > kMaxAudioBytes) return false;
  auto detected = detect_audio_mime(bytes);
  return !detected.empty() && detected == mime;
}

std::pair<std::string, std::string> transcode_wav_to_opus(
    const std::string& wav_bytes,
    const fs::path& tmp_dir) {
  if (!audio_ok(wav_bytes, "audio/wav")) {
    throw std::runtime_error("WAV inválido para conversão");
  }
  std::error_code ec;
  fs::create_directories(tmp_dir, ec);
  const auto stamp = std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
  const auto in_path = tmp_dir / ("conv-" + stamp + ".wav");
  const auto out_path = tmp_dir / ("conv-" + stamp + ".ogg");
  struct Cleanup {
    fs::path a, b;
    ~Cleanup() {
      std::error_code e;
      fs::remove(a, e);
      fs::remove(b, e);
    }
  } guard{in_path, out_path};

  {
    std::ofstream f(in_path, std::ios::binary);
    if (!f) return {wav_bytes, "audio/wav"};
    f.write(wav_bytes.data(), static_cast<std::streamsize>(wav_bytes.size()));
    if (!f) return {wav_bytes, "audio/wav"};
  }

  pid_t pid = fork();
  if (pid < 0) return {wav_bytes, "audio/wav"};
  if (pid == 0) {
    int nullfd = open("/dev/null", O_RDWR);
    if (nullfd >= 0) {
      dup2(nullfd, STDIN_FILENO);
      dup2(nullfd, STDOUT_FILENO);
      dup2(nullfd, STDERR_FILENO);
      if (nullfd > STDERR_FILENO) close(nullfd);
    }
    const std::string in_s = in_path.string();
    const std::string out_s = out_path.string();
    const char* argv[] = {
        "ffmpeg", "-nostdin", "-v", "error", "-y",
        "-i", in_s.c_str(),
        "-c:a", "libopus", "-b:a", "48k", "-vbr", "on", "-application", "voip",
        out_s.c_str(),
        nullptr};
    execvp("ffmpeg", const_cast<char* const*>(argv));
    _exit(127);
  }

  int status = 0;
  bool done = false;
  for (int i = 0; i < 300; ++i) {
    auto r = waitpid(pid, &status, WNOHANG);
    if (r == pid) { done = true; break; }
    if (r < 0) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  if (!done) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return {wav_bytes, "audio/wav"};
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !fs::is_regular_file(out_path)) {
    return {wav_bytes, "audio/wav"};
  }
  std::ifstream f(out_path, std::ios::binary);
  if (!f) return {wav_bytes, "audio/wav"};
  std::string ogg((std::istreambuf_iterator<char>(f)), {});
  if (!audio_ok(ogg, "audio/ogg")) return {wav_bytes, "audio/wav"};
  return {std::move(ogg), "audio/ogg"};
}

std::string write_pronunciation_pack(const std::vector<PackEntry>& items) {
  std::string out;
  std::unique_ptr<archive, decltype(&archive_write_free)> a(archive_write_new(), archive_write_free);
  if (!a) throw std::runtime_error("Falha ao inicializar escritor ZIP");
  if (archive_write_set_format_zip(a.get()) != ARCHIVE_OK) {
    throw std::runtime_error("Formato ZIP indisponível");
  }
  if (archive_write_open(a.get(), &out, nullptr, zip_write_cb, nullptr) != ARCHIVE_OK) {
    throw std::runtime_error("Falha ao abrir buffer ZIP");
  }

  j::array manifest_items;
  std::set<std::string> written_files;
  for (const auto& item : items) {
    const auto digest = sha256_hex(item.audio);
    const std::string ext = item.mime == "audio/ogg" ? "ogg" : "wav";
    const std::string rel = "audio/" + digest + "_" + item.variant + "." + ext;
    if (written_files.insert(rel).second) {
      write_zip_entry(a.get(), rel, item.audio);
    }
    manifest_items.emplace_back(j::object{
        {"text", item.text},
        {"variant", item.variant},
        {"status", item.status},
        {"mime", item.mime},
        {"file", rel},
        {"sha256", digest},
        {"engine", item.engine},
        {"model", item.model},
        {"speaker", item.speaker},
        {"language", item.language},
        {"instruct", item.instruct},
        {"source_kind", item.source_kind},
        {"note", item.note},
        {"created_at", item.created_at},
        {"reviewed_at", item.reviewed_at},
    });
  }

  const std::string manifest = j::serialize(j::object{
      {"schema", "sister.learning.pronunciations/1"},
      {"items", std::move(manifest_items)},
  });
  write_zip_entry(a.get(), "manifest.json", manifest);
  if (archive_write_close(a.get()) != ARCHIVE_OK) {
    throw std::runtime_error("Falha ao finalizar pacote ZIP");
  }
  return out;
}

std::vector<PackEntry> read_pronunciation_pack(std::string_view zip_bytes) {
  std::unique_ptr<archive, decltype(&archive_read_free)> a(archive_read_new(), archive_read_free);
  if (!a) throw std::runtime_error("Falha ao inicializar leitor ZIP");
  archive_read_support_filter_none(a.get());
  archive_read_support_format_zip(a.get());
  if (archive_read_open_memory(a.get(), zip_bytes.data(), zip_bytes.size()) != ARCHIVE_OK) {
    throw std::runtime_error("Pacote de pronúncias inválido");
  }

  std::map<std::string, std::string> files;
  archive_entry* e = nullptr;
  size_t total = 0;
  size_t count = 0;
  int rc = ARCHIVE_OK;
  while ((rc = archive_read_next_header(a.get(), &e)) == ARCHIVE_OK) {
    if (++count > kMaxPackParts) throw std::runtime_error("Pacote excede limite de arquivos");
    const char* raw = archive_entry_pathname(e);
    std::string p = raw ? raw : "";
    if (archive_entry_filetype(e) != AE_IFREG) {
      archive_read_data_skip(a.get());
      continue;
    }
    if (!safe_rel_path(p)) throw std::runtime_error("Caminho inválido no pacote");
    const size_t part_limit = p == "manifest.json" ? (32 * 1024 * 1024) : kMaxAudioBytes;
    std::string s;
    std::array<char, 8192> buf{};
    la_ssize_t n = 0;
    while ((n = archive_read_data(a.get(), buf.data(), buf.size())) > 0) {
      total += static_cast<size_t>(n);
      if (total > kMaxPackExpandedBytes || s.size() + static_cast<size_t>(n) > part_limit) {
        throw std::runtime_error("Pacote excede limite de tamanho");
      }
      s.append(buf.data(), static_cast<size_t>(n));
    }
    if (n < 0 || !files.emplace(p, std::move(s)).second) {
      throw std::runtime_error("Entrada inválida ou duplicada no pacote");
    }
  }
  if (rc != ARCHIVE_EOF) throw std::runtime_error("Pacote ZIP truncado");

  auto mit = files.find("manifest.json");
  if (mit == files.end()) throw std::runtime_error("Pacote sem manifest.json");
  boost::system::error_code ec;
  auto parsed = j::parse(mit->second, ec);
  if (ec || !parsed.is_object()) throw std::runtime_error("manifest.json inválido");
  const auto& root = parsed.as_object();
  if (jstr(root, "schema") != "sister.learning.pronunciations/1") {
    throw std::runtime_error("Versão de pacote incompatível");
  }
  auto* items_v = root.if_contains("items");
  if (!items_v || !items_v->is_array()) throw std::runtime_error("Lista de pronúncias ausente");
  const auto& arr = items_v->as_array();
  if (arr.size() > 2000) throw std::runtime_error("Pacote excede limite de pronúncias");

  std::vector<PackEntry> result;
  result.reserve(arr.size());
  std::set<std::pair<std::string, std::string>> seen;
  for (const auto& item_v : arr) {
    if (!item_v.is_object()) throw std::runtime_error("Item inválido no manifesto");
    const auto& o = item_v.as_object();
    PackEntry entry;
    entry.text = jstr(o, "text");
    entry.variant = jstr(o, "variant", "normal");
    entry.status = jstr(o, "status", "pending_review");
    entry.mime = jstr(o, "mime");
    const auto file = jstr(o, "file");
    const auto expected_sha = jstr(o, "sha256");
    entry.engine = jstr(o, "engine");
    entry.model = jstr(o, "model");
    entry.speaker = jstr(o, "speaker");
    entry.language = jstr(o, "language", "Chinese");
    entry.instruct = jstr(o, "instruct");
    entry.source_kind = jstr(o, "source_kind", "imported_pack");
    entry.note = jstr(o, "note");
    entry.created_at = jnum(o, "created_at", 0);
    entry.reviewed_at = jnum(o, "reviewed_at", 0);

    if (entry.text.empty() || entry.text.size() > 8192 ||
        entry.text.find('\0') != std::string::npos ||
        (entry.variant != "normal" && entry.variant != "slow") ||
        (entry.status != "approved" && entry.status != "pending_review" && entry.status != "rejected") ||
        !safe_rel_path(file) || !seen.emplace(entry.text, entry.variant).second) {
      throw std::runtime_error("Metadados inválidos no manifesto de pronúncias");
    }
    auto fit = files.find(file);
    if (fit == files.end()) throw std::runtime_error("Áudio ausente no pacote: " + file);
    if (!audio_ok(fit->second, entry.mime)) {
      throw std::runtime_error("Áudio inválido ou incompatível no pacote: " + file);
    }
    if (!expected_sha.empty() && sha256_hex(fit->second) != expected_sha) {
      throw std::runtime_error("Integridade SHA-256 inválida no pacote: " + file);
    }
    entry.audio = fit->second;
    result.push_back(std::move(entry));
  }
  return result;
}

}  // namespace learning

