#include "pack.hpp"
#include "xlsx.hpp"

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/json/src.hpp>
#include <fcntl.h>
#include <signal.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace j = boost::json;
namespace http = boost::beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
namespace fs = std::filesystem;

constexpr int kPort = 18015;
constexpr auto kOrigin = "http://127.0.0.1:18015";
constexpr size_t kMaxBody = 128 * 1024 * 1024;
constexpr int64_t kMaxPronunciationLibraryBytes = 128LL * 1024 * 1024;
constexpr size_t kMaxBackupHexAudioBytes = 24 * 1024 * 1024;

struct Bad : std::runtime_error {
  using runtime_error::runtime_error;
};
struct Conflict : std::runtime_error {
  using runtime_error::runtime_error;
};

static const std::array<const char*, 12> kFields = {
    "kind", "hanzi", "pinyin", "pt", "example", "example_pt",
    "list", "class_related", "source_progress", "topic", "structure", "note"};
static const std::set<std::string> kModes = {
    "pinyin_pt", "pt_pinyin", "hanzi_pt", "pt_hanzi", "example_pt", "audio_pt"};
static const std::set<std::string> kEngines = {
    "qwen3-tts-0.6b-customvoice", "qwen3-tts-1.7b-customvoice"};
static const std::set<std::string> kSpeakers = {"Serena", "Vivian", "Uncle_Fu"};
static const std::set<std::string> kStatuses = {"approved", "pending_review", "rejected"};
static const std::set<std::string> kVariants = {"normal", "slow"};

static int64_t now_epoch() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

static std::string str(const j::object& o, const char* key) {
  auto* p = o.if_contains(key);
  if (!p || !p->is_string()) throw Bad(std::string("Campo textual inválido: ") + key);
  return std::string(p->as_string());
}

static std::string opt_str(const j::object& o, const char* key, const std::string& fallback = "") {
  auto* p = o.if_contains(key);
  if (!p) return fallback;
  if (!p->is_string()) throw Bad(std::string("Campo textual inválido: ") + key);
  return std::string(p->as_string());
}

static int64_t num(const j::object& o, const char* key) {
  auto* p = o.if_contains(key);
  if (!p || !p->is_int64()) throw Bad(std::string("Campo numérico inválido: ") + key);
  return p->as_int64();
}

static int64_t opt_num(const j::object& o, const char* key, int64_t fallback) {
  auto* p = o.if_contains(key);
  if (!p) return fallback;
  if (!p->is_int64()) throw Bad(std::string("Campo numérico inválido: ") + key);
  return p->as_int64();
}

static bool opt_bool(const j::object& o, const char* key, bool fallback = false) {
  auto* p = o.if_contains(key);
  if (!p) return fallback;
  if (!p->is_bool()) throw Bad(std::string("Campo booleano inválido: ") + key);
  return p->as_bool();
}

static int64_t positive(const j::object& o, const char* key) {
  auto n = num(o, key);
  if (n < 1) throw Bad("Identificador inválido");
  return n;
}

static j::object obj(const j::value& v) {
  if (!v.is_object()) throw Bad("Objeto JSON esperado");
  return v.as_object();
}

static j::array arr(const j::object& o, const char* key) {
  auto* p = o.if_contains(key);
  if (!p || !p->is_array()) throw Bad(std::string("Lista inválida: ") + key);
  return p->as_array();
}

static j::value parse_json(const std::string& s) {
  boost::system::error_code ec;
  auto v = j::parse(s, ec);
  if (ec) throw Bad("JSON inválido");
  return v;
}

static j::object entry_from(const j::object& in) {
  j::object out;
  for (auto k : kFields) {
    auto s = str(in, k);
    if (s.size() > 8192 || s.find('\0') != std::string::npos) {
      throw Bad("Campo excede limite ou contém NUL");
    }
    out[k] = s;
  }
  auto kind = str(out, "kind");
  if ((kind != "word" && kind != "grammar") || str(out, "hanzi").empty() ||
      str(out, "pinyin").empty() || str(out, "pt").empty() ||
      (kind == "grammar" && str(out, "topic").empty())) {
    throw Bad("Registro incompleto");
  }
  return out;
}

static std::string entry_key(const j::object& e) {
  return str(e, "kind") == "word" ? "w:" + str(e, "hanzi")
                                  : "g:" + str(e, "topic") + "\n" + str(e, "hanzi");
}

static std::string unhex(const std::string& s) {
  if (s.size() % 2 || s.size() > 16 * 1024 * 1024) throw Bad("Áudio de backup inválido");
  auto val = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    throw Bad("Áudio de backup inválido");
  };
  std::string out;
  out.reserve(s.size() / 2);
  for (size_t i = 0; i < s.size(); i += 2) {
    out.push_back(static_cast<char>(val(s[i]) * 16 + val(s[i + 1])));
  }
  return out;
}

static std::string to_hex(std::string_view bytes) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (unsigned char c : bytes) {
    out.push_back(hex[(c >> 4) & 0xfu]);
    out.push_back(hex[c & 0xfu]);
  }
  return out;
}

static std::string readfile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("Arquivo ausente");
  return {std::istreambuf_iterator<char>(f), {}};
}

static void validate_text_key(const std::string& text) {
  if (text.empty() || text.size() > 8192 || text.find('\0') != std::string::npos) {
    throw Bad("Texto inválido para pronúncia");
  }
}

struct Stmt {
  sqlite3_stmt* p = nullptr;
  sqlite3* db;
  Stmt(sqlite3* d, const char* sql) : db(d) {
    if (sqlite3_prepare_v2(db, sql, -1, &p, nullptr) != SQLITE_OK) {
      throw std::runtime_error(sqlite3_errmsg(db));
    }
  }
  ~Stmt() { sqlite3_finalize(p); }
  Stmt(const Stmt&) = delete;
  void text(int i, const std::string& v) {
    if (sqlite3_bind_text(p, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT) != SQLITE_OK) {
      throw std::runtime_error("bind");
    }
  }
  void number(int i, int64_t v) {
    if (sqlite3_bind_int64(p, i, v) != SQLITE_OK) throw std::runtime_error("bind");
  }
  void blob(int i, const std::string& v) {
    if (sqlite3_bind_blob(p, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT) != SQLITE_OK) {
      throw std::runtime_error("bind");
    }
  }
  bool step() {
    auto rc = sqlite3_step(p);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    throw std::runtime_error(sqlite3_errmsg(db));
  }
  int64_t n(int i) { return sqlite3_column_int64(p, i); }
  std::string s(int i) {
    auto* a = sqlite3_column_text(p, i);
    return a ? std::string(reinterpret_cast<const char*>(a), sqlite3_column_bytes(p, i)) : "";
  }
  std::string bytes(int i) {
    auto* a = sqlite3_column_blob(p, i);
    return a ? std::string(reinterpret_cast<const char*>(a), sqlite3_column_bytes(p, i)) : "";
  }
};

struct DB {
  fs::path data_dir;
  fs::path seed_path;
  sqlite3* db = nullptr;
  std::mutex mu;

  DB(const fs::path& dir, fs::path seed) : data_dir(dir), seed_path(std::move(seed)) {
    fs::create_directories(dir);
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace);
    if (sqlite3_open((dir / "learning.sqlite3").c_str(), &db) != SQLITE_OK) {
      throw std::runtime_error("Não foi possível abrir SQLite");
    }
    sqlite3_busy_timeout(db, 3000);
    exec("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;");
    int64_t user_version = 0;
    {
      Stmt s(db, "PRAGMA user_version");
      s.step();
      user_version = s.n(0);
    }
    if (user_version > 2) throw std::runtime_error("Banco de versão futura");

    exec(
        "CREATE TABLE IF NOT EXISTS entries("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  identity TEXT NOT NULL UNIQUE,"
        "  data TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS progress("
        "  entry_id INTEGER NOT NULL REFERENCES entries(id) ON DELETE CASCADE,"
        "  mode TEXT NOT NULL,"
        "  attempts INTEGER NOT NULL,"
        "  correct INTEGER NOT NULL,"
        "  streak INTEGER NOT NULL,"
        "  due INTEGER NOT NULL,"
        "  last INTEGER NOT NULL,"
        "  PRIMARY KEY(entry_id,mode));"
        "CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS pronunciations("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  text TEXT NOT NULL,"
        "  variant TEXT NOT NULL DEFAULT 'normal',"
        "  status TEXT NOT NULL DEFAULT 'pending_review',"
        "  mime TEXT NOT NULL DEFAULT 'audio/ogg',"
        "  audio BLOB NOT NULL,"
        "  engine TEXT NOT NULL DEFAULT '',"
        "  model TEXT NOT NULL DEFAULT '',"
        "  speaker TEXT NOT NULL DEFAULT '',"
        "  language TEXT NOT NULL DEFAULT 'Chinese',"
        "  instruct TEXT NOT NULL DEFAULT '',"
        "  source_kind TEXT NOT NULL DEFAULT 'generated',"
        "  note TEXT NOT NULL DEFAULT '',"
        "  created_at INTEGER NOT NULL,"
        "  reviewed_at INTEGER NOT NULL DEFAULT 0,"
        "  UNIQUE(text, variant));");

    if (user_version == 1) {
      migrate_v1_to_v2();
    } else if (user_version == 0) {
      exec("PRAGMA user_version=2;");
    }
  }

  ~DB() { sqlite3_close(db); }

  void exec(const char* sql) {
    char* error = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &error) != SQLITE_OK) {
      std::string s = error ? error : "SQLite";
      sqlite3_free(error);
      throw std::runtime_error(s);
    }
  }

  template <class F>
  auto tx(F f) {
    exec("BEGIN IMMEDIATE");
    try {
      auto r = f();
      exec("COMMIT");
      return r;
    } catch (...) {
      exec("ROLLBACK");
      throw;
    }
  }

  void migrate_v1_to_v2() {
    tx([&] {
      bool has_audio_table = false;
      {
        Stmt chk(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='audio'");
        has_audio_table = chk.step();
      }
      if (has_audio_table) {
        const auto ts = now_epoch();
        std::vector<std::pair<std::string, std::string>> legacy;
        {
          Stmt q(db, "SELECT e.data, a.wav FROM audio a JOIN entries e ON e.id = a.entry_id");
          while (q.step()) {
            auto data = obj(parse_json(q.s(0)));
            auto hanzi = opt_str(data, "hanzi");
            auto wav = q.bytes(1);
            auto mime = learning::detect_audio_mime(wav);
            if (!hanzi.empty() && !mime.empty() && learning::audio_ok(wav, mime)) {
              legacy.emplace_back(std::move(hanzi), std::move(wav));
            }
          }
        }
        for (const auto& [hanzi, wav] : legacy) {
          const auto mime = learning::detect_audio_mime(wav);
          Stmt ins(
              db,
              "INSERT INTO pronunciations(text,variant,status,mime,audio,engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at) "
              "VALUES(?,'normal','approved',?,?, 'manual','manual','','Chinese','','manual_upload','Migrado da versão anterior',?,?) "
              "ON CONFLICT(text,variant) DO NOTHING");
          ins.text(1, hanzi);
          ins.text(2, mime);
          ins.blob(3, wav);
          ins.number(4, ts);
          ins.number(5, ts);
          ins.step();
        }
        exec("DROP TABLE IF EXISTS audio;");
      }
      exec("PRAGMA user_version=2;");
      return 0;
    });
  }

  bool exists(int64_t id) {
    Stmt s(db, "SELECT id FROM entries WHERE id=?");
    s.number(1, id);
    return s.step();
  }

  bool pronunciation_exists(int64_t pid) {
    Stmt s(db, "SELECT id FROM pronunciations WHERE id=?");
    s.number(1, pid);
    return s.step();
  }

  int64_t find(const std::string& k) {
    Stmt s(db, "SELECT id FROM entries WHERE identity=?");
    s.text(1, k);
    return s.step() ? s.n(0) : 0;
  }

  void setmeta(const char* k, const j::value& v) {
    Stmt s(db, "INSERT INTO meta VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v");
    s.text(1, k);
    s.text(2, j::serialize(v));
    s.step();
  }

  j::value getmeta(const char* k) {
    Stmt s(db, "SELECT v FROM meta WHERE k=?");
    s.text(1, k);
    return s.step() ? parse_json(s.s(0)) : j::object{};
  }

  int64_t save(const j::object& e, int64_t id = 0) {
    auto k = entry_key(e);
    auto existing = find(k);
    if (id && existing && existing != id) throw Conflict("Registro com essa identidade já existe");
    if (id) {
      if (!exists(id)) throw Bad("Registro não encontrado");
      Stmt s(db, "UPDATE entries SET identity=?,data=? WHERE id=?");
      s.text(1, k);
      s.text(2, j::serialize(e));
      s.number(3, id);
      s.step();
    } else {
      Stmt s(db, "INSERT INTO entries(identity,data) VALUES(?,?)");
      s.text(1, k);
      s.text(2, j::serialize(e));
      s.step();
      id = sqlite3_last_insert_rowid(db);
    }
    return id;
  }

  std::pair<std::string, std::string> entry_texts(int64_t id) {
    Stmt s(db, "SELECT data FROM entries WHERE id=?");
    s.number(1, id);
    if (!s.step()) throw Bad("Registro não encontrado");
    auto a = obj(parse_json(s.s(0)));
    return {opt_str(a, "hanzi"), opt_str(a, "example")};
  }

  void upsert_pronunciation_tx(const learning::PackEntry& p) {
    validate_text_key(p.text);
    if (!kVariants.contains(p.variant)) throw Bad("Variante inválida");
    if (!kStatuses.contains(p.status)) throw Bad("Status de pronúncia inválido");
    if (!learning::audio_ok(p.audio, p.mime)) throw Bad("Selecione WAV ou OGG válido de até 8 MiB");

    Stmt t(db, "SELECT COALESCE(sum(length(audio)),0) FROM pronunciations WHERE NOT (text=? AND variant=?)");
    t.text(1, p.text);
    t.text(2, p.variant);
    t.step();
    if (t.n(0) + static_cast<int64_t>(p.audio.size()) > kMaxPronunciationLibraryBytes) {
      throw Bad("Limite total da biblioteca de pronúncias (128 MiB) atingido");
    }

    const int64_t created = p.created_at > 0 ? p.created_at : now_epoch();
    const int64_t reviewed = p.status == "approved" || p.status == "rejected"
                                 ? (p.reviewed_at > 0 ? p.reviewed_at : now_epoch())
                                 : p.reviewed_at;
    Stmt q(
        db,
        "INSERT INTO pronunciations(text,variant,status,mime,audio,engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at) "
        "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(text,variant) DO UPDATE SET "
        "status=excluded.status, mime=excluded.mime, audio=excluded.audio, engine=excluded.engine, "
        "model=excluded.model, speaker=excluded.speaker, language=excluded.language, instruct=excluded.instruct, "
        "source_kind=excluded.source_kind, note=excluded.note, created_at=excluded.created_at, reviewed_at=excluded.reviewed_at");
    q.text(1, p.text);
    q.text(2, p.variant);
    q.text(3, p.status);
    q.text(4, p.mime);
    q.blob(5, p.audio);
    q.text(6, p.engine);
    q.text(7, p.model);
    q.text(8, p.speaker);
    q.text(9, p.language.empty() ? "Chinese" : p.language);
    q.text(10, p.instruct);
    q.text(11, p.source_kind.empty() ? "generated" : p.source_kind);
    q.text(12, p.note);
    q.number(13, created);
    q.number(14, reviewed);
    q.step();
  }

  void save_manual_audio(int64_t entry_id, const std::string& slot, const std::string& variant, const std::string& bytes) {
    if (slot != "main" && slot != "example") throw Bad("Slot de áudio inválido");
    if (!kVariants.contains(variant)) throw Bad("Variante inválida");
    const auto mime = learning::detect_audio_mime(bytes);
    if (mime.empty() || !learning::audio_ok(bytes, mime)) {
      throw Bad("Selecione arquivo WAV ou OGG válido de até 8 MiB");
    }
    auto [hanzi, example] = entry_texts(entry_id);
    const std::string& target = (slot == "example") ? example : hanzi;
    if (target.empty()) throw Bad("Este registro não possui texto de exemplo");
    const auto ts = now_epoch();
    learning::PackEntry p{
        target, variant, "approved", mime, bytes, "manual", "manual", "", "Chinese", "",
        "manual_upload", "", ts, ts};
    tx([&] {
      upsert_pronunciation_tx(p);
      return 0;
    });
  }

  void replace_pronunciation_audio(int64_t pid, const std::string& bytes) {
    const auto mime = learning::detect_audio_mime(bytes);
    if (mime.empty() || !learning::audio_ok(bytes, mime)) {
      throw Bad("Selecione arquivo WAV ou OGG válido de até 8 MiB");
    }
    tx([&] {
      Stmt q(db, "SELECT text, variant FROM pronunciations WHERE id=?");
      q.number(1, pid);
      if (!q.step()) throw Bad("Pronúncia não encontrada");
      const auto ts = now_epoch();
      learning::PackEntry p{
          q.s(0), q.s(1), "approved", mime, bytes, "manual", "manual", "", "Chinese", "",
          "manual_upload", "", ts, ts};
      upsert_pronunciation_tx(p);
      return 0;
    });
  }

  j::object review_pronunciation(int64_t pid, const std::string& status, const std::string& note) {
    if (!kStatuses.contains(status)) throw Bad("Status de revisão inválido");
    if (note.size() > 1024 || note.find('\0') != std::string::npos) throw Bad("Observação inválida");
    return tx([&] {
      if (!pronunciation_exists(pid)) throw Bad("Pronúncia não encontrada");
      const int64_t reviewed = (status == "approved" || status == "rejected") ? now_epoch() : 0;
      Stmt q(db, "UPDATE pronunciations SET status=?, note=?, reviewed_at=? WHERE id=?");
      q.text(1, status);
      q.text(2, note);
      q.number(3, reviewed);
      q.number(4, pid);
      q.step();
      return j::object{{"id", pid}, {"status", status}, {"note", note}, {"reviewed_at", reviewed}};
    });
  }

  std::pair<std::string, std::string> approved_audio_for_entry(
      int64_t entry_id, const std::string& slot, const std::string& variant) {
    if (slot != "main" && slot != "example") throw Bad("Slot inválido");
    if (!kVariants.contains(variant)) throw Bad("Variante inválida");
    auto [hanzi, example] = entry_texts(entry_id);
    const std::string& target = (slot == "example") ? example : hanzi;
    if (target.empty()) return {"", ""};
    Stmt q(db, "SELECT mime, audio FROM pronunciations WHERE text=? AND variant=? AND status='approved'");
    q.text(1, target);
    q.text(2, variant);
    if (!q.step()) return {"", ""};
    return {q.s(0), q.bytes(1)};
  }

  std::pair<std::string, std::string> pronunciation_audio_by_id(int64_t pid) {
    Stmt q(db, "SELECT mime, audio FROM pronunciations WHERE id=?");
    q.number(1, pid);
    if (!q.step()) return {"", ""};
    return {q.s(0), q.bytes(1)};
  }

  j::object state() {
    std::unordered_map<std::string, std::string> normal_status;
    std::set<std::string> slow_approved;
    int64_t total_pronunciations = 0;
    int64_t total_bytes = 0;
    int64_t approved_audio = 0, pending_audio = 0, rejected_audio = 0;
    {
      Stmt ps(db, "SELECT text, variant, status, length(audio) FROM pronunciations");
      while (ps.step()) {
        ++total_pronunciations;
        total_bytes += ps.n(3);
        const auto txt = ps.s(0);
        const auto var = ps.s(1);
        const auto st = ps.s(2);
        if (st == "approved") ++approved_audio;
        else if (st == "pending_review") ++pending_audio;
        else if (st == "rejected") ++rejected_audio;

        if (var == "normal") {
          normal_status[txt] = st;
        } else if (var == "slow" && st == "approved") {
          slow_approved.insert(txt);
        }
      }
    }

    j::array entries;
    std::set<std::string> seen_texts;
    std::vector<std::string> example_texts;
    int64_t cards_approved = 0, cards_pending = 0, cards_rejected = 0, missing_main = 0;
    {
      Stmt e(db, "SELECT id,data FROM entries ORDER BY id");
      while (e.step()) {
        auto a = obj(parse_json(e.s(1)));
        a["id"] = e.n(0);
        const auto hanzi = opt_str(a, "hanzi");
        const auto example = opt_str(a, "example");
        auto it = normal_status.find(hanzi);
        const std::string st = (it != normal_status.end()) ? it->second : "missing";
        a["audio_status"] = st;
        a["has_audio"] = (st == "approved");
        a["has_slow_audio"] = slow_approved.contains(hanzi);
        auto ex_it = normal_status.find(example);
        a["has_example_audio"] = (!example.empty() && ex_it != normal_status.end() && ex_it->second == "approved");

        if (!hanzi.empty() && seen_texts.insert(hanzi).second) {
          if (st == "approved") ++cards_approved;
          else if (st == "pending_review") ++cards_pending;
          else if (st == "rejected") ++cards_rejected;
          else ++missing_main;
        }
        if (!example.empty()) example_texts.push_back(example);
        entries.emplace_back(std::move(a));
      }
    }
    const int64_t unique_main_count = static_cast<int64_t>(seen_texts.size());
    int64_t missing_examples = 0;
    for (const auto& ex : example_texts) {
      if (seen_texts.insert(ex).second && !normal_status.contains(ex)) {
        ++missing_examples;
      }
    }

    j::array progress;
    {
      Stmt p(db, "SELECT entry_id,mode,attempts,correct,streak,due,last FROM progress ORDER BY entry_id,mode");
      while (p.step()) {
        progress.emplace_back(j::object{
            {"id", p.n(0)}, {"mode", p.s(1)}, {"attempts", p.n(2)},
            {"correct", p.n(3)}, {"streak", p.n(4)}, {"due", p.n(5)}, {"last", p.n(6)}});
      }
    }

    std::error_code ec;
    const bool has_seed = !seed_path.empty() && fs::is_regular_file(seed_path, ec);

    return {
        {"schema", "sister.learning/2"},
        {"entries", std::move(entries)},
        {"progress", std::move(progress)},
        {"provenance", getmeta("provenance")},
        {"now", now_epoch()},
        {"seed_available", has_seed},
        {"pronunciation_summary",
         j::object{
             {"unique_texts", unique_main_count},
             {"unique_all_texts", static_cast<int64_t>(seen_texts.size())},
             {"approved", approved_audio},
             {"pending_review", pending_audio},
             {"rejected", rejected_audio},
             {"missing", missing_main + missing_examples},
             {"missing_main", missing_main},
             {"missing_examples", missing_examples},
             {"cards_approved", cards_approved},
             {"cards_pending", cards_pending},
             {"cards_rejected", cards_rejected},
             {"total_pronunciations", total_pronunciations},
             {"total_bytes", total_bytes},
         }},
    };
  }

  j::object list_pronunciations() {
    std::unordered_map<std::string, std::pair<std::string, std::string>> status_pair;
    j::array items;
    {
      Stmt q(
          db,
          "SELECT id,text,variant,status,mime,length(audio),engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at "
          "FROM pronunciations ORDER BY CASE status WHEN 'pending_review' THEN 0 WHEN 'rejected' THEN 1 ELSE 2 END, id DESC");
      while (q.step()) {
        const auto txt = q.s(1);
        const auto var = q.s(2);
        const auto st = q.s(3);
        if (var == "normal") status_pair[txt].first = st;
        else status_pair[txt].second = st;
        items.emplace_back(j::object{
            {"id", q.n(0)}, {"text", txt}, {"variant", var}, {"status", st}, {"mime", q.s(4)},
            {"size_bytes", q.n(5)}, {"engine", q.s(6)}, {"model", q.s(7)}, {"speaker", q.s(8)},
            {"language", q.s(9)}, {"instruct", q.s(10)}, {"source_kind", q.s(11)},
            {"note", q.s(12)}, {"created_at", q.n(13)}, {"reviewed_at", q.n(14)}});
      }
    }

    struct ExampleCandidate {
      std::string text;
      int64_t entry_id;
      std::string pinyin;
      std::string pt;
    };
    j::array missing;
    std::set<std::string> seen;
    std::vector<ExampleCandidate> examples;
    {
      Stmt e(db, "SELECT id,data FROM entries ORDER BY id");
      while (e.step()) {
        auto a = obj(parse_json(e.s(1)));
        const int64_t id = e.n(0);
        const auto hanzi = opt_str(a, "hanzi");
        const auto pinyin = opt_str(a, "pinyin");
        const auto pt = opt_str(a, "pt");
        const auto example = opt_str(a, "example");
        const auto example_pt = opt_str(a, "example_pt");

        if (!hanzi.empty() && seen.insert(hanzi).second) {
          const auto& st = status_pair[hanzi];
          if (st.first.empty()) {
            missing.emplace_back(j::object{
                {"text", hanzi}, {"slot", "main"}, {"sample_entry_id", id},
                {"pinyin", pinyin}, {"pt", pt}, {"has_slow", !st.second.empty()}});
          }
        }
        if (!example.empty()) {
          examples.push_back({example, id, pinyin, example_pt.empty() ? pt : example_pt});
        }
      }
    }
    for (const auto& ex : examples) {
      if (seen.insert(ex.text).second) {
        const auto& st = status_pair[ex.text];
        if (st.first.empty()) {
          missing.emplace_back(j::object{
              {"text", ex.text}, {"slot", "example"}, {"sample_entry_id", ex.entry_id},
              {"pinyin", ex.pinyin}, {"pt", ex.pt}, {"has_slow", !st.second.empty()}});
        }
      }
    }

    return {{"items", std::move(items)}, {"missing_texts", std::move(missing)}};
  }

  std::vector<learning::PackEntry> export_pack_entries(bool approved_only) {
    std::vector<learning::PackEntry> out;
    const char* sql =
        approved_only
            ? "SELECT text,variant,status,mime,audio,engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at FROM pronunciations WHERE status='approved' ORDER BY id"
            : "SELECT text,variant,status,mime,audio,engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at FROM pronunciations ORDER BY id";
    Stmt q(db, sql);
    while (q.step()) {
      learning::PackEntry p;
      p.text = q.s(0);
      p.variant = q.s(1);
      p.status = q.s(2);
      p.mime = q.s(3);
      p.audio = q.bytes(4);
      p.engine = q.s(5);
      p.model = q.s(6);
      p.speaker = q.s(7);
      p.language = q.s(8);
      p.instruct = q.s(9);
      p.source_kind = q.s(10);
      p.note = q.s(11);
      p.created_at = q.n(12);
      p.reviewed_at = q.n(13);
      out.push_back(std::move(p));
    }
    return out;
  }

  j::object import_pack_entries(const std::vector<learning::PackEntry>& items) {
    return tx([&] {
      int64_t imported = 0, updated = 0;
      for (const auto& item : items) {
        Stmt chk(db, "SELECT 1 FROM pronunciations WHERE text=? AND variant=?");
        chk.text(1, item.text);
        chk.text(2, item.variant);
        const bool had = chk.step();
        upsert_pronunciation_tx(item);
        had ? ++updated : ++imported;
      }
      return j::object{{"imported", imported}, {"updated", updated}, {"total", static_cast<int64_t>(items.size())}};
    });
  }

  j::object backup() {
    auto result = state();
    j::array audio;
    size_t hex_bytes = 0;
    bool pack_recommended = false;

    std::unordered_map<std::string, int64_t> first_entry_for_text;
    for (const auto& ev : result.at("entries").as_array()) {
      const auto& eo = ev.as_object();
      auto hz = opt_str(eo, "hanzi");
      if (!hz.empty() && !first_entry_for_text.contains(hz)) {
        first_entry_for_text[hz] = eo.at("id").as_int64();
      }
    }

    Stmt q(db, "SELECT text,variant,status,mime,audio,engine,model,speaker,language,instruct,source_kind,note,created_at,reviewed_at FROM pronunciations ORDER BY id");
    while (q.step()) {
      const auto txt = q.s(0);
      const auto var = q.s(1);
      const auto st = q.s(2);
      const auto mime = q.s(3);
      const auto bytes = q.bytes(4);
      if (bytes.size() + hex_bytes > kMaxBackupHexAudioBytes) {
        pack_recommended = true;
        continue;
      }
      hex_bytes += bytes.size();
      j::object item{
          {"text", txt}, {"variant", var}, {"status", st}, {"mime", mime},
          {"audio_hex", to_hex(bytes)}, {"engine", q.s(5)}, {"model", q.s(6)},
          {"speaker", q.s(7)}, {"language", q.s(8)}, {"instruct", q.s(9)},
          {"source_kind", q.s(10)}, {"note", q.s(11)}, {"created_at", q.n(12)},
          {"reviewed_at", q.n(13)}};
      if (var == "normal" && mime == "audio/wav") {
        auto it = first_entry_for_text.find(txt);
        if (it != first_entry_for_text.end()) {
          item["id"] = it->second;
          item["wav_hex"] = item["audio_hex"];
        }
      }
      audio.emplace_back(std::move(item));
    }
    result["audio"] = std::move(audio);
    result["pronunciations_pack_recommended"] = pack_recommended;
    return result;
  }

  j::object import_entries(const j::object& input) {
    return tx([&] {
      auto a = arr(input, "entries");
      if (a.size() > 10000) throw Bad("Máximo de 10000 registros por importação");
      int added = 0, updated = 0;
      for (auto& v : a) {
        auto e = entry_from(obj(v));
        auto id = find(entry_key(e));
        save(e, id);
        id ? ++updated : ++added;
      }
      if (input.if_contains("provenance")) {
        setmeta("provenance", input.at("provenance"));
      }
      return j::object{{"added", added}, {"updated", updated}};
    });
  }

  j::object import_seed() {
    if (seed_path.empty() || !fs::is_regular_file(seed_path)) {
      throw Bad("Catálogo inicial HSK1 não encontrado");
    }
    auto parsed = obj(parse_json(readfile(seed_path)));
    return import_entries(parsed);
  }

  void putprogress(const j::object& o) {
    auto id = positive(o, "id");
    auto mode = str(o, "mode");
    auto a = num(o, "attempts"), c = num(o, "correct"), s = num(o, "streak"),
         d = num(o, "due"), l = num(o, "last");
    if (!kModes.contains(mode) || !exists(id) || a < 1 || a > 1000000 || c < 0 || c > a ||
        s < 0 || s > c || d < 0 || d > 4102444800LL || l < 0 || l > 4102444800LL) {
      throw Bad("Histórico inválido");
    }
    Stmt q(
        db,
        "INSERT INTO progress VALUES(?,?,?,?,?,?,?) ON CONFLICT(entry_id,mode) DO UPDATE SET "
        "attempts=excluded.attempts,correct=excluded.correct,streak=excluded.streak,"
        "due=excluded.due,last=excluded.last");
    q.number(1, id);
    q.text(2, mode);
    q.number(3, a);
    q.number(4, c);
    q.number(5, s);
    q.number(6, d);
    q.number(7, l);
    q.step();
  }

  j::object rate(const j::object& o) {
    return tx([&] {
      auto id = positive(o, "id");
      auto mode = str(o, "mode");
      auto rating = num(o, "rating");
      if (!kModes.contains(mode) || !exists(id) || rating < 0 || rating > 2) {
        throw Bad("Avaliação inválida");
      }
      int64_t a = 0, c = 0, s = 0;
      {
        Stmt q(db, "SELECT attempts,correct,streak FROM progress WHERE entry_id=? AND mode=?");
        q.number(1, id);
        q.text(2, mode);
        if (q.step()) {
          a = q.n(0);
          c = q.n(1);
          s = q.n(2);
        }
      }
      ++a;
      if (rating == 2) {
        ++c;
        ++s;
      } else {
        s = 0;
      }
      int64_t interval = rating == 0 ? 600
                                     : rating == 1 ? 86400
                                                   : 86400 * (1LL << std::min<int64_t>(s - 1, 6));
      auto t = now_epoch();
      j::object p{{"id", id}, {"mode", mode}, {"attempts", a}, {"correct", c},
                  {"streak", s}, {"due", t + interval}, {"last", t}};
      putprogress(p);
      return p;
    });
  }

  j::object restore(const j::object& o) {
    const auto schema = str(o, "schema");
    if (schema != "sister.learning/1" && schema != "sister.learning/2") {
      throw Bad("Backup incompatível");
    }
    auto es = arr(o, "entries"), ps = arr(o, "progress");
    if (es.size() > 10000 || ps.size() > 60000 || !o.if_contains("provenance") ||
        !o.at("provenance").is_object()) {
      throw Bad("Backup excede limites");
    }
    return tx([&] {
      exec("DELETE FROM entries; DELETE FROM meta; DELETE FROM pronunciations;");
      std::set<int64_t> ids;
      std::unordered_map<int64_t, std::string> id_to_hanzi;
      for (auto& v : es) {
        auto a = obj(v);
        auto id = positive(a, "id");
        if (!ids.insert(id).second) throw Bad("ID duplicado");
        auto e = entry_from(a);
        if (find(entry_key(e))) throw Bad("Identidade duplicada");
        id_to_hanzi[id] = str(e, "hanzi");
        Stmt q(db, "INSERT INTO entries(id,identity,data) VALUES(?,?,?)");
        q.number(1, id);
        q.text(2, entry_key(e));
        q.text(3, j::serialize(e));
        q.step();
      }
      std::set<std::pair<int64_t, std::string>> seen;
      for (auto& v : ps) {
        auto p = obj(v);
        if (!seen.emplace(positive(p, "id"), str(p, "mode")).second) {
          throw Bad("Histórico duplicado");
        }
        putprogress(p);
      }
      if (o.if_contains("audio")) {
        std::set<std::pair<std::string, std::string>> seen_audio;
        for (auto& v : arr(o, "audio")) {
          auto a = obj(v);
          learning::PackEntry p;
          if (a.if_contains("text")) {
            p.text = str(a, "text");
            p.variant = opt_str(a, "variant", "normal");
            p.status = opt_str(a, "status", "approved");
            p.mime = opt_str(a, "mime", "audio/wav");
            p.audio = a.if_contains("audio_hex") ? unhex(str(a, "audio_hex"))
                                                 : unhex(str(a, "wav_hex"));
            p.engine = opt_str(a, "engine");
            p.model = opt_str(a, "model");
            p.speaker = opt_str(a, "speaker");
            p.language = opt_str(a, "language", "Chinese");
            p.instruct = opt_str(a, "instruct");
            p.source_kind = opt_str(a, "source_kind", "manual_upload");
            p.note = opt_str(a, "note");
            p.created_at = opt_num(a, "created_at", now_epoch());
            p.reviewed_at = opt_num(a, "reviewed_at", p.created_at);
          } else {
            auto id = positive(a, "id");
            auto it = id_to_hanzi.find(id);
            if (it == id_to_hanzi.end()) throw Bad("Áudio de registro inexistente");
            p.text = it->second;
            p.variant = "normal";
            p.status = "approved";
            p.mime = "audio/wav";
            p.audio = unhex(str(a, "wav_hex"));
            p.engine = "manual";
            p.model = "manual";
            p.language = "Chinese";
            p.source_kind = "manual_upload";
            p.created_at = now_epoch();
            p.reviewed_at = p.created_at;
          }
          if (!seen_audio.emplace(p.text, p.variant).second) throw Bad("Áudio duplicado");
          upsert_pronunciation_tx(p);
        }
      }
      setmeta("provenance", o.at("provenance"));
      return j::object{{"restored", es.size()}};
    });
  }

  struct SynthTarget {
    std::string text;
    std::string variant;
    std::string instruct;
    bool has_other_variant = false;
    std::string existing_status;
  };

  struct GenerationPlan {
    std::vector<SynthTarget> targets;
    int64_t total_matching = 0;
    int64_t to_generate_normal = 0;
    int64_t to_generate_slow = 0;
    int64_t skipped_existing = 0;
    int64_t will_overwrite = 0;
    int64_t will_overwrite_approved = 0;
  };

  static void validate_generation_params(const std::string& scope, int64_t limit) {
    if (scope != "missing" && scope != "missing_only_new" &&
        scope != "missing_and_rejected" && scope != "rejected" && scope != "all") {
      throw Bad("Escopo de geração inválido");
    }
    if (limit < 0 || limit > 20000) {
      throw Bad("Limite deve estar entre 0 (todos) e 20000");
    }
  }

  GenerationPlan plan_generation(
      const std::string& scope, bool include_examples, bool include_slow,
      int64_t limit, const std::vector<std::string>& explicit_texts) {
    validate_generation_params(scope, limit);

    std::unordered_map<std::pair<std::string, std::string>, std::string,
                       decltype([](const auto& k) {
                         return std::hash<std::string>{}(k.first + "\n" + k.second);
                       })> existing_status;
    {
      Stmt ps(db, "SELECT text, variant, status FROM pronunciations");
      while (ps.step()) {
        existing_status[{ps.s(0), ps.s(1)}] = ps.s(2);
      }
    }

    std::vector<std::string> candidate_texts;
    if (!explicit_texts.empty()) {
      std::set<std::string> seen;
      for (const auto& t : explicit_texts) {
        validate_text_key(t);
        if (seen.insert(t).second) candidate_texts.push_back(t);
      }
    } else {
      std::set<std::string> seen;
      Stmt e(db, "SELECT data FROM entries ORDER BY id");
      while (e.step()) {
        auto a = obj(parse_json(e.s(0)));
        const auto hanzi = opt_str(a, "hanzi");
        if (!hanzi.empty() && seen.insert(hanzi).second) {
          candidate_texts.push_back(hanzi);
        }
        if (include_examples) {
          const auto example = opt_str(a, "example");
          if (!example.empty() && seen.insert(example).second) {
            candidate_texts.push_back(example);
          }
        }
      }
    }

    auto find_status = [&](const std::string& t, const std::string& v) -> std::string {
      auto it = existing_status.find({t, v});
      return it == existing_status.end() ? std::string{} : it->second;
    };

    auto is_included = [&](const std::string& t, const std::string& v) -> bool {
      const auto st = find_status(t, v);
      if (scope == "all") return true;
      if (scope == "missing") return st.empty();
      if (scope == "missing_only_new") return find_status(t, "normal").empty() && st.empty();
      if (scope == "missing_and_rejected") return st.empty() || st == "rejected";
      if (scope == "rejected") return st == "rejected";
      return false;
    };

    const std::string slow_instruct =
        "请用缓慢、清晰的标准普通话发音，每个声调都要清楚。";

    GenerationPlan plan;
    std::vector<SynthTarget> matching;

    auto push_if_included = [&](const std::string& t, const std::string& var,
                                const std::string& instruct) {
      if (!is_included(t, var)) return;
      const auto st = find_status(t, var);
      const std::string other_var = (var == "normal") ? "slow" : "normal";
      matching.push_back({t, var, instruct, !find_status(t, other_var).empty(), st});
    };

    for (const auto& t : candidate_texts) {
      if (!is_included(t, "normal") && !find_status(t, "normal").empty()) {
        ++plan.skipped_existing;
      }
      if (include_slow && !is_included(t, "slow") && !find_status(t, "slow").empty()) {
        ++plan.skipped_existing;
      }
    }

    if (scope == "missing") {
      for (const auto& t : candidate_texts) {
        if (find_status(t, "normal").empty()) {
          push_if_included(t, "normal", "");
          if (include_slow) push_if_included(t, "slow", slow_instruct);
        }
      }
      if (include_slow) {
        for (const auto& t : candidate_texts) {
          if (!find_status(t, "normal").empty()) {
            push_if_included(t, "slow", slow_instruct);
          }
        }
      }
    } else {
      for (const auto& t : candidate_texts) {
        push_if_included(t, "normal", "");
        if (include_slow) push_if_included(t, "slow", slow_instruct);
      }
    }

    plan.total_matching = static_cast<int64_t>(matching.size());
    const size_t cap = (limit == 0) ? 20000 : static_cast<size_t>(limit);
    for (size_t i = 0; i < matching.size() && i < cap; ++i) {
      const auto& tg = matching[i];
      if (tg.variant == "normal") ++plan.to_generate_normal;
      else ++plan.to_generate_slow;
      if (!tg.existing_status.empty()) {
        ++plan.will_overwrite;
        if (tg.existing_status == "approved") ++plan.will_overwrite_approved;
      }
      plan.targets.push_back(tg);
    }
    return plan;
  }
};

struct GenerationManager {
  DB& db;
  fs::path studio_root;
  std::mutex mu;
  std::thread worker;
  std::atomic<bool> cancel_requested{false};
  std::string status = "idle";
  std::string scope = "missing";
  std::string engine;
  std::string speaker;
  std::string current_text;
  std::string current_variant;
  bool current_has_other_variant = false;
  std::string phase_override;
  std::string error;
  fs::path active_job_dir;
  int64_t job_seq = 0;
  int64_t started_at = 0;
  int64_t finished_at = 0;
  int64_t total = 0;
  int64_t skipped_existing = 0;
  int64_t completed = 0;
  int64_t failed = 0;
  j::array recent_items;
  j::object last_result;

  GenerationManager(DB& database, fs::path root) : db(database), studio_root(std::move(root)) {}
  ~GenerationManager() {
    cancel_requested = true;
    if (worker.joinable()) worker.join();
  }

  static std::string label_for_phase(const std::string& phase) {
    if (phase == "checking_model") return "Verificando modelo no cache local...";
    if (phase == "downloading") return "Baixando modelo Qwen3-TTS...";
    if (phase == "loading") return "Carregando modelo na memória...";
    if (phase == "preparing") return "Preparando síntese neural...";
    if (phase == "synthesizing") return "Sintetizando pronúncia em mandarim...";
    if (phase == "finalizing") return "Finalizando áudio...";
    if (phase == "encoding") return "Convertendo para Ogg/Opus e salvando...";
    return "Processando...";
  }

  j::object snapshot() {
    std::lock_guard<std::mutex> lock(mu);
    std::string phase;
    int64_t completed_steps = 0;
    int64_t downloaded_bytes = 0;
    int64_t total_bytes = 0;
    int64_t download_percent = -1;

    if (status == "running") {
      if (!phase_override.empty()) {
        phase = phase_override;
      } else if (!active_job_dir.empty()) {
        try {
          const fs::path pf = active_job_dir / "progress.json";
          std::error_code ec;
          if (fs::is_regular_file(pf, ec)) {
            auto parsed = parse_json(readfile(pf));
            if (parsed.is_object()) {
              const auto& po = parsed.as_object();
              phase = opt_str(po, "phase");
              completed_steps = opt_num(po, "completed_steps", 0);
              downloaded_bytes = opt_num(po, "downloaded_bytes", 0);
              total_bytes = opt_num(po, "total_bytes", 0);
              if (auto* dp = po.if_contains("download_percent"); dp && dp->is_int64()) {
                download_percent = dp->as_int64();
              }
            }
          }
        } catch (const std::exception&) {
          // progress.json pode estar sendo atualizado pelo worker; tenta no próximo ciclo.
        }
      }
      if (phase.empty()) phase = "preparing";
    }

    const int64_t elapsed =
        (status == "running" && started_at > 0)
            ? std::max<int64_t>(0, now_epoch() - started_at)
            : (finished_at > started_at && started_at > 0 ? finished_at - started_at : 0);

    return {
        {"job_id", job_seq},
        {"status", status},
        {"scope", scope},
        {"engine", engine},
        {"speaker", speaker},
        {"current_text", current_text},
        {"current_variant", current_variant},
        {"current_has_other_variant", current_has_other_variant},
        {"phase", phase},
        {"phase_label", phase.empty() ? "" : label_for_phase(phase)},
        {"completed_steps", completed_steps},
        {"downloaded_bytes", downloaded_bytes},
        {"total_bytes", total_bytes},
        {"download_percent", download_percent >= 0 ? j::value(download_percent) : j::value(nullptr)},
        {"started_at", started_at},
        {"finished_at", finished_at},
        {"elapsed_seconds", elapsed},
        {"error", error},
        {"total", total},
        {"skipped_existing", skipped_existing},
        {"completed", completed},
        {"failed", failed},
        {"recent_items", recent_items},
        {"last_result", last_result},
    };
  }

  void cancel() {
    std::lock_guard<std::mutex> lock(mu);
    if (status == "running") {
      cancel_requested = true;
    }
  }

  std::pair<int, std::string> run_synth_process(
      const fs::path& req_file, const fs::path& cancel_file) {
    const char* override_cmd = std::getenv("SISTER_LEARNING_SYNTH_CMD");
    const std::string req_s = req_file.string();
    const std::string hf_home = (studio_root / "var/models/huggingface").string();
    const fs::path python_bin = studio_root / "var/venvs/voice/bin/python3";
    const fs::path script_bin = studio_root / "services/voice/engines/qwen3_custom_voice.py";

    fs::path err_file = req_file.parent_path() / "synth.stderr.log";
    pid_t pid = fork();
    if (pid < 0) return {-1, "Falha ao iniciar processo de síntese"};
    if (pid == 0) {
      int nullfd = open("/dev/null", O_RDONLY);
      if (nullfd >= 0) {
        dup2(nullfd, STDIN_FILENO);
        if (nullfd > STDIN_FILENO) close(nullfd);
      }
      int errfd = open(err_file.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
      if (errfd >= 0) {
        dup2(errfd, STDOUT_FILENO);
        dup2(errfd, STDERR_FILENO);
        if (errfd > STDERR_FILENO) close(errfd);
      }
      setenv("HF_HOME", hf_home.c_str(), 1);
      setenv("HF_HUB_DISABLE_XET", "1", 1);
      if (override_cmd && *override_cmd) {
        const char* argv[] = {override_cmd, "--request-json", req_s.c_str(), nullptr};
        execvp(override_cmd, const_cast<char* const*>(argv));
      } else {
        const std::string py_s = python_bin.string();
        const std::string sc_s = script_bin.string();
        const char* py_exe = fs::is_regular_file(python_bin) ? py_s.c_str() : "python3";
        const char* argv[] = {py_exe, sc_s.c_str(), "--request-json", req_s.c_str(), nullptr};
        execvp(py_exe, const_cast<char* const*>(argv));
      }
      _exit(127);
    }

    int proc_status = 0;
    bool done = false;
    bool cancelled = false;
    for (int i = 0; i < 24000; ++i) {
      if (cancel_requested && !cancelled) {
        cancelled = true;
        std::ofstream cf(cancel_file, std::ios::trunc);
        cf << "cancel\n";
      }
      auto r = waitpid(pid, &proc_status, WNOHANG);
      if (r == pid) { done = true; break; }
      if (r < 0) break;
      if (cancelled && i % 20 == 0) {
        kill(pid, SIGTERM);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!done) {
      kill(pid, SIGKILL);
      waitpid(pid, &proc_status, 0);
      return {-1, cancelled ? "Geração cancelada" : "Tempo limite excedido na síntese"};
    }
    if (!WIFEXITED(proc_status) || WEXITSTATUS(proc_status) != 0) {
      std::string detail = "Falha na geração de áudio Qwen3-TTS";
      std::error_code ec;
      if (fs::is_regular_file(err_file, ec)) {
        auto log = readfile(err_file);
        std::string last_line;
        size_t pos = log.size();
        while (pos > 0) {
          size_t nl = log.rfind('\n', pos - 1);
          size_t start = (nl == std::string::npos) ? 0 : nl + 1;
          auto line = log.substr(start, pos - start);
          while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
          if (!line.empty()) {
            last_line = std::move(line);
            break;
          }
          if (nl == std::string::npos) break;
          pos = nl;
        }
        if (!last_line.empty()) {
          if (last_line.size() > 360) last_line = last_line.substr(last_line.size() - 360);
          detail = last_line;
        }
      }
      return {WIFEXITED(proc_status) ? WEXITSTATUS(proc_status) : -1, detail};
    }
    return {0, ""};
  }

  static j::object preview_json(const std::string& scope, int64_t limit, const DB::GenerationPlan& plan) {
    j::array first_items;
    for (size_t i = 0; i < plan.targets.size() && i < 3; ++i) {
      const auto& tg = plan.targets[i];
      first_items.emplace_back(j::object{
          {"text", tg.text},
          {"variant", tg.variant},
          {"has_other_variant", tg.has_other_variant},
          {"existing_status", tg.existing_status},
      });
    }
    return {
        {"scope", scope},
        {"limit", limit},
        {"to_generate", static_cast<int64_t>(plan.targets.size())},
        {"total_matching", plan.total_matching},
        {"to_generate_normal", plan.to_generate_normal},
        {"to_generate_slow", plan.to_generate_slow},
        {"skipped_existing", plan.skipped_existing},
        {"will_overwrite", plan.will_overwrite},
        {"will_overwrite_approved", plan.will_overwrite_approved},
        {"first_items", std::move(first_items)},
    };
  }

  j::object preview(const j::object& req_obj) {
    const auto req_scope = opt_str(req_obj, "scope", "missing");
    const bool include_examples = opt_bool(req_obj, "include_examples", false);
    const bool include_slow = opt_bool(req_obj, "include_slow", false);
    const int64_t limit = opt_num(req_obj, "limit", 20);

    std::vector<std::string> explicit_texts;
    if (req_obj.if_contains("texts")) {
      for (const auto& tv : arr(req_obj, "texts")) {
        if (!tv.is_string()) throw Bad("Lista de textos inválida");
        explicit_texts.push_back(std::string(tv.as_string()));
      }
    }

    std::lock_guard<std::mutex> dblock(db.mu);
    auto plan = db.plan_generation(
        req_scope, include_examples, include_slow, limit, explicit_texts);
    return preview_json(req_scope, limit, plan);
  }

  j::object start(const j::object& req_obj) {
    const auto req_engine = opt_str(req_obj, "engine", "qwen3-tts-0.6b-customvoice");
    const auto req_speaker = opt_str(req_obj, "speaker", "Serena");
    const auto req_scope = opt_str(req_obj, "scope", "missing");
    const bool include_examples = opt_bool(req_obj, "include_examples", false);
    const bool include_slow = opt_bool(req_obj, "include_slow", false);
    const int64_t limit = opt_num(req_obj, "limit", 20);

    if (!kEngines.contains(req_engine)) throw Bad("Modelo Qwen3-TTS CustomVoice inválido");
    if (!kSpeakers.contains(req_speaker)) throw Bad("Voz mandarim inválida");
    DB::validate_generation_params(req_scope, limit);

    std::vector<std::string> explicit_texts;
    if (req_obj.if_contains("texts")) {
      for (const auto& tv : arr(req_obj, "texts")) {
        if (!tv.is_string()) throw Bad("Lista de textos inválida");
        explicit_texts.push_back(std::string(tv.as_string()));
      }
    }

    DB::GenerationPlan plan;
    {
      std::lock_guard<std::mutex> dblock(db.mu);
      plan = db.plan_generation(
          req_scope, include_examples, include_slow, limit, explicit_texts);
    }
    auto targets = std::move(plan.targets);

    {
      std::lock_guard<std::mutex> lock(mu);
      if (status == "running") throw Conflict("Já existe uma geração de pronúncias em andamento");
      if (worker.joinable()) worker.join();
      cancel_requested = false;
      ++job_seq;
      started_at = now_epoch();
      finished_at = 0;
      scope = req_scope;
      engine = req_engine;
      speaker = req_speaker;
      current_text.clear();
      current_variant.clear();
      current_has_other_variant = false;
      phase_override.clear();
      active_job_dir.clear();
      error.clear();
      recent_items.clear();
      total = static_cast<int64_t>(targets.size());
      skipped_existing = plan.skipped_existing;
      completed = 0;
      failed = 0;
      last_result = j::object{};
      if (targets.empty()) {
        status = "completed";
        finished_at = started_at;
        last_result = {{"generated", 0}, {"failed", 0}, {"message", "Nenhum texto pendente para este filtro."}};
        return {
            {"job_id", job_seq}, {"status", status}, {"total", 0},
            {"skipped_existing", skipped_existing}, {"engine", engine}, {"speaker", speaker}};
      }
      status = "running";
    }

    const auto target_count = static_cast<int64_t>(targets.size());
    worker = std::thread([this, targets = std::move(targets), req_engine, req_speaker]() {
      const fs::path tmp_root = db.data_dir / "tmp";
      std::error_code ec;
      fs::create_directories(tmp_root, ec);
      fs::permissions(tmp_root, fs::perms::owner_all, fs::perm_options::replace, ec);
      std::string pattern = (tmp_root / "job-XXXXXX").string();
      std::vector<char> pat_buf(pattern.begin(), pattern.end());
      pat_buf.push_back('\0');
      fs::path job_dir;
      if (mkdtemp(pat_buf.data())) {
        job_dir = pat_buf.data();
        fs::permissions(job_dir, fs::perms::owner_all, fs::perm_options::replace, ec);
      } else {
        job_dir = tmp_root / ("job-" + std::to_string(now_epoch()));
        fs::create_directories(job_dir, ec);
      }
      struct JobCleanup {
        fs::path dir;
        ~JobCleanup() {
          std::error_code e;
          fs::remove_all(dir, e);
        }
      } cleanup{job_dir};

      {
        std::lock_guard<std::mutex> lock(mu);
        active_job_dir = job_dir;
      }

      const fs::path cancel_file = job_dir / "cancel";
      const std::string model_repo = req_engine == "qwen3-tts-1.7b-customvoice"
                                         ? "Qwen/Qwen3-TTS-12Hz-1.7B-CustomVoice"
                                         : "Qwen/Qwen3-TTS-12Hz-0.6B-CustomVoice";

      int64_t ok_count = 0;
      int64_t err_count = 0;
      std::string first_err;

      for (size_t idx = 0; idx < targets.size(); ++idx) {
        if (cancel_requested) break;
        const auto& t = targets[idx];
        {
          std::lock_guard<std::mutex> lock(mu);
          current_text = t.text;
          current_variant = t.variant;
          current_has_other_variant = t.has_other_variant;
          phase_override.clear();
        }
        const fs::path wav_out = job_dir / ("item-" + std::to_string(idx) + ".wav");
        const fs::path req_json = job_dir / ("req-" + std::to_string(idx) + ".json");
        j::object payload{
            {"engine", req_engine},
            {"speaker", req_speaker},
            {"language", "Chinese"},
            {"cancel_file", cancel_file.string()},
            {"items", j::array{j::object{
                          {"text", t.text},
                          {"output", wav_out.string()},
                          {"instruct", t.instruct}}}}};
        {
          std::ofstream rf(req_json, std::ios::binary | std::ios::trunc);
          rf << j::serialize(payload);
        }

        auto [rc, msg] = run_synth_process(req_json, cancel_file);
        if (cancel_requested) break;
        if (rc != 0 || !fs::is_regular_file(wav_out, ec)) {
          ++err_count;
          if (first_err.empty()) first_err = msg;
          std::lock_guard<std::mutex> lock(mu);
          failed = err_count;
          error = first_err;
          if (ok_count == 0 && err_count >= 3) break;
          continue;
        }

        try {
          {
            std::lock_guard<std::mutex> lock(mu);
            phase_override = "encoding";
          }
          const auto wav_bytes = readfile(wav_out);
          fs::remove(wav_out, ec);
          auto [stored_bytes, stored_mime] = learning::transcode_wav_to_opus(wav_bytes, job_dir);
          const auto ts = now_epoch();
          learning::PackEntry entry{
              t.text, t.variant, "pending_review", stored_mime, std::move(stored_bytes),
              req_engine, model_repo, req_speaker, "Chinese", t.instruct,
              "generated", "", ts, 0};
          int64_t saved_id = 0;
          {
            std::lock_guard<std::mutex> dblock(db.mu);
            saved_id = db.tx([&] {
              db.upsert_pronunciation_tx(entry);
              Stmt q(db.db, "SELECT id FROM pronunciations WHERE text=? AND variant=?");
              q.text(1, t.text);
              q.text(2, t.variant);
              return q.step() ? q.n(0) : 0;
            });
          }
          ++ok_count;
          std::lock_guard<std::mutex> lock(mu);
          phase_override.clear();
          completed = ok_count;
          recent_items.emplace(recent_items.begin(), j::object{
              {"id", saved_id}, {"text", t.text}, {"variant", t.variant}, {"speaker", req_speaker}});
          if (recent_items.size() > 6) recent_items.pop_back();
        } catch (const std::exception& ex) {
          ++err_count;
          if (first_err.empty()) first_err = ex.what();
          std::lock_guard<std::mutex> lock(mu);
          phase_override.clear();
          failed = err_count;
          error = first_err;
        }
      }

      std::lock_guard<std::mutex> lock(mu);
      current_text.clear();
      current_variant.clear();
      current_has_other_variant = false;
      phase_override.clear();
      active_job_dir.clear();
      finished_at = now_epoch();
      if (cancel_requested) {
        status = "cancelled";
      } else if (ok_count == 0 && err_count > 0) {
        status = "failed";
      } else {
        status = "completed";
      }
      last_result = {{"generated", ok_count}, {"failed", err_count}, {"error", first_err}};
    });

    return {
        {"job_id", job_seq},
        {"status", "running"},
        {"total", target_count},
        {"skipped_existing", skipped_existing},
        {"engine", req_engine},
        {"speaker", req_speaker}};
  }
};

static int64_t path_id(const std::string& s, const std::string& prefix) {
  if (!s.starts_with(prefix)) throw Bad("Rota inválida");
  auto t = s.substr(prefix.size());
  if (t.empty() || t.size() > 18 ||
      !std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; })) {
    throw Bad("ID inválido");
  }
  auto id = std::stoll(t);
  if (id < 1) throw Bad("ID inválido");
  return id;
}

static std::string query_param(const std::string& query, const std::string& key,
                               const std::string& fallback = "") {
  size_t pos = 0;
  while (pos < query.size()) {
    auto amp = query.find('&', pos);
    auto pair = amp == std::string::npos ? query.substr(pos) : query.substr(pos, amp - pos);
    auto eq = pair.find('=');
    if (eq != std::string::npos && pair.substr(0, eq) == key) {
      return pair.substr(eq + 1);
    }
    if (amp == std::string::npos) break;
    pos = amp + 1;
  }
  return fallback;
}

using Response = http::response<http::string_body>;
using Request = http::request<http::string_body>;

static Response make_response(
    http::status code, std::string body,
    std::string type = "application/json; charset=utf-8",
    std::string disposition = "") {
  Response r{code, 11};
  r.set(http::field::content_type, type);
  r.set(http::field::cache_control, "no-store");
  r.set("X-Content-Type-Options", "nosniff");
  r.set("X-Frame-Options", "DENY");
  r.set("Referrer-Policy", "no-referrer");
  r.set("Content-Security-Policy",
        "default-src 'none'; script-src 'self'; style-src 'self'; "
        "img-src 'self' data:; media-src 'self' blob:; connect-src 'self'; "
        "base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
  if (!disposition.empty()) {
    r.set(http::field::content_disposition, disposition);
  }
  r.keep_alive(false);
  r.body() = std::move(body);
  r.prepare_payload();
  return r;
}

static Response json_response(j::value v, http::status code = http::status::ok) {
  return make_response(code, j::serialize(v));
}

static Response route(const Request& req, DB& db, GenerationManager& gen, const fs::path& web) {
  if (req[http::field::host] != "127.0.0.1:18015") {
    return json_response(j::object{{"error", "Host inválido"}}, http::status::forbidden);
  }
  auto target = std::string(req.target());
  auto qpos = target.find('?');
  auto p = qpos == std::string::npos ? target : target.substr(0, qpos);
  auto query = qpos == std::string::npos ? std::string{} : target.substr(qpos + 1);
  auto m = req.method();

  if (m != http::verb::get &&
      (req[http::field::origin] != kOrigin || req["X-Sister-Learning"] != "1")) {
    return json_response(j::object{{"error", "Origem não autorizada"}}, http::status::forbidden);
  }

  if (m == http::verb::get) {
    if (p == "/" || p == "/index.html") {
      return make_response(http::status::ok, readfile(web / "index.html"), "text/html; charset=utf-8");
    }
    if (p == "/learning.js") {
      return make_response(http::status::ok, readfile(web / "learning.js"), "text/javascript; charset=utf-8");
    }
    if (p == "/learning.css") {
      return make_response(http::status::ok, readfile(web / "learning.css"), "text/css; charset=utf-8");
    }
    if (p == "/panda.svg") {
      return make_response(http::status::ok, readfile(web / "panda.svg"), "image/svg+xml");
    }
    if (p == "/api/health") {
      return json_response(j::object{{"module", "learning"}, {"schema", "sister.learning/2"}, {"status", "ready"}});
    }
    if (p == "/api/state") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.state());
    }
    if (p == "/api/backup") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.backup());
    }
    if (p == "/api/pronunciations") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.list_pronunciations());
    }
    if (p == "/api/pronunciations/job") {
      return json_response(gen.snapshot());
    }
    if (p == "/api/pronunciations/pack") {
      const bool approved_only = query_param(query, "approved_only") == "1";
      std::vector<learning::PackEntry> items;
      {
        std::lock_guard<std::mutex> lock(db.mu);
        items = db.export_pack_entries(approved_only);
      }
      return make_response(
          http::status::ok,
          learning::write_pronunciation_pack(items),
          "application/zip",
          "attachment; filename=\"sister-learning-pronunciations.zip\"");
    }
  }

  if (p.starts_with("/api/audio/")) {
    auto id = path_id(p, "/api/audio/");
    const auto variant = query_param(query, "variant", "normal");
    const auto slot = query_param(query, "slot", "main");
    if (m == http::verb::get) {
      std::lock_guard<std::mutex> lock(db.mu);
      if (!db.exists(id)) throw Bad("Registro não encontrado");
      auto [mime, audio] = db.approved_audio_for_entry(id, slot, variant);
      if (audio.empty()) {
        return json_response(j::object{{"error", "Sem áudio aprovado"}}, http::status::not_found);
      }
      return make_response(http::status::ok, std::move(audio), std::move(mime));
    }
    if (m == http::verb::post) {
      std::lock_guard<std::mutex> lock(db.mu);
      db.save_manual_audio(id, slot, variant, req.body());
      return json_response(j::object{{"ok", true}});
    }
  }

  if (p.starts_with("/api/pronunciations/") && p.ends_with("/audio")) {
    const auto mid = p.substr(0, p.size() - 6);
    auto pid = path_id(mid, "/api/pronunciations/");
    if (m == http::verb::get) {
      std::lock_guard<std::mutex> lock(db.mu);
      auto [mime, audio] = db.pronunciation_audio_by_id(pid);
      if (audio.empty()) {
        return json_response(j::object{{"error", "Pronúncia não encontrada"}}, http::status::not_found);
      }
      return make_response(http::status::ok, std::move(audio), std::move(mime));
    }
    if (m == http::verb::post) {
      std::lock_guard<std::mutex> lock(db.mu);
      db.replace_pronunciation_audio(pid, req.body());
      return json_response(j::object{{"ok", true}});
    }
  }

  if (p.starts_with("/api/pronunciations/") && p.ends_with("/review") && m == http::verb::post) {
    const auto mid = p.substr(0, p.size() - 7);
    auto pid = path_id(mid, "/api/pronunciations/");
    auto o = obj(parse_json(req.body()));
    auto status = str(o, "status");
    auto note = opt_str(o, "note");
    std::lock_guard<std::mutex> lock(db.mu);
    return json_response(db.review_pronunciation(pid, status, note));
  }

  if (m == http::verb::post) {
    if (p == "/api/seed") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.import_seed());
    }
    if (p == "/api/import") {
      try {
        auto parsed = learning::read_xlsx(req.body());
        std::lock_guard<std::mutex> lock(db.mu);
        return json_response(db.import_entries(parsed));
      } catch (const std::exception&) {
        throw Bad("XLSX inválido ou incompatível; confira as abas, cabeçalhos e duplicatas");
      }
    }
    if (p == "/api/pronunciations/pack") {
      std::vector<learning::PackEntry> items;
      try {
        items = learning::read_pronunciation_pack(req.body());
      } catch (const std::exception& ex) {
        throw Bad(ex.what());
      }
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.import_pack_entries(items));
    }
    if (p == "/api/pronunciations/preview") {
      auto o = req.body().empty() ? j::object{} : obj(parse_json(req.body()));
      return json_response(gen.preview(o));
    }
    if (p == "/api/pronunciations/generate") {
      auto o = req.body().empty() ? j::object{} : obj(parse_json(req.body()));
      return json_response(gen.start(o), http::status::accepted);
    }
    if (p == "/api/pronunciations/job/cancel") {
      gen.cancel();
      return json_response(gen.snapshot());
    }
    auto o = obj(parse_json(req.body()));
    if (p == "/api/rate") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.rate(o));
    }
    if (p == "/api/restore") {
      std::lock_guard<std::mutex> lock(db.mu);
      return json_response(db.restore(o));
    }
    if (p == "/api/entry") {
      auto id = o.if_contains("id") ? positive(o, "id") : 0;
      auto e = entry_from(o);
      std::lock_guard<std::mutex> lock(db.mu);
      if (!id && db.find(entry_key(e))) throw Conflict("Registro já existente");
      return json_response(j::object{{"id", db.save(e, id)}});
    }
  }

  return json_response(j::object{{"error", "Rota não encontrada"}}, http::status::not_found);
}

static fs::path resolve_studio_root(const fs::path& data_dir, const fs::path& web) {
  if (const char* env_root = std::getenv("SISTER_STUDIO_ROOT")) {
    if (*env_root) return fs::path(env_root);
  }
  std::error_code ec;
  auto from_data = fs::weakly_canonical(data_dir, ec).parent_path().parent_path();
  if (fs::is_regular_file(from_data / "services/voice/engines/qwen3_custom_voice.py", ec)) {
    return from_data;
  }
  auto from_web = fs::weakly_canonical(web, ec).parent_path().parent_path().parent_path();
  if (fs::is_regular_file(from_web / "services/voice/engines/qwen3_custom_voice.py", ec)) {
    return from_web;
  }
  return from_web;
}

// Browser preconnections may stay idle indefinitely. Only asynchronous Beast
// operations enforce tcp_stream deadlines without blocking the accept loop.
class HttpSession : public std::enable_shared_from_this<HttpSession> {
  boost::beast::tcp_stream stream;
  boost::beast::flat_buffer buffer;
  http::request_parser<http::string_body> parser;
  Response response;
  DB& db;
  GenerationManager& gen;
  const fs::path& web;
  std::shared_ptr<size_t> active;

 public:
  HttpSession(tcp::socket socket, DB& db, GenerationManager& gen,
              const fs::path& web, std::shared_ptr<size_t> active)
      : stream(std::move(socket)), db(db), gen(gen), web(web), active(std::move(active)) {
    ++*this->active;
    parser.body_limit(kMaxBody);
    parser.header_limit(16384);
  }

  ~HttpSession() { --*active; }

  void start() {
    stream.expires_after(std::chrono::seconds(10));
    http::async_read(stream, buffer, parser,
                    [self = shared_from_this()](boost::system::error_code ec, size_t) {
      if (ec) return;
      try {
        self->response = route(self->parser.release(), self->db, self->gen, self->web);
      } catch (const Conflict& e) {
        self->response = json_response(j::object{{"error", e.what()}}, http::status::conflict);
      } catch (const Bad& e) {
        self->response = json_response(j::object{{"error", e.what()}}, http::status::bad_request);
      } catch (const std::exception&) {
        self->response = json_response(j::object{{"error", "Falha local; operação não concluída"}},
                                       http::status::internal_server_error);
      }
      self->response.keep_alive(false);
      self->stream.expires_after(std::chrono::seconds(30));
      http::async_write(self->stream, self->response,
                        [self](boost::system::error_code, size_t) {
        boost::system::error_code ignored;
        self->stream.socket().shutdown(tcp::socket::shutdown_both, ignored);
      });
    });
  }
};

int main(int argc, char** argv) {
  try {
    umask(0077);
    if (argc != 3) {
      std::cerr << "Uso: sister_learning <data-dir> <web-dir>\n";
      return 2;
    }
    const fs::path data_dir = argv[1];
    const fs::path web = argv[2];
    const fs::path seed = web.parent_path() / "data/hsk1_seed.json";
    DB db(data_dir, seed);
    GenerationManager gen(db, resolve_studio_root(data_dir, web));
    readfile(web / "index.html");

    net::io_context io;
    tcp::acceptor accept(io, {net::ip::make_address("127.0.0.1"), kPort});
    std::cout << "Learning: " << kOrigin << std::endl;
    auto active = std::make_shared<size_t>(0);
    std::function<void()> listen;
    listen = [&] {
      accept.async_accept([&](boost::system::error_code ec, tcp::socket socket) {
        if (!ec && *active < 32) {
          std::make_shared<HttpSession>(std::move(socket), db, gen, web, active)->start();
        }
        if (ec != net::error::operation_aborted) listen();
      });
    };
    listen();
    io.run();
  } catch (const std::exception& e) {
    std::cerr << "Learning: " << e.what() << '\n';
    return 1;
  }
}
