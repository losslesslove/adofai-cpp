#pragma once

#include <raylib.h>

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace orbit {

struct AudioMetadata {
    std::unordered_map<std::string, std::string> tags;
    std::string Get(const std::string& key) const;
};

struct AudioAnalysis {
    double bpm = 120.0;
    double firstBeatMs = 0.0;
    double durationSeconds = 0.0;
    std::vector<double> beatTimes;
    std::vector<float> waveformEnvelope;
};

class AudioEngine {
public:
    static AudioMetadata ReadMetadata(const std::filesystem::path& path);
    static std::optional<double> MetadataBpm(const AudioMetadata& metadata);
    static AudioAnalysis AnalyzeWaveform(const Wave& wave);
    static Sound MakeTone(float frequency, float duration, float volume);
    static Sound MakeClap();
    static std::vector<unsigned char> MakePracticeWav(int variation);
};

}