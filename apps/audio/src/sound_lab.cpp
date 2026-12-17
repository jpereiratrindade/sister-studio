#include "sister_audio/sound_lab.hpp"
#include "sound_lab_samples.hpp"
#include "sound_lab_layers.hpp"
#include <optional>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace sister_audio::sound_lab {
using Json = nlohmann::json;
namespace {
constexpr int rate = 44100;
constexpr std::size_t max_bars = 256;
constexpr double max_duration = 420;
constexpr std::size_t max_events = 4096;
constexpr double max_voice_seconds = 1536;
constexpr std::size_t max_score_bytes = 262144;
constexpr std::size_t max_project_request_bytes = 1024 * 1024;
constexpr double pi = 3.14159265358979323846;
const std::array<std::string, 8> instruments = {
    "kick", "snare", "hat_closed", "hat_open", "tom", "floor_tom", "crash", "rim"};
void require(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}
int integer(const Json& value, int low, int high) {
    require(value.is_number_integer(), "Esperado número inteiro.");
    const auto number = value.get<std::int64_t>();
    require(number >= low && number <= high, "Número fora do limite.");
    return static_cast<int>(number);
}
void text(const Json& value, std::size_t limit) {
    require(value.is_string(), "Esperado texto.");
    const auto string = value.get<std::string>();
    require(!string.empty() && string.size() <= limit, "Texto vazio ou muito longo.");
    require(std::none_of(string.begin(), string.end(), [](unsigned char c) { return c < 32 || c == 127; }),
            "Texto contém caracteres de controle.");
}
double duration(const Json& score) {
    return score.at("bars").size() * score.at("timing").at("beats_per_bar").get<int>() *
           60.0 / score.at("timing").at("bpm").get<int>();
}
Json read(const std::filesystem::path& path) {
    require(!std::filesystem::is_symlink(path), "Referência inválida.");
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Registro indisponível.");
    return Json::parse(input);
}
void save(const std::filesystem::path& path, const Json& value) {
    const auto temporary = path.string() + ".tmp";
    int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) throw std::runtime_error("Não foi possível salvar.");
    const auto data = value.dump(2);
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto written = write(fd, data.data() + offset, data.size() - offset);
        if (written <= 0) { close(fd); unlink(temporary.c_str()); throw std::runtime_error("Falha de escrita."); }
        offset += static_cast<std::size_t>(written);
    }
    const auto synced = fsync(fd);
    close(fd);
    if (synced != 0) { unlink(temporary.c_str()); throw std::runtime_error("Falha de sincronização."); }
    std::filesystem::rename(temporary, path);
    const int directory = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory >= 0) { fsync(directory); close(directory); }
}
struct Lock {
    int fd;
    explicit Lock(const std::filesystem::path& path) {
        fd = open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) throw std::runtime_error("Trava indisponível.");
        if (flock(fd, LOCK_EX) != 0) { close(fd); throw std::runtime_error("Trava indisponível."); }
    }
    ~Lock() { close(fd); }
};
PodcastResponse reply(int status, const Json& body) {
    PodcastResponse result;
    result.status = status;
    result.body = body.dump();
    return result;
}
std::string opaque_id() {
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) throw std::runtime_error("ID indisponível.");
    std::string result;
    for (auto byte : bytes) { result += "0123456789abcdef"[byte >> 4]; result += "0123456789abcdef"[byte & 15]; }
    return result;
}
std::string hash(const std::string& data) {
    unsigned char bytes[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), bytes);
    std::string result;
    for (auto b : bytes) { result += "0123456789abcdef"[b >> 4]; result += "0123456789abcdef"[b & 15]; }
    return result;
}
struct Diagnostic : std::invalid_argument {
    std::string code, path;
    Diagnostic(const std::string& c, const std::string& p, const std::string& m)
        : std::invalid_argument(m), code(c), path(p) {}
};
void check(bool valid, const std::string& path, const std::string& message, const std::string& code="UNSUPPORTED_OR_INVALID") {
    if (!valid) throw Diagnostic(code, path, message);
}
void keys(const Json& object, std::initializer_list<const char*> allowed, const std::string& path) {
    check(object.is_object(), path, "Esperado objeto.");
    for (const auto& [key, value] : object.items()) {
        (void)value;
        check(std::any_of(allowed.begin(), allowed.end(), [&](const char* a){return key == a;}),
              path + "/" + key, "Campo não suportado no modo fiel: " + key, "UNSUPPORTED_FIELD");
    }
}
std::string bank_id(const Json& score) {
    return score.value("render",Json::object()).value("instrument_bank",std::string{"procedural-drums-v1"});
}
Json bank_metadata(const sample_bank::Bank& bank) {
    const auto m=Json::parse(bank.metadata);
    check(m.is_object() && m.value("format",std::string{})=="SIS-SOUND-KIT" &&
          m.value("version",std::string{})==(bank.is_layered()?"0.2.0":"0.1.0") && m.value("sample_rate_hz",0)==rate &&
          m.value("channels",0)==2 &&
          (bank.is_layered()?m.value("velocity_layers",Json::array())==Json(sample_bank::velocities):m.value("velocity_reference",0)==100) &&
          m.contains("name") && m["name"].is_string() && m.contains("license") && m["license"].is_string(),
          "/render/instrument_bank","Metadados do banco inválidos.","BANK_INVALID");
    check(m.contains("instruments") && m["instruments"].is_array() && m["instruments"].size()==instruments.size(),
          "/render/instrument_bank","Lista de amostras inválida.","BANK_INVALID");
    for(std::size_t i=0;i<instruments.size();++i) {
        const auto& entry=m["instruments"][i];
        check(entry.is_object() && entry.value("id",std::string{})==instruments[i],
              "/render/instrument_bank","Ordem dos instrumentos divergente.","BANK_INVALID");
        if(!bank.is_layered()) {
            check(entry.value("sha256",std::string{})==bank.wav_hashes[i],"/render/instrument_bank","Hash da amostra divergente.","BANK_INVALID");
            continue;
        }
        const auto layers=entry.value("layers",Json::array());
        check(layers.is_array() && layers.size()==sample_bank::velocities.size(),"/render/instrument_bank","Camadas inválidas.","BANK_INVALID");
        for(std::size_t l=0;l<sample_bank::velocities.size();++l) {
            Json hashes=Json::array();
            for(const auto& variant:bank.layers[i][l]) hashes.push_back(variant.hash);
            check(layers[l].is_object() && layers[l].value("velocity",0)==sample_bank::velocities[l] &&
                  layers[l].value("sha256",Json::array())==hashes,"/render/instrument_bank","Hash ou ordem das variações divergente.","BANK_INVALID");
        }
    }
    return m;
}
Json installed_banks() {
    Json banks=Json::array({{{"id","procedural-drums-v1"},{"name","Procedural Classic"},{"engine","procedural-0.2.0"}}});
    for(const auto& id:sample_bank::ids()) {
        try {
            const auto b=sample_bank::load(id); const auto m=bank_metadata(b);
            banks.push_back({{"id",id},{"name",m.at("name")},{"engine",b.is_layered()?"sample-0.2.0":"sample-0.1.0"},{"metadata",m}});
        } catch(const std::exception&) { /* invalid local kits are never advertised as available */ }
    }
    return banks;
}
Json capabilities() {
    return {{"engine", "procedural-0.2.0"}, {"legacy_engine", "procedural-0.1.0"},
        {"contract_version", "0.1.0"}, {"instrument_bank", "procedural-drums-v1"},
        {"instrument_banks",installed_banks()},
        {"instruments", instruments}, {"aliases", {{"tom_high", "tom"}}},
        {"applied", {"gain", "pan", "master_gain", "cut_all_tails", "silence", "seed"}},
        {"limits", {{"bars",max_bars},{"events",max_events},{"seconds",max_duration},
                     {"voice_seconds",max_voice_seconds},{"json_bytes",max_score_bytes},
                     {"project_request_bytes",max_project_request_bytes},{"json_depth",32}}},
        {"canonicalization", "sister-json-sorted-v1: nlohmann compact sorted-key UTF-8 dump"}};
}
Json provenance(const Json& source, const Json& normalized) {
    std::size_t events=0;
    for (const auto& bar : normalized.at("bars")) for (const auto& notes : bar.at("tracks")) events+=notes.size();
    Json effective=Json::array();
    for(std::size_t n=0;n<instruments.size();++n) {
        double gain=1,pan=(static_cast<int>(n%3)-1)*0.22;
        for(const auto& i:normalized.value("instruments",Json::array())) if(i["id"]==instruments[n]) { gain=i.value("gain",gain);pan=i.value("pan",pan); }
        effective.push_back({{"id",instruments[n]},{"gain",gain},{"pan",pan}});
    }
    auto music=normalized;music.erase("title");music.erase("description");for(auto& bar:music["bars"])bar.erase("label");
    Json result={{"musical_sha256",hash(music.dump())},{"source_sha256",hash(source.dump())},{"normalized_sha256",hash(normalized.dump())},
        {"canonicalization","sister-json-sorted-v1"},{"source_hash_scope","parsed JSON canonical content; not original file bytes"},
        {"engine",normalized.at("engine")},{"instrument_bank",bank_id(normalized)},
        {"seed",normalized.at("seed")},{"duration_seconds",duration(normalized)},{"events",events},
        {"parameters", {{"sample_rate_hz",44100},{"channels",2},{"master_gain",normalized.value("render",Json::object()).value("master_gain",1.0)}, {"instruments",effective},{"controls",normalized.value("controls",Json::array())}}}};
    if(normalized.at("engine")=="sample-0.1.0" || normalized.at("engine")=="sample-0.2.0") {
        const auto bank=sample_bank::load(bank_id(normalized));
        result["bank_sha256"]=bank.id.substr(bank.is_layered()?sample_bank::layered_prefix.size():sample_bank::prefix.size());
        result["bank_metadata"]=bank_metadata(bank);
        result["parameters"]["peak_policy"]="global attenuation only above unity; no clipping";
        result["parameters"]["velocity_policy"]=bank.is_layered()?"nearest layer, ties lower; gain 0.8 * velocity / layer velocity; no timing variation":"single layer at velocity 100, gain 0.8 * velocity / 100, no timing variation";
        if(bank.is_layered()) {
            result["parameters"]["round_robin"]="per instrument/layer, chronological hits, seed offset v1";
            result["parameters"]["hat_choke"]="closed hat wins at same step; 5 ms pre-cut fade";
        }
    }
    return result;
}
Json report(const Json& source, const Json& normalized) {
    Json diagnostics=Json::array();
    if(source.value("engine",std::string{})!=normalized.at("engine").get<std::string>()) diagnostics.push_back({{"code","ENGINE_SELECTED"},{"path","/engine"},{"engine",normalized.at("engine")},{"severity","normalization"}});
    if (source.contains("render") && source["render"].contains("seed") && !source.contains("seed"))
        diagnostics.push_back({{"code","SEED_FROM_RENDER"},{"path","/render/seed"},{"severity","normalization"}});
    for (std::size_t b=0;b<source.at("bars").size();++b)
        if(source["bars"][b]["tracks"].contains("tom_high")) diagnostics.push_back({{"code","INSTRUMENT_ALIAS"},
            {"path","/bars/"+std::to_string(b)+"/tracks/tom_high"},{"bar",b+1},{"instrument","tom"},{"severity","normalization"}});
    return {{"valid",true},{"diagnostics",diagnostics},{"capabilities",capabilities()},{"provenance",provenance(source,normalized)}};
}

}

Json validate(Json score) {
    require(score.is_object(), "Partitura deve ser um objeto.");
    require(score.value("format", std::string{}) == "SIS-SOUND-SCORE" &&
            score.value("version", std::string{}) == "0.1.0", "Formato ou versão incompatível.");
    keys(score, {"format","version","title","description","engine","seed","timing","bars","render","event_encoding","instruments","controls"}, "");
    text(score.at("title"), 240);
    const bool modern = score.value("engine", std::string{}) == "procedural-0.2.0" ||
        score.contains("render") || score.contains("instruments") || score.contains("controls") || score.contains("event_encoding");
    check(!score.contains("engine") || score["engine"]=="procedural-0.1.0" || score["engine"]=="procedural-0.2.0" || score["engine"]=="sample-0.1.0" || score["engine"]=="sample-0.2.0","/engine","Motor incompatível.");
    const bool layered=score.value("engine",std::string{})=="sample-0.2.0";
    const bool sampled=layered || score.value("engine",std::string{})=="sample-0.1.0";
    if (modern && !sampled) score["engine"] = "procedural-0.2.0";
    if (score.contains("render")) {
        const auto& r=score["render"];
        keys(r,{"sample_rate_hz","channels","seed","instrument_bank","master_gain"},"/render");
        check((!r.contains("sample_rate_hz") || (r["sample_rate_hz"].is_number_integer() && r["sample_rate_hz"]==44100)),"/render/sample_rate_hz","Somente 44100 Hz.");
        check((!r.contains("channels") || (r["channels"].is_number_integer() && r["channels"]==2)),"/render/channels","Somente dois canais.");
        const auto id=bank_id(score);
        if(sampled) {
            check(sample_bank::valid_id(id) && sample_bank::layered(id)==layered,"/render/instrument_bank","Banco amostrado inválido.","BANK_INVALID");
            try { (void)bank_metadata(sample_bank::load(id)); }
            catch(const std::exception& e) { throw Diagnostic("BANK_UNAVAILABLE","/render/instrument_bank",e.what()); }
        } else check(id=="procedural-drums-v1","/render/instrument_bank","Banco não suportado pelo motor procedural.");
        if(r.contains("seed")) {
            check(!score.contains("seed") || score["seed"]==r["seed"],"/render/seed","Sementes divergentes.","SEED_CONFLICT");
            score["seed"]=r["seed"];
        }
        if(r.contains("master_gain")) check(r["master_gain"].is_number() && r["master_gain"]>=0 && r["master_gain"]<=1,"/render/master_gain","Ganho deve estar entre 0 e 1.");
    }
    if(score.contains("event_encoding")) check(score["event_encoding"]==Json({{"bar_index_base",1},{"step_index_base",0},{"velocity_min",1},{"velocity_max",127},{"event_tuple",{"step","velocity"}}}),"/event_encoding","Codificação não suportada.");
    std::vector<std::string> declared;
    if(score.contains("instruments")) {
        check(score["instruments"].is_array() && score["instruments"].size()<=8,"/instruments","Declaração inválida.");
        for(auto& i:score["instruments"]) {
            keys(i,{"id","gain","pan"},"/instruments");
            if(i.at("id")=="tom_high") i["id"]="tom";
            const auto id=i.at("id").get<std::string>();
            check(std::find(instruments.begin(),instruments.end(),id)!=instruments.end(),"/instruments","Instrumento desconhecido.");
            check(std::find(declared.begin(),declared.end(),id)==declared.end(),"/instruments","Colisão de instrumentos.","ALIAS_COLLISION");
            declared.push_back(id);
            for(const auto* k:{"gain","pan"}) if(i.contains(k)) check(i[k].is_number() && i[k]>=(std::string(k)=="pan"?-1:0) && i[k]<=1,"/instruments/"+id+"/"+k,"Parâmetro fora do limite.");
        }
    }
    check(!sampled || score.contains("render"),"/render","Motor de amostras exige banco instalado.","BANK_INVALID");
    if(!score.contains("engine")) score["engine"] = "procedural-0.1.0";
    if (!score.contains("seed")) score["seed"] = 1;
    integer(score["seed"], 0, 2147483647);
    const auto& timing = score.at("timing");
    keys(timing,{"bpm","beats_per_bar","beat_unit","steps_per_bar","bar_count"},"/timing");
    integer(timing.at("bpm"), 40, 240);
    const int beats = integer(timing.at("beats_per_bar"), 1, 7);
    integer(timing.at("beat_unit"), 4, 4);
    const int steps = integer(timing.at("steps_per_bar"), 4, 32);
    require(steps % beats == 0, "Passos devem ser divisíveis pelo número de tempos.");
    auto& bars = score.at("bars");
    check(bars.is_array() && !bars.empty() && bars.size() <= max_bars,"/bars","Use de 1 a "+std::to_string(max_bars)+" compassos.","BAR_LIMIT");
    if(timing.contains("bar_count")) check(timing["bar_count"].is_number_integer() && timing["bar_count"]==bars.size(),"/timing/bar_count","Número de compassos divergente.");
    check(duration(score) <= max_duration,"/timing","Duração máxima: "+std::to_string(static_cast<int>(max_duration))+" segundos.","DURATION_LIMIT");
    std::size_t events = 0;
    double voice_seconds = 0;
    for (std::size_t index = 0; index < bars.size(); ++index) {
        auto& bar = bars[index];
        keys(bar,{"bar","label","silence","tracks"},"/bars/"+std::to_string(index));
        integer(bar.at("bar"), static_cast<int>(index + 1), static_cast<int>(index + 1));
        if (bar.contains("label")) text(bar["label"], 160);
        if (bar.contains("silence")) require(bar["silence"].is_boolean(), "Silêncio deve ser booleano.");
        auto& tracks = bar.at("tracks");
        require(tracks.is_object(), "Faixas inválidas.");
        if(tracks.contains("tom_high")) {
            check(!tracks.contains("tom"),"/bars/"+std::to_string(index)+"/tracks/tom_high","Colisão entre tom e tom_high.","ALIAS_COLLISION");
            tracks["tom"]=tracks["tom_high"]; tracks.erase("tom_high");
        }
        for (const auto& [instrument, notes] : tracks.items()) {
            if(score.contains("instruments")) check(std::find(declared.begin(),declared.end(),instrument)!=declared.end(),"/bars/"+std::to_string(index)+"/tracks/"+instrument,"Instrumento não declarado.");
            require(std::find(instruments.begin(), instruments.end(), instrument) != instruments.end(), "Instrumento desconhecido.");
            require(notes.is_array() && notes.size() <= static_cast<std::size_t>(steps), "Eventos inválidos.");
            std::array<bool, 32> occupied{};
            for (const auto& note : notes) {
                require(note.is_array() && note.size() == 2, "Evento deve conter [passo, intensidade].");
                const auto step = integer(note[0], 0, steps - 1);
                integer(note[1], 1, 127);
                require(!occupied[step], "Passo duplicado na faixa.");
                occupied[step] = true;
                ++events;
                const std::array<double, 8> lengths = {0.7, 0.3, 0.09, 0.5, 0.5, 0.8, 1.5, 0.12};
                voice_seconds += lengths[static_cast<std::size_t>(std::find(instruments.begin(), instruments.end(), instrument) - instruments.begin())];
            }
            require(!bar.value("silence", false) || notes.empty(), "Compasso silencioso não admite eventos.");
        }
    }
    if(score.contains("controls")) {
        check(score["controls"].is_array() && score["controls"].size()<=128,"/controls","Controles inválidos.");
        std::vector<int> occupied;
        for(const auto& c:score["controls"]) {
            keys(c,{"bar","step","action","fade_ms"},"/controls");
            const int b=integer(c.at("bar"),1,static_cast<int>(bars.size()));
            const int step=integer(c.at("step"),0,steps-1);
            check(c.at("action")=="cut_all_tails","/controls/action","Ação não suportada.");
            check(c.at("fade_ms").is_number() && c["fade_ms"]>=0 && c["fade_ms"]<=1000,"/controls/fade_ms","Fade deve estar entre 0 e 1000 ms.");
            const int point=(b-1)*steps+step;
            check(std::find(occupied.begin(),occupied.end(),point)==occupied.end(),"/controls","Corte duplicado.");occupied.push_back(point);
            for(const auto& notes:bars[b-1]["tracks"]) for(const auto& note:notes) check(note[0]!=step,"/controls","Ataque simultâneo ao corte é ambíguo.","CUT_ATTACK_COLLISION");
        }
    }
    check(events <= max_events,"/bars","Quantidade de eventos excede "+std::to_string(max_events)+".","EVENT_LIMIT");
    check(voice_seconds <= max_voice_seconds,"/bars","Orçamento de síntese excede "+std::to_string(static_cast<int>(max_voice_seconds))+" segundos de voz.","VOICE_BUDGET_LIMIT");
    check(score.dump().size() <= max_score_bytes,"","Partitura excede 256 KiB.","SCORE_SIZE_LIMIT");
    return score;
}

static std::string render_impl(const Json& input, double* attenuation) {
    const auto score = validate(input);
    const bool layered=score["engine"]=="sample-0.2.0";
    const bool sampled=layered || score["engine"]=="sample-0.1.0";
    const auto bank=sampled ? std::optional<sample_bank::Bank>(sample_bank::load(bank_id(score))) : std::nullopt;
    const auto count = static_cast<std::size_t>(std::llround(duration(score) * rate));
    std::vector<std::array<double, 2>> samples(count, {0, 0});
    const auto& timing = score["timing"];
    const double bar_seconds = timing["beats_per_bar"].get<int>() * 60.0 / timing["bpm"].get<int>();
    const double step_seconds = bar_seconds / timing["steps_per_bar"].get<int>();
    const auto& bars = score["bars"];
    const bool modern=score["engine"]=="procedural-0.2.0";
    const double master=score.value("render",Json::object()).value("master_gain",1.0);
    sample_bank::RoundRobin round_robin;
    std::vector<std::size_t> closed_hats;
    if(layered) {
        for(std::size_t b=0;b<bars.size();++b) {
            const auto& tracks=bars[b]["tracks"];
            if(tracks.contains("hat_closed")) for(const auto& note:tracks["hat_closed"])
                closed_hats.push_back(static_cast<std::size_t>(std::llround((b*bar_seconds+note[0].get<int>()*step_seconds)*rate)));
        }
        std::sort(closed_hats.begin(),closed_hats.end());
    }
    for (std::size_t b = 0; b < bars.size(); ++b) {
        if (bars[b].value("silence", false)) continue;
        std::size_t stop = count;
        for (std::size_t next = b + 1; next < bars.size(); ++next) {
            if (bars[next].value("silence", false)) { stop = static_cast<std::size_t>(std::llround(next * bar_seconds * rate)); break; }
        }
        for (std::size_t instrument = 0; instrument < instruments.size(); ++instrument) {
            const auto& tracks = bars[b]["tracks"];
            if (!tracks.contains(instruments[instrument])) continue;
            // Sort only the new engine: old sample/procedural summation order is preserved.
            auto ordered=layered?tracks[instruments[instrument]]:Json::array();
            if(layered) std::sort(ordered.begin(),ordered.end(),[](const Json& a,const Json& b){return a[0]<b[0];});
            const auto& notes=layered?ordered:tracks[instruments[instrument]];
            for (const auto& note : notes) {
                const int step = note[0].get<int>();
                double gain = note[1].get<int>() / 127.0 * 0.42;
                const sample_bank::Voice* voice_ptr=nullptr;
                if(layered) {
                    const int velocity=note[1].get<int>();
                    const auto layer=sample_bank::layer_for(velocity);
                    voice_ptr=&round_robin.next(*bank,instrument,layer,score["seed"].get<std::uint32_t>()).voice;
                    gain=0.8*velocity/sample_bank::velocities[layer];
                } else if(sampled) {
                    gain=note[1].get<int>() / 100.0 * 0.8;
                    voice_ptr=&bank->voices[instrument];
                }
                double pan = (static_cast<int>(instrument % 3) - 1) * 0.22;
                for(const auto& i:score.value("instruments",Json::array())) if(i["id"]==instruments[instrument]) {gain*=i.value("gain",1.0);pan=i.value("pan",pan);}
                gain*=master;
                const auto start = static_cast<std::size_t>(std::llround((b * bar_seconds + step * step_seconds) * rate));
                const std::array<double, 8> lengths = {0.7, 0.3, 0.09, 0.5, 0.5, 0.8, 1.5, 0.12};
                auto end = std::min(stop, start + (sampled ? voice_ptr->size() : static_cast<std::size_t>(lengths[instrument] * rate)));
                double fade=0.003;
                for(const auto& c:score.value("controls",Json::array())) {
                    const auto cut=static_cast<std::size_t>(std::llround(((c["bar"].get<int>()-1)*bar_seconds+c["step"].get<int>()*step_seconds)*rate));
                    if(cut>start && cut<=end) {end=cut;fade=c["fade_ms"].get<double>()/1000;}
                }
                if(layered && instrument==3) { // open hi-hat, choked by the closed hi-hat
                    const auto close=std::lower_bound(closed_hats.begin(),closed_hats.end(),start);
                    if(close!=closed_hats.end() && *close<end) {end=*close;fade=0.005;}
                }
                // Sample engine shares exact timing, gain, pan and cut boundaries.
                // Legacy oscillator path below remains byte-for-byte unchanged.
                if(sampled) {
                    const auto& voice=*voice_ptr;
                    const double left=std::sqrt(1-pan),right=std::sqrt(1+pan);
                    for(auto frame=start;frame<end;++frame) {
                        const double release=std::min(1.0,fade==0 ? 1.0 : (end-frame)/(rate*fade));
                        samples[frame][0]+=voice[frame-start][0]*gain*left*release;
                        samples[frame][1]+=voice[frame-start][1]*gain*right*release;
                    }
                    continue;
                }
                std::uint32_t random = score["seed"].get<std::uint32_t>() ^
                    (static_cast<std::uint32_t>(b + 1) * 73856093u) ^
                    (static_cast<std::uint32_t>(instrument + 1) * 19349663u) ^
                    (static_cast<std::uint32_t>(step + 1) * 83492791u);
                double previous = 0;
                double phase = 0;

                for (auto frame = start; frame < end; ++frame) {
                    const double t = (frame - start) / static_cast<double>(rate);
                    random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                    const double noise = random / 2147483647.5 - 1.0;
                    const double high = (noise - previous) * 0.5;
                    previous = noise;
                    double sound = 0;
                    switch (instrument) {
                    case 0: phase += 2 * pi * (46 + 105 * std::exp(-35 * t)) / rate;
                        sound = std::sin(phase) * std::exp(-9 * t) + noise * 0.13 * std::exp(-180 * t); break;
                    case 1: sound = (noise * 0.8 + std::sin(2 * pi * 180 * t) * 0.3) * std::exp(-19 * t); break;
                    case 2: sound = high * std::exp(-65 * t); break;
                    case 3: sound = high * std::exp(-10 * t); break;
                    case 4: case 5: phase += 2 * pi * ((instrument == 4 ? 120 : 65) + 55 * std::exp(-20 * t)) / rate;
                        sound = std::sin(phase) * std::exp(-(instrument == 4 ? 9 : 6) * t); break;
                    case 6: sound = (high * 0.8 + std::sin(2 * pi * 3711 * t) * 0.1) * std::exp(-4 * t); break;
                    case 7: sound = (std::sin(2 * pi * 880 * t) + noise * 0.45) * std::exp(-65 * t); break;
                    }
                    const double attack = std::min(1.0, t * 1500);
                    const double release = std::min(1.0, fade==0 ? 1.0 : (end - frame) / (rate * fade));
                    samples[frame][0] += sound * gain * attack * release * std::sqrt((1 - pan) * 0.5);
                    samples[frame][1] += sound * gain * attack * release * std::sqrt((1 + pan) * 0.5);
                }
            }
        }
    }
    double peak = 1;
    for (const auto& frame : samples) for (double value : frame) peak = std::max(peak, std::abs(value));
    if(attenuation) *attenuation=sampled ? 1.0/peak : 1.0;
    std::string output;
    output.reserve(44 + count * 4);
    const auto put = [&output](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) output.push_back(static_cast<char>((value >> (i * 8)) & 255));
    };
    output += "RIFF"; put(static_cast<std::uint32_t>(36 + count * 4), 4); output += "WAVEfmt ";
    put(16, 4); put(1, 2); put(2, 2); put(rate, 4); put(rate * 4, 4); put(4, 2); put(16, 2);
    output += "data"; put(static_cast<std::uint32_t>(count * 4), 4);
    for (const auto& frame : samples) for (double value : frame) {
        const auto pcm = static_cast<std::int16_t>(std::llround((modern ? std::clamp(value,-1.0,1.0) : value / peak) * 30000));
        put(static_cast<std::uint16_t>(pcm), 2);
    }
    return output;
}

std::string render(const Json& input) { return render_impl(input,nullptr); }

PodcastResponse handle(const PodcastRequest& request, const std::filesystem::path& root, const std::string& owner) {
    const auto enabled = std::getenv("SISTER_SOUND_LAB_ENABLED");
    if (enabled && std::string(enabled) == "0") return reply(404, {{"error", "Sound Lab desativado."}});
    if (owner.empty()) return reply(503, {{"error", "Workspace local indisponível."}});
    const auto origin = request.headers.find("origin"), host = request.headers.find("host");
    if (request.method != "GET" && origin != request.headers.end() &&
        (host == request.headers.end() || origin->second != "http://" + host->second))
        return reply(403, {{"error", "Origem não permitida."}});
    try {
        const auto directory = root / owner;
        require(!std::filesystem::is_symlink(root) && !std::filesystem::is_symlink(directory), "Diretório inválido.");
        std::filesystem::create_directories(directory);
        std::filesystem::permissions(root, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
        std::filesystem::permissions(directory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
        Lock lock(directory / ".lock");
        const std::string prefix = "/api/sound-lab/";
        const auto action = request.path.substr(prefix.size());
        if(action=="capabilities" && request.method=="GET") return reply(200,capabilities());
        Json body;
        if (request.method == "POST" || request.method == "PUT" || request.method == "DELETE") {
            // A criação preserva score, source e source_text; cada partitura mantém seu limite.
            const auto request_limit = ((action == "projects" && request.method == "POST") ||
                (action.rfind("projects/", 0) == 0 && request.method == "PUT"))
                ? max_project_request_bytes : max_score_bytes;
            check(request.body.size() <= request_limit,"","Requisição excede "+std::to_string(request_limit/1024)+" KiB.","REQUEST_SIZE_LIMIT");
            int depth = 0;
            bool quoted = false, escaped = false;
            for (const char character : request.body) {
                if (quoted) {
                    if (escaped) escaped = false;
                    else if (character == '\\') escaped = true;
                    else if (character == '\"') quoted = false;
                } else if (character == '\"') quoted = true;
                else if (character == '{' || character == '[') {
                    ++depth;
                    require(depth <= 32, "JSON excede a profundidade permitida.");
                } else if (character == '}' || character == ']') --depth;
            }
            body = Json::parse(request.body);
        }
        // Separate contracts: the percussion 0.1.0 path stays unchanged.
        if ((action == "bass/validate" || action == "bass/render" ||
             action == "arrangement/validate" || action == "arrangement/render") && request.method == "POST") {
            const bool bass = action.rfind("bass/", 0) == 0;
            const auto score = bass ? layers::validate_bass(body) :
                layers::validate_arrangement(body, [](Json s) { return validate(std::move(s)); });
            if (action.ends_with("/validate")) return reply(200, {{"score", score}});
            PodcastResponse result;
            double attenuation = 1.0;
            result.body = bass ? layers::wav(layers::bass_pcm(score), &attenuation) :
                layers::arrangement_wav(score, [](const Json& s) { return render(s); }, &attenuation);
            result.media_type = "audio/wav";
            result.headers = "X-Sound-Lab-Wav-SHA256: " + hash(result.body) + "\r\n";
            result.headers += "X-Sound-Lab-Mix-Attenuation: " + std::to_string(attenuation) + "\r\n";
            result.headers += "Content-Disposition: attachment; filename=\"sound-lab-layers.wav\"\r\n";
            return result;
        }
        if ((action == "validate" || action == "render") && request.method == "POST") {
            const auto score = validate(body);
            if (action == "validate") return reply(200, {{"score", score}, {"duration_seconds", duration(score)}, {"report",report(body,score)}});
            PodcastResponse result;
            double attenuation=1.0;
            result.body = render_impl(score,&attenuation);
            result.media_type = "audio/wav";
            result.headers = "X-Sound-Lab-Wav-SHA256: " + hash(result.body) + "\r\n";
            if(score.at("engine")=="sample-0.1.0" || score.at("engine")=="sample-0.2.0") result.headers += "X-Sound-Lab-Sample-Attenuation: " + std::to_string(attenuation) + "\r\n";
            result.headers += "Content-Disposition: attachment; filename=\"sound-lab.wav\"\r\n";
            return result;
        }
        if (action == "projects" && request.method == "GET") {
            Json records = Json::array();
            for (const auto& entry : std::filesystem::directory_iterator(directory)) {
                if (!std::regex_match(entry.path().filename().string(), std::regex("[0-9a-f]{32}\\.json"))) continue;
                const auto record = read(entry.path());
                records.push_back({{"id", record.at("id")}, {"version", record.at("version")},
                                   {"title", record.at("score").at("title")}, {"duration_seconds", duration(record.at("score"))}});
            }
            return reply(200, records);
        }
        if (action == "projects" && request.method == "POST") {
            std::size_t count = 0;
            for (const auto& entry : std::filesystem::directory_iterator(directory)) if (entry.path().extension() == ".json") ++count;
            require(count < 200, "Limite de 200 projetos atingido.");
            const auto source=body.contains("score") ? body.value("source",body.at("score")) : body;
            const auto score = validate(body.contains("score") ? body.at("score") : body);
            validate(source);
            const auto id = opaque_id();
            Json record = {{"id", id}, {"version", 1}, {"score", score}, {"source",source}, {"normalized_source",validate(source)}, {"provenance",provenance(source,score)}};
            if(body.contains("score") && body.contains("source_text")) {
                check(body["source_text"].is_string(),"/source_text","Esperado texto JSON original.");
                const auto original=body["source_text"].get<std::string>();
                check(original.size()<=max_score_bytes,"/source_text","Fonte original excede 256 KiB.","SOURCE_SIZE_LIMIT");
                check(Json::parse(original)==source,"/source_text","Texto original difere da fonte.");
                record["source_text"]=original;record["source_bytes_sha256"]=hash(original);
            }
            save(directory / (id + ".json"), record);
            return reply(201, record);
        }
        if (action.rfind("projects/", 0) == 0) {
            const auto id = action.substr(9);
            require(std::regex_match(id, std::regex("[0-9a-f]{32}")), "ID inválido.");
            const auto path = directory / (id + ".json");
            if (!std::filesystem::exists(path)) return reply(404, {{"error", "Projeto não encontrado."}});
            auto record = read(path);
            if (request.method == "GET") return reply(200, record);
            if (request.method == "PUT" || request.method == "DELETE") {
                if (!body.contains("version") || body["version"] != record["version"])
                    return reply(409, {{"error", "Projeto alterado em outra aba. Reabra antes de salvar."}});
                if (request.method == "DELETE") { std::filesystem::remove(path); return reply(200, {{"deleted", true}}); }
                if(!record.contains("source")) { record["source"]=record["score"]; record["normalized_source"]=validate(record["score"]); }
                record["score"] = validate(body.at("score"));
                record["provenance"]=provenance(record["source"],record["score"]);
                record["version"] = record["version"].get<int>() + 1;
                save(path, record);
                return reply(200, record);
            }
        }
        return reply(404, {{"error", "Endpoint não encontrado."}});
    } catch (const Diagnostic& error) { return reply(400, {{"error",error.what()},{"report",{{"valid",false},{"diagnostics",Json::array({{{"code",error.code},{"path",error.path},{"severity","error"},{"message",error.what()}}})}}}});
    } catch (const Json::exception&) { return reply(400, {{"error", "JSON inválido ou campos obrigatórios ausentes."},{"report",{{"valid",false},{"diagnostics",Json::array({{{"code","INVALID_JSON_OR_TYPE"},{"path",""},{"severity","error"}}})}}}});
    } catch (const std::invalid_argument& error) { return reply(400, {{"error", error.what()},{"report",{{"valid",false},{"diagnostics",Json::array({{{"code","INVALID_SCORE"},{"path",""},{"severity","error"},{"message",error.what()}}})}}}});
    } catch (const std::exception&) { return reply(503, {{"error", "Armazenamento do Sound Lab indisponível."}}); }
}
}
