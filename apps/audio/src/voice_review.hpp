#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <algorithm>
#include <set>
#include <stdexcept>

namespace sister_audio {
inline nlohmann::json validate_review(const nlohmann::json& input, const nlohmann::json& source) {
    using nlohmann::json;
    const auto& originals=source.at("speaker_analysis").at("segments");
    const auto& reviews=input.at("segments");
    if(!reviews.is_array() || reviews.size()!=originals.size() || reviews.size()>12000) throw std::runtime_error("Invalid review segments");
    json output={{"segments",json::array()},{"references",json::array()},{"group_reviews",json::object()}};
    auto name=[](const json& value) {return value.is_string() && !value.get<std::string>().empty() && value.get<std::string>().size()<=640 && value.get<std::string>().find_first_of("\r\n")==std::string::npos;};
    for(std::size_t i=0;i<reviews.size();++i) {
        const auto& r=reviews[i];const auto state=r.at("status").get<std::string>();
        if(state!="pending"&&state!="corrected"&&state!="confirmed"&&state!="unidentified")throw std::runtime_error("Invalid review status");
        if(state!="pending"&&!name(r.at("label")))throw std::runtime_error("Invalid author");
        json clean={{"status",state},{"label",r.value("label",json(nullptr))},{"profile_id",r.value("profile_id",json(nullptr))}};
        if(!clean["profile_id"].is_null()&&(!clean["profile_id"].is_string()||clean["profile_id"].get<std::string>().size()!=36))throw std::runtime_error("Invalid profile");
        for(const auto* key:{"reviewed_at","group_id"})if(r.contains(key)&&r[key].is_string()&&r[key].get<std::string>().size()<=80)clean[key]=r[key];
        if(r.contains("parts")) {
            if(state!="corrected"||!r["parts"].is_array()||r["parts"].size()<2||r["parts"].size()>12)throw std::runtime_error("Invalid author parts");
            std::string joined;clean["parts"]=json::array();
            for(const auto& p:r["parts"]) {if(!name(p.at("label"))||!p.at("text").is_string()||p["text"].get<std::string>().empty())throw std::runtime_error("Invalid author part");joined+=p["text"].get<std::string>();clean["parts"].push_back({{"label",p["label"]},{"text",p["text"]}});}
            if(joined!=originals[i].at("text").get<std::string>())throw std::runtime_error("Changed original text");
        }
        output["segments"].push_back(clean);
    }
    const auto refs=input.value("references",json::array());
    if(!refs.is_array()||refs.size()>60)throw std::runtime_error("Too many reference samples");
    std::set<std::string> people;
    const double duration=source.value("audio_seconds",10800.0);
    for(const auto& r:refs) {
        const double start=r.at("start_seconds"),end=r.at("end_seconds");
        if(!name(r.at("label"))||!std::isfinite(start)||!std::isfinite(end)||start<0||end>duration||end-start<2||end-start>30||r.value("confirmed",false)!=true)throw std::runtime_error("Invalid confirmed reference");
        people.insert(r["label"].get<std::string>());if(people.size()>12)throw std::runtime_error("Too many people");
        for(const auto& existing:output["references"])if(std::min(end,existing["end_seconds"].get<double>())>std::max(start,existing["start_seconds"].get<double>()))throw std::runtime_error("Overlapping references");
        output["references"].push_back({{"label",r["label"]},{"start_seconds",start},{"end_seconds",end},{"confirmed",true}});
    }
    const auto groups=input.value("group_reviews",json::object());
    if(!groups.is_object()||groups.size()>12)throw std::runtime_error("Invalid group reviews");
    const auto clusters=source.at("speaker_analysis").value("diarization",json::object()).value("clusters",json::array());
    for(auto it=groups.begin();it!=groups.end();++it) {
        bool found=false;for(const auto& c:clusters)if(c.at("cluster_id")==it.key())found=true;
        if(!found||!name(it.value().at("label")))throw std::runtime_error("Invalid group review");
        output["group_reviews"][it.key()]={{"label",it.value()["label"]}};
    }
    return output;
}
inline void apply_review(nlohmann::json& result,const nlohmann::json& review) {
    auto& analysis=result.at("speaker_analysis");auto& segments=analysis.at("segments");
    if(segments.size()!=review.at("segments").size())throw std::runtime_error("Incompatible review");
    for(std::size_t i=0;i<segments.size();++i)segments[i]["human_review"]=review["segments"][i];
    if(analysis.contains("reference_identification"))analysis["reference_identification"]["stale"]=analysis.value("confirmed_references",nlohmann::json::array())!=review.at("references");
    analysis["group_reviews"]=review.at("group_reviews");analysis["confirmed_references"]=review.at("references");
    result["review_version"]=review.at("version");
}
}
