#include "sister/animation.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <limits>
#include <regex>
#include <set>
#include <unordered_map>

namespace sister::animation {

namespace {

bool valid_identifier(const std::string& value) {
    static const std::regex kPattern("^[A-Za-z0-9._-]{1,64}$");
    return std::regex_match(value, kPattern) && value != "." && value != "..";
}

bool valid_posix_relative_path(const std::string& path) {
    if (path.empty() || path.size() > 512 || path.front() == '/' || path.back() == '/') {
        return false;
    }
    for (unsigned char c : path) {
        if (c < 32 || c == 127 || c == '\\') {
            return false;
        }
    }
    if (path.find("://") != std::string::npos) {
        return false;
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto slash = path.find('/', start);
        const auto len = (slash == std::string::npos) ? (path.size() - start) : (slash - start);
        if (len == 0) {
            return false; // Empty segment "//"
        }
        const auto segment = std::string_view(path).substr(start, len);
        if (segment == "." || segment == "..") {
            return false;
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return path != "manifest.json";
}

void reject_unknown_keys(const nlohmann::json& obj, const std::set<std::string>& allowed, const std::string& context) {
    if (!obj.is_object()) {
        throw AnimationError(400, "invalid_manifest", context + " deve ser um objeto JSON.");
    }
    for (const auto& [key, _] : obj.items()) {
        if (!allowed.contains(key)) {
            throw AnimationError(400, "unsupported_field",
                                 "Campo não suportado em " + context + ": " + key);
        }
    }
}

int require_int(const nlohmann::json& obj, const std::string& key, const std::string& context) {
    if (!obj.contains(key)) {
        throw AnimationError(400, "missing_field", "Campo obrigatório ausente em " + context + ": " + key);
    }
    const auto& val = obj.at(key);
    if (!val.is_number_integer() || val.is_boolean()) {
        throw AnimationError(400, "invalid_field", "Campo " + key + " em " + context + " deve ser inteiro.");
    }
    if (val < std::numeric_limits<int>::min() || val > std::numeric_limits<int>::max()) {
        throw AnimationError(400, "invalid_field", "Inteiro fora do intervalo em " + context + "." + key);
    }
    return val.get<int>();
}

double require_finite_number(const nlohmann::json& obj, const std::string& key, const std::string& context) {
    if (!obj.contains(key)) {
        throw AnimationError(400, "missing_field", "Campo obrigatório ausente em " + context + ": " + key);
    }
    const auto& val = obj.at(key);
    if (!val.is_number() || val.is_boolean()) {
        throw AnimationError(400, "invalid_field", "Campo " + key + " em " + context + " deve ser numérico.");
    }
    const double d = val.get<double>();
    if (!std::isfinite(d)) {
        throw AnimationError(400, "non_finite_number", "Valor não finito em " + context + "." + key);
    }
    return d;
}

std::string require_string(const nlohmann::json& obj, const std::string& key, const std::string& context) {
    if (!obj.contains(key) || !obj.at(key).is_string()) {
        throw AnimationError(400, "invalid_field", "Campo " + key + " em " + context + " deve ser texto.");
    }
    return obj.at(key).get<std::string>();
}

std::string validate_metadata_text(const nlohmann::json& obj, const std::string& key, const std::string& context) {
    if (!obj.contains(key)) {
        return "";
    }
    if (!obj.at(key).is_string()) {
        throw AnimationError(400, "invalid_field", "Campo " + key + " em " + context + " deve ser texto.");
    }
    const auto value = obj.at(key).get<std::string>();
    if (value.size() > 2000) {
        throw AnimationError(400, "field_too_large", "Campo " + key + " em " + context + " excede 2000 bytes.");
    }
    for (unsigned char c : value) {
        if ((c < 32 && c != '\n' && c != '\r' && c != '\t') || c == 127) {
            throw AnimationError(400, "invalid_field", "Caractere de controle inválido em " + context + "." + key);
        }
    }
    return value;
}

} // namespace

std::string validate_title(const std::string& title) {
    std::size_t codepoints = 0;
    for (std::size_t i = 0; i < title.size(); ++i) {
        const auto c = static_cast<unsigned char>(title[i]);
        if (c < 32 || c == 127) {
            throw AnimationError(400, "invalid_title", "Informe um nome válido de até 160 caracteres.");
        }
        if ((c & 0xc0) != 0x80) {
            ++codepoints;
        }
    }
    if (title.empty() || codepoints > kMaxTitleChars || title.size() > 640 ||
        title.find_first_not_of(' ') == std::string::npos) {
        throw AnimationError(400, "invalid_title", "Informe um nome de até 160 caracteres.");
    }
    return title;
}

const Asset* Manifest::find_asset(const std::string& id) const {
    for (const auto& asset : assets) {
        if (asset.id == id) {
            return &asset;
        }
    }
    return nullptr;
}

Manifest parse_and_validate_manifest(const nlohmann::json& j) {
    reject_unknown_keys(j, {"schema", "title", "format", "assets", "takes", "audio", "provenance"}, "manifest");

    const auto schema = require_string(j, "schema", "manifest");
    if (schema != "sister.animation/1.0") {
        throw AnimationError(400, "unsupported_schema",
                             "Versão de contrato não suportada: " + schema);
    }

    Manifest m;
    m.schema = schema;
    m.title = validate_title(require_string(j, "title", "manifest"));

    if (!j.contains("format") || !j.at("format").is_object()) {
        throw AnimationError(400, "invalid_format", "O campo format é obrigatório.");
    }
    const auto& fmt = j.at("format");
    reject_unknown_keys(fmt, {"width", "height", "fps"}, "format");
    m.width = require_int(fmt, "width", "format");
    m.height = require_int(fmt, "height", "format");
    m.fps = require_int(fmt, "fps", "format");

    const bool valid_res = (m.width == 960 && m.height == 540) || (m.width == 1920 && m.height == 1080);
    if (!valid_res) {
        throw AnimationError(400, "unsupported_resolution",
                             "Resolução não suportada em v1.0 (use 960x540 ou 1920x1080).");
    }
    if (m.fps != 24 && m.fps != 30) {
        throw AnimationError(400, "unsupported_fps", "FPS não suportado em v1.0 (use 24 ou 30).");
    }

    if (!j.contains("assets") || !j.at("assets").is_array() || j.at("assets").empty()) {
        throw AnimationError(400, "invalid_assets", "O manifesto deve declarar ao menos um ativo.");
    }
    if (j.at("assets").size() > kMaxEntries) {
        throw AnimationError(413, "too_many_assets", "Quantidade de ativos excede o limite do pacote.");
    }

    std::unordered_map<std::string, std::string> asset_kinds;
    std::set<std::string> seen_paths;
    for (std::size_t idx = 0; idx < j.at("assets").size(); ++idx) {
        const auto& a_json = j.at("assets").at(idx);
        const std::string ctx = "assets[" + std::to_string(idx) + "]";
        reject_unknown_keys(a_json, {"id", "path", "kind"}, ctx);
        Asset asset;
        asset.id = require_string(a_json, "id", ctx);
        asset.path = require_string(a_json, "path", ctx);
        asset.kind = require_string(a_json, "kind", ctx);

        if (!valid_identifier(asset.id)) {
            throw AnimationError(400, "invalid_asset_id", "Identificador de ativo inválido: " + asset.id);
        }
        if (!valid_posix_relative_path(asset.path)) {
            throw AnimationError(400, "invalid_asset_path", "Caminho de ativo inválido: " + asset.path);
        }
        if (asset.kind != "image" && asset.kind != "audio") {
            throw AnimationError(400, "invalid_asset_kind", "Tipo de ativo não suportado: " + asset.kind);
        }
        if (!asset_kinds.emplace(asset.id, asset.kind).second) {
            throw AnimationError(400, "duplicate_asset_id", "ID de ativo duplicado: " + asset.id);
        }
        if (!seen_paths.insert(asset.path).second) {
            throw AnimationError(400, "duplicate_asset_path", "Caminho de ativo duplicado: " + asset.path);
        }
        m.assets.push_back(std::move(asset));
    }

    if (!j.contains("takes") || !j.at("takes").is_array() || j.at("takes").empty()) {
        throw AnimationError(400, "invalid_takes", "O manifesto deve conter ao menos um take.");
    }
    if (j.at("takes").size() > kMaxTakes) {
        throw AnimationError(413, "too_many_takes", "O projeto excede o limite de 60 takes.");
    }

    std::set<std::string> seen_take_ids;
    long long total_frames = 0;

    for (std::size_t t_idx = 0; t_idx < j.at("takes").size(); ++t_idx) {
        const auto& t_json = j.at("takes").at(t_idx);
        const std::string t_ctx = "takes[" + std::to_string(t_idx) + "]";
        reject_unknown_keys(t_json, {"id", "title", "frames", "transition_out", "layers"}, t_ctx);

        Take take;
        take.id = require_string(t_json, "id", t_ctx);
        if (!valid_identifier(take.id)) {
            throw AnimationError(400, "invalid_take_id", "ID de take inválido: " + take.id);
        }
        if (!seen_take_ids.insert(take.id).second) {
            throw AnimationError(400, "duplicate_take_id", "ID de take duplicado: " + take.id);
        }
        take.title = validate_title(require_string(t_json, "title", t_ctx));
        take.frames = require_int(t_json, "frames", t_ctx);
        if (take.frames < 1) {
            throw AnimationError(400, "invalid_take_frames", "Take " + take.id + " precisa de ao menos 1 quadro.");
        }
        total_frames += take.frames;
        if (static_cast<double>(total_frames) / static_cast<double>(m.fps) > kMaxDurationSeconds) {
            throw AnimationError(413, "duration_limit_exceeded",
                                 "Duração total excede o limite de 180 segundos.");
        }

        if (t_json.contains("transition_out")) {
            const auto& tr = t_json.at("transition_out");
            reject_unknown_keys(tr, {"type"}, t_ctx + ".transition_out");
            take.transition_out = require_string(tr, "type", t_ctx + ".transition_out");
            if (take.transition_out != "cut") {
                throw AnimationError(400, "unsupported_transition",
                                     "Transição não suportada em v1.0: " + take.transition_out);
            }
        }

        if (!t_json.contains("layers") || !t_json.at("layers").is_array() || t_json.at("layers").empty()) {
            throw AnimationError(400, "invalid_layers", "Take " + take.id + " deve conter ao menos uma camada.");
        }
        if (t_json.at("layers").size() > kMaxLayersPerTake) {
            throw AnimationError(413, "too_many_layers",
                                 "Take " + take.id + " excede o limite de 16 camadas.");
        }

        std::set<std::string> seen_layer_ids;
        std::set<int> seen_z;
        for (std::size_t l_idx = 0; l_idx < t_json.at("layers").size(); ++l_idx) {
            const auto& l_json = t_json.at("layers").at(l_idx);
            const std::string l_ctx = t_ctx + ".layers[" + std::to_string(l_idx) + "]";
            reject_unknown_keys(l_json, {"id", "asset", "z", "keyframes"}, l_ctx);

            Layer layer;
            layer.id = require_string(l_json, "id", l_ctx);
            if (!valid_identifier(layer.id)) {
                throw AnimationError(400, "invalid_layer_id", "ID de camada inválido: " + layer.id);
            }
            if (!seen_layer_ids.insert(layer.id).second) {
                throw AnimationError(400, "duplicate_layer_id",
                                     "ID de camada duplicado no take " + take.id + ": " + layer.id);
            }
            layer.asset = require_string(l_json, "asset", l_ctx);
            auto asset_it = asset_kinds.find(layer.asset);
            if (asset_it == asset_kinds.end()) {
                throw AnimationError(400, "missing_asset_ref",
                                     "Camada " + layer.id + " referencia ativo inexistente: " + layer.asset);
            }
            if (asset_it->second != "image") {
                throw AnimationError(400, "invalid_asset_ref_kind",
                                     "Camada " + layer.id + " deve referenciar uma imagem.");
            }
            layer.z = require_int(l_json, "z", l_ctx);
            if (!seen_z.insert(layer.z).second) {
                throw AnimationError(400, "duplicate_z",
                                     "Ordem z duplicada no take " + take.id + ": " + std::to_string(layer.z));
            }

            if (!l_json.contains("keyframes") || !l_json.at("keyframes").is_array() ||
                l_json.at("keyframes").empty()) {
                throw AnimationError(400, "invalid_keyframes",
                                     "Camada " + layer.id + " precisa de ao menos um keyframe.");
            }
            int prev_frame = -1;
            for (std::size_t k_idx = 0; k_idx < l_json.at("keyframes").size(); ++k_idx) {
                const auto& k_json = l_json.at("keyframes").at(k_idx);
                const std::string k_ctx = l_ctx + ".keyframes[" + std::to_string(k_idx) + "]";
                reject_unknown_keys(k_json, {"frame", "x", "y", "scale", "opacity"}, k_ctx);

                Keyframe kf;
                kf.frame = require_int(k_json, "frame", k_ctx);
                kf.x = require_finite_number(k_json, "x", k_ctx);
                kf.y = require_finite_number(k_json, "y", k_ctx);
                kf.scale = require_finite_number(k_json, "scale", k_ctx);
                kf.opacity = require_finite_number(k_json, "opacity", k_ctx);

                if (k_idx == 0 && kf.frame != 0) {
                    throw AnimationError(400, "missing_frame_zero",
                                         "O primeiro keyframe da camada " + layer.id + " deve estar no quadro 0.");
                }
                if (kf.frame <= prev_frame || kf.frame >= take.frames) {
                    throw AnimationError(400, "invalid_keyframe_frame",
                                         "Índice de quadro inválido em " + k_ctx + ".");
                }
                prev_frame = kf.frame;

                if (kf.x < -100000.0 || kf.x > 100000.0 || kf.y < -100000.0 || kf.y > 100000.0) {
                    throw AnimationError(400, "invalid_position", "Posição fora dos limites em " + k_ctx + ".");
                }
                if (kf.scale <= 0.0 || kf.scale > 64.0) {
                    throw AnimationError(400, "invalid_scale", "Escala deve estar entre (0, 64] em " + k_ctx + ".");
                }
                if (kf.opacity < 0.0 || kf.opacity > 1.0) {
                    throw AnimationError(400, "invalid_opacity",
                                         "Opacidade deve estar entre 0 e 1 em " + k_ctx + ".");
                }
                layer.keyframes.push_back(kf);
            }
            take.layers.push_back(std::move(layer));
        }
        m.takes.push_back(std::move(take));
    }

    if (j.contains("audio")) {
        if (!j.at("audio").is_array()) {
            throw AnimationError(400, "invalid_audio", "O campo audio deve ser um array.");
        }
        if (j.at("audio").size() > 64) {
            throw AnimationError(413, "too_many_audio_tracks", "Quantidade excessiva de faixas de áudio.");
        }
        for (std::size_t idx = 0; idx < j.at("audio").size(); ++idx) {
            const auto& a_json = j.at("audio").at(idx);
            const std::string a_ctx = "audio[" + std::to_string(idx) + "]";
            reject_unknown_keys(a_json, {"asset", "start_frame", "gain"}, a_ctx);

            AudioTrack track;
            track.asset = require_string(a_json, "asset", a_ctx);
            auto asset_it = asset_kinds.find(track.asset);
            if (asset_it == asset_kinds.end()) {
                throw AnimationError(400, "missing_audio_asset_ref",
                                     "Faixa de áudio referencia ativo inexistente: " + track.asset);
            }
            if (asset_it->second != "audio") {
                throw AnimationError(400, "invalid_audio_asset_kind",
                                     "Faixa de áudio deve referenciar um ativo de áudio: " + track.asset);
            }
            track.start_frame = require_int(a_json, "start_frame", a_ctx);
            if (track.start_frame < 0 || static_cast<long long>(track.start_frame) >= total_frames) {
                throw AnimationError(400, "invalid_audio_start_frame",
                                     "start_frame fora dos limites do vídeo em " + a_ctx + ".");
            }
            track.gain = require_finite_number(a_json, "gain", a_ctx);
            if (track.gain < 0.0 || track.gain > 1.0) {
                throw AnimationError(400, "invalid_audio_gain",
                                     "Ganho de áudio deve estar entre 0 e 1 em " + a_ctx + ".");
            }
            m.audio.push_back(std::move(track));
        }
    }

    if (j.contains("provenance")) {
        const auto& p_json = j.at("provenance");
        reject_unknown_keys(p_json, {"source", "artist", "license", "notes"}, "provenance");
        m.provenance.present = true;
        m.provenance.source = validate_metadata_text(p_json, "source", "provenance");
        m.provenance.artist = validate_metadata_text(p_json, "artist", "provenance");
        m.provenance.license = validate_metadata_text(p_json, "license", "provenance");
        m.provenance.notes = validate_metadata_text(p_json, "notes", "provenance");
    }

    return m;
}

nlohmann::json serialize_manifest(const Manifest& m) {
    nlohmann::json assets_json = nlohmann::json::array();
    for (const auto& a : m.assets) {
        assets_json.push_back({{"id", a.id}, {"path", a.path}, {"kind", a.kind}});
    }

    nlohmann::json takes_json = nlohmann::json::array();
    for (const auto& t : m.takes) {
        nlohmann::json layers_json = nlohmann::json::array();
        for (const auto& l : t.layers) {
            nlohmann::json kf_json = nlohmann::json::array();
            for (const auto& k : l.keyframes) {
                kf_json.push_back({{"frame", k.frame}, {"x", k.x}, {"y", k.y}, {"scale", k.scale}, {"opacity", k.opacity}});
            }
            layers_json.push_back({{"id", l.id}, {"asset", l.asset}, {"z", l.z}, {"keyframes", kf_json}});
        }
        takes_json.push_back({{"id", t.id},
                              {"title", t.title},
                              {"frames", t.frames},
                              {"transition_out", {{"type", t.transition_out}}},
                              {"layers", layers_json}});
    }

    nlohmann::json audio_json = nlohmann::json::array();
    for (const auto& tr : m.audio) {
        audio_json.push_back({{"asset", tr.asset}, {"start_frame", tr.start_frame}, {"gain", tr.gain}});
    }

    nlohmann::json out = {
        {"schema", m.schema},
        {"title", m.title},
        {"format", {{"width", m.width}, {"height", m.height}, {"fps", m.fps}}},
        {"assets", assets_json},
        {"takes", takes_json},
        {"audio", audio_json},
    };
    if (m.provenance.present) {
        nlohmann::json prov = nlohmann::json::object();
        if (!m.provenance.source.empty()) {
            prov["source"] = m.provenance.source;
        }
        if (!m.provenance.artist.empty()) {
            prov["artist"] = m.provenance.artist;
        }
        if (!m.provenance.license.empty()) {
            prov["license"] = m.provenance.license;
        }
        if (!m.provenance.notes.empty()) {
            prov["notes"] = m.provenance.notes;
        }
        out["provenance"] = prov;
    }
    return out;
}

Timeline compile_timeline(const Manifest& m) {
    Timeline tl;
    tl.width = m.width;
    tl.height = m.height;
    tl.fps = m.fps;

    std::unordered_map<std::string, std::string> asset_paths;
    for (const auto& a : m.assets) {
        asset_paths[a.id] = a.path;
    }

    int cursor = 0;
    for (std::size_t t_idx = 0; t_idx < m.takes.size(); ++t_idx) {
        const auto& take = m.takes[t_idx];
        tl.spans.push_back(TakeSpan{static_cast<int>(t_idx), take.id, take.title, cursor, take.frames});

        std::vector<const Layer*> ordered_layers;
        ordered_layers.reserve(take.layers.size());
        for (const auto& layer : take.layers) {
            ordered_layers.push_back(&layer);
        }
        std::sort(ordered_layers.begin(), ordered_layers.end(),
                  [](const Layer* a, const Layer* b) { return a->z < b->z; });

        for (int f = 0; f < take.frames; ++f) {
            ResolvedFrame rf;
            rf.global_frame = cursor + f;
            rf.take_index = static_cast<int>(t_idx);
            rf.take_frame = f;
            rf.time_seconds = static_cast<double>(rf.global_frame) / static_cast<double>(m.fps);
            rf.layers.reserve(ordered_layers.size());

            for (const Layer* layer : ordered_layers) {
                const auto& kfs = layer->keyframes;
                Keyframe resolved = kfs.front();
                if (f >= kfs.back().frame) {
                    resolved = kfs.back();
                } else {
                    for (std::size_t i = 0; i + 1 < kfs.size(); ++i) {
                        const auto& k0 = kfs[i];
                        const auto& k1 = kfs[i + 1];
                        if (f >= k0.frame && f <= k1.frame) {
                            const double span = static_cast<double>(k1.frame - k0.frame);
                            const double t = (span > 0.0) ? static_cast<double>(f - k0.frame) / span : 0.0;
                            resolved.frame = f;
                            resolved.x = k0.x + (k1.x - k0.x) * t;
                            resolved.y = k0.y + (k1.y - k0.y) * t;
                            resolved.scale = k0.scale + (k1.scale - k0.scale) * t;
                            resolved.opacity = k0.opacity + (k1.opacity - k0.opacity) * t;
                            break;
                        }
                    }
                }
                rf.layers.push_back(ResolvedLayer{layer->id, layer->asset, asset_paths.at(layer->asset), layer->z,
                                                  resolved.x, resolved.y, resolved.scale, resolved.opacity});
            }
            tl.frames.push_back(std::move(rf));
        }
        cursor += take.frames;
    }

    tl.total_frames = cursor;
    tl.duration_seconds = static_cast<double>(tl.total_frames) / static_cast<double>(m.fps);
    return tl;
}

const ResolvedFrame& Timeline::resolve_frame(int global_frame) const {
    if (global_frame < 0 || global_frame >= total_frames) {
        throw AnimationError(400, "frame_out_of_range", "Quadro solicitado fora do intervalo da timeline.");
    }
    return frames[static_cast<std::size_t>(global_frame)];
}

} // namespace sister::animation
