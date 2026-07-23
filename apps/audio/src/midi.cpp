#include "sister_audio/midi.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string>

namespace sister_audio {
namespace {

using Bytes = std::vector<std::uint8_t>;

void append_u16(Bytes& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFFU));
}

void append_u32(Bytes& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFFU));
}

void append_text(Bytes& bytes, const std::string& text) {
    bytes.insert(bytes.end(), text.begin(), text.end());
}

void append_variable(Bytes& bytes, std::uint32_t value) {
    std::uint32_t buffer = value & 0x7FU;
    while ((value >>= 7U) != 0U) {
        buffer <<= 8U;
        buffer |= (value & 0x7FU) | 0x80U;
    }
    while (true) {
        bytes.push_back(static_cast<std::uint8_t>(buffer & 0xFFU));
        if ((buffer & 0x80U) == 0U) {
            break;
        }
        buffer >>= 8U;
    }
}

void append_track(Bytes& output, const Bytes& track) {
    append_text(output, "MTrk");
    append_u32(output, static_cast<std::uint32_t>(track.size()));
    output.insert(output.end(), track.begin(), track.end());
}

Bytes tempo_track(const Song& song) {
    Bytes track;
    const auto microseconds = static_cast<std::uint32_t>(60000000 / song.bpm);
    append_variable(track, 0);
    track.insert(track.end(), {0xFF, 0x51, 0x03});
    track.push_back(static_cast<std::uint8_t>((microseconds >> 16U) & 0xFFU));
    track.push_back(static_cast<std::uint8_t>((microseconds >> 8U) & 0xFFU));
    track.push_back(static_cast<std::uint8_t>(microseconds & 0xFFU));
    append_variable(track, 0);
    track.insert(track.end(), {0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});
    append_variable(track, 0);
    track.insert(track.end(), {0xFF, 0x2F, 0x00});
    return track;
}

struct MidiEvent {
    std::int64_t tick{};
    bool note_on{};
    int pitch{};
    int velocity{};
};

Bytes note_track(const Track& source) {
    Bytes track;
    append_variable(track, 0);
    track.insert(track.end(), {0xFF, 0x03, static_cast<std::uint8_t>(source.name.size())});
    append_text(track, source.name);
    if (source.midi_bank >= 0) {
        append_variable(track, 0);
        track.push_back(static_cast<std::uint8_t>(0xB0 | source.midi_channel));
        track.push_back(0);
        track.push_back(static_cast<std::uint8_t>((source.midi_bank >> 7) & 0x7f));
        append_variable(track, 0);
        track.push_back(static_cast<std::uint8_t>(0xB0 | source.midi_channel));
        track.push_back(32);
        track.push_back(static_cast<std::uint8_t>(source.midi_bank & 0x7f));
    }
    if (source.role != TrackRole::Drums || source.midi_program_change) {
        append_variable(track, 0);
        track.push_back(static_cast<std::uint8_t>(0xC0 | source.midi_channel));
        track.push_back(static_cast<std::uint8_t>(source.midi_program));
    }

    std::vector<MidiEvent> events;
    events.reserve(source.notes.size() * 2);
    for (const auto& note : source.notes) {
        events.push_back({note.start_tick, true, note.pitch, note.velocity});
        events.push_back({note.start_tick + note.duration_ticks, false, note.pitch, 0});
    }
    std::sort(events.begin(), events.end(), [](const MidiEvent& left, const MidiEvent& right) {
        if (left.tick != right.tick) {
            return left.tick < right.tick;
        }
        return left.note_on < right.note_on;
    });

    std::int64_t previous_tick = 0;
    for (const auto& event : events) {
        append_variable(track, static_cast<std::uint32_t>(event.tick - previous_tick));
        previous_tick = event.tick;
        track.push_back(static_cast<std::uint8_t>((event.note_on ? 0x90 : 0x80) | source.midi_channel));
        track.push_back(static_cast<std::uint8_t>(event.pitch));
        track.push_back(static_cast<std::uint8_t>(event.velocity));
    }
    append_variable(track, 0);
    track.insert(track.end(), {0xFF, 0x2F, 0x00});
    return track;
}

} // namespace

std::vector<std::uint8_t> export_midi(const Song& song) {
    Bytes output;
    append_text(output, "MThd");
    append_u32(output, 6);
    append_u16(output, 1);
    append_u16(output, static_cast<std::uint16_t>(song.tracks.size() + 1));
    append_u16(output, static_cast<std::uint16_t>(song.ticks_per_quarter));
    append_track(output, tempo_track(song));
    for (const auto& track : song.tracks) {
        append_track(output, note_track(track));
    }
    return output;
}

void write_midi(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("Nao foi possivel criar o arquivo MIDI.");
    }
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw std::runtime_error("Falha ao escrever o arquivo MIDI.");
    }
}

} // namespace sister_audio
