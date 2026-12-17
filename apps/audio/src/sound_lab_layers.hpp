#pragma once
// Experimental contracts independent of the legacy percussion renderer.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <initializer_list>
#include <utility>
#include <string>
#include <vector>

namespace sister_audio::sound_lab::layers {
using Json = nlohmann::json;
constexpr int rate = 44100;
constexpr int max_seconds = 120;
constexpr int max_bars = 64;
constexpr int max_layers = 8;
constexpr int max_notes = 2048;
constexpr double pi = 3.14159265358979323846;
inline void require(bool ok, const char* why) { if (!ok) throw std::invalid_argument(why); }
inline void keys(const Json& j, std::initializer_list<const char*> allowed) {
    require(j.is_object(), "Esperado objeto JSON.");
    for (auto it = j.begin(); it != j.end(); ++it) {
        bool ok = false;
        for (auto key : allowed) if (it.key() == key) ok = true;
        require(ok, "Campo desconhecido no contrato experimental.");
    }
}
inline int integer(const Json& j, int lo, int hi) {
    require(j.is_number_integer() && j >= lo && j <= hi, "Inteiro fora dos limites.");
    return j.get<int>();
}
inline double number(const Json& j, double lo, double hi) {
    require(j.is_number(), "Esperado número.");
    const auto n = j.get<double>();
    require(std::isfinite(n) && n >= lo && n <= hi, "Número fora dos limites.");
    return n;
}
inline void title(const Json& j) {
    require(j.is_string() && !j.get_ref<const std::string&>().empty() &&
        j.get_ref<const std::string&>().size() <= 240, "Título inválido.");
}
struct Time {
    int bpm, beats, steps;
    double step_seconds() const { return 60.0 * beats / bpm / steps; }
    std::size_t frame(int step) const { return static_cast<std::size_t>(std::llround((static_cast<double>(step) / steps) * beats * 60.0 / bpm * rate)); }
    bool operator==(const Time&) const = default;
};
inline Time timing(const Json& j) {
    // Legacy percussion scores can optionally contain bar_count.
    keys(j, {"bpm", "beats_per_bar", "beat_unit", "steps_per_bar", "bar_count"});
    const Time t{integer(j.at("bpm"),40,240), integer(j.at("beats_per_bar"),1,7),
        integer(j.at("steps_per_bar"),4,32)};
    integer(j.at("beat_unit"),4,4);
    require(t.steps % t.beats == 0, "Grade incompatível com o compasso.");
    return t;
}
inline void duration_limit(const Time& t, int bars) {
    require(bars >= 1 && bars <= max_bars && bars * t.steps * t.step_seconds() <= max_seconds,
        "Experimento limitado a 64 compassos e 120 segundos.");
}
inline Json validate_bass(Json score) {
    keys(score,{"format","version","title","instrument","timbre","timing","bar_count","notes"});
    require(score.at("format") == "SIS-SOUND-BASS" && score.at("version") == "0.1.0" &&
        score.at("instrument") == "bass" && score.at("timbre") == "procedural-finger-v1", "Contrato ou timbre de contrabaixo incompatível.");
    title(score.at("title"));
    const auto t = timing(score.at("timing"));
    require(!score["timing"].contains("bar_count"), "Use bar_count na raiz.");
    const int bars = integer(score.at("bar_count"),1,max_bars);
    duration_limit(t,bars);
    auto& notes = score.at("notes");
    require(notes.is_array() && notes.size() <= max_notes, "Quantidade de notas inválida.");
    for (const auto& n : notes) {
        keys(n,{"step","pitch","velocity","duration_steps"});
        const int start = integer(n.at("step"),0,bars*t.steps-1);
        integer(n.at("pitch"),28,67); // E1–G4, four-string initial scope.
        integer(n.at("velocity"),1,127);
        integer(n.at("duration_steps"),1,bars*t.steps-start);
    }
    std::sort(notes.begin(), notes.end(), [](const Json& a,const Json& b){return a.at("step").get<int>() < b.at("step").get<int>();});
    int end = 0;
    for (const auto& n : notes) {
        const int start = n.at("step").get<int>();
        require(start >= end,"Contrabaixo monofônico: notas sobrepostas.");
        end = start + n.at("duration_steps").get<int>();
    }
    return score;
}
// Fixed sample count and short attack/release; no normalization per bass note.
inline std::vector<float> bass_pcm(const Json& score) {
    const auto t = timing(score.at("timing"));
    const auto frames = t.frame(score.at("bar_count").get<int>()*t.steps);
    std::vector<float> pcm(frames*2,0.0f);
    for (const auto& n : score.at("notes")) {
        const int step = n.at("step").get<int>();
        const auto start = t.frame(step), end = t.frame(step+n.at("duration_steps").get<int>());
        const double f = 440.0*std::pow(2.0,(n.at("pitch").get<int>()-69)/12.0);
        const double gain = 0.40*n.at("velocity").get<int>()/127.0;
        for (auto i=start; i<end; ++i) {
            const double x = static_cast<double>(i-start)/rate;
            const double p = 2*pi*f*x;
            const double env = std::min(1.0,x/0.005)*std::min(1.0,static_cast<double>(end-i-1)/(rate*0.018));
            const double sample = gain*env*(0.72*std::sin(p)*std::exp(-0.9*x)+
                0.20*std::sin(2*p)*std::exp(-2.8*x)+0.08*std::sin(3*p)*std::exp(-5*x));
            pcm[2*i]=pcm[2*i+1]=static_cast<float>(sample);
        }
    }
    return pcm;
}
inline std::uint32_t read_le(const std::string& s,std::size_t pos,int bytes) {
    require(pos+bytes<=s.size(),"WAV truncado.");
    std::uint32_t result=0;
    for(int i=0;i<bytes;++i) result |= static_cast<std::uint32_t>(static_cast<unsigned char>(s[pos+i]))<<(8*i);
    return result;
}
// Only the canonical PCM returned by the existing Sound-Lab renderer is accepted.
inline std::vector<float> decode_legacy(const std::string& w,std::size_t expected) {
    require(w.size()>=44 && w.compare(0,4,"RIFF")==0 && w.compare(8,8,"WAVEfmt ")==0 &&
        read_le(w,16,4)==16 && read_le(w,20,2)==1 && read_le(w,22,2)==2 && read_le(w,24,4)==rate &&
        read_le(w,34,2)==16 && w.compare(36,4,"data")==0 && read_le(w,40,4)==expected*4 &&
        w.size()==44+expected*4,"WAV de percussão incompatível.");
    std::vector<float> pcm(expected*2);
    for(std::size_t i=0;i<pcm.size();++i) {
        const auto v=read_le(w,44+i*2,2);
        pcm[i]=static_cast<float>(v>=32768 ? static_cast<int>(v)-65536 : static_cast<int>(v))/32768.0f;
    }
    return pcm;
}
inline std::string wav(const std::vector<float>& pcm,double* attenuation=nullptr) {
    double peak=1.0;
    for(auto v:pcm) peak=std::max(peak,std::abs(static_cast<double>(v))/0.95);
    if(attenuation) *attenuation=1.0/peak;
    std::string out;
    out.reserve(44+pcm.size()*2);
    const auto put=[&](std::uint32_t v,int n){for(int i=0;i<n;++i)out.push_back(static_cast<char>((v>>(8*i))&255));};
    out+="RIFF";put(static_cast<std::uint32_t>(36+pcm.size()*2),4);out+="WAVEfmt ";put(16,4);put(1,2);put(2,2);put(rate,4);put(rate*4,4);put(4,2);put(16,2);
    out+="data";put(static_cast<std::uint32_t>(pcm.size()*2),4);
    for(auto v:pcm) put(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::llround(v/peak*32767))),2);
    return out;
}
inline int score_bars(const Json& score,bool bass) {
    return bass ? integer(score.at("bar_count"),1,max_bars) : integer(Json(score.at("bars").size()),1,max_bars);
}
template<class ValidateDrums>
Json validate_arrangement(Json a,ValidateDrums validate_drums) {
    keys(a,{"format","version","title","timing","bar_count","layers"});
    require(a.at("format")=="SIS-SOUND-ARRANGEMENT" && a.at("version")=="0.1.0","Contrato de composição incompatível.");
    title(a.at("title"));
    const auto t=timing(a.at("timing"));
    require(!a["timing"].contains("bar_count"),"Use bar_count na raiz.");
    const int bars=integer(a.at("bar_count"),1,max_bars);
    duration_limit(t,bars);
    auto& list=a.at("layers");
    require(list.is_array() && !list.empty() && list.size()<=max_layers,"Use de uma a oito camadas.");
    double budget=0;
    for(auto& l:list) {
        keys(l,{"kind","start_bar","gain","pan","mute","score"});
        require(l.at("kind")=="bass" || l.at("kind")=="percussion","Camada desconhecida.");
        const bool bass=l.at("kind")=="bass";
        const int start=integer(l.at("start_bar"),1,bars);
        number(l.at("gain"),0,1);number(l.at("pan"),-1,1);
        require(l.at("mute").is_boolean(),"Mute deve ser booleano.");
        auto& s=l.at("score");
        s=bass?validate_bass(s):validate_drums(s);
        require(timing(s.at("timing"))==t,"BPM, compasso e grade devem coincidir; sem reamostragem temporal implícita.");
        const auto length=score_bars(s,bass);
        duration_limit(t,length);
        require(start-1+length<=bars,"Camada ultrapassa a duração da composição.");
        budget+=length*t.steps*t.step_seconds();
    }
    require(budget<=480,"Orçamento total de camadas excede 480 segundos.");
    return a;
}
template<class RenderDrums>
std::string arrangement_wav(const Json& a,RenderDrums render_drums,double* attenuation) {
    const auto t=timing(a.at("timing"));
    std::vector<float> mixed(t.frame(a.at("bar_count").get<int>()*t.steps)*2,0.0f);
    for(const auto& l:a.at("layers")) {
        if(l.at("mute").get<bool>()) continue;
        const bool bass=l.at("kind")=="bass";
        const auto& s=l.at("score");
        const int start=(l.at("start_bar").get<int>()-1)*t.steps;
        const auto length=t.frame(score_bars(s,bass)*t.steps);
        // Existing renderer rounds its duration using the same musical time.
        const auto pcm=bass?bass_pcm(s):decode_legacy(render_drums(s),length);
        const auto offset=2*t.frame(start);
        const auto gain=l.at("gain").get<double>(),pan=l.at("pan").get<double>();
        const double left=gain*std::sqrt(1-std::max(0.0,pan)), right=gain*std::sqrt(1+std::min(0.0,pan));
        for(std::size_t i=0;i+1<pcm.size() && offset+i+1<mixed.size();i+=2) {
            mixed[offset+i]+=static_cast<float>(pcm[i]*left);
            mixed[offset+i+1]+=static_cast<float>(pcm[i+1]*right);
        }
    }
    return wav(mixed,attenuation);
}
} // namespace sister_audio::sound_lab::layers
