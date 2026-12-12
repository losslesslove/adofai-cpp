#include "AudioEngine.h"

#include <external/dr_flac.h>
#define STB_VORBIS_HEADER_ONLY
#include <external/stb_vorbis.c>
#undef STB_VORBIS_HEADER_ONLY

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace orbit {
namespace {

constexpr double Pi = 3.14159265358979323846;

void AddMetadataComment(AudioMetadata& metadata, std::string_view comment) {
    const std::size_t separator = comment.find('=');
    if (separator == std::string_view::npos) return;
    std::string key(comment.substr(0, separator));
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    metadata.tags[key] = std::string(comment.substr(separator + 1));
}

void FlacMetadataCallback(void* userData, drflac_metadata* block) {
    if (block->type != DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) return;
    auto& metadata = *static_cast<AudioMetadata*>(userData);
    drflac_vorbis_comment_iterator iterator{};
    drflac_init_vorbis_comment_iterator(&iterator, block->data.vorbis_comment.commentCount,
        block->data.vorbis_comment.pComments);
    drflac_uint32 length = 0;
    const char* comment = nullptr;
    while ((comment = drflac_next_vorbis_comment(&iterator, &length)) != nullptr) {
        AddMetadataComment(metadata, std::string_view(comment, length));
    }
}

void WriteLe16(std::vector<unsigned char>& output, std::size_t offset, std::uint16_t value) {
    output[offset] = static_cast<unsigned char>(value & 0xff);
    output[offset + 1] = static_cast<unsigned char>((value >> 8) & 0xff);
}

void WriteLe32(std::vector<unsigned char>& output, std::size_t offset, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) output[offset + static_cast<std::size_t>(i)] = static_cast<unsigned char>((value >> (i * 8)) & 0xff);
}

}

std::string AudioMetadata::Get(const std::string& key) const {
    const auto found = tags.find(key);
    return found == tags.end() ? std::string{} : found->second;
}

AudioMetadata AudioEngine::ReadMetadata(const std::filesystem::path& path) {
    AudioMetadata metadata;
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (extension == ".flac") {
        const std::string filename = path.string();
        drflac* decoder = drflac_open_file_with_metadata(filename.c_str(), FlacMetadataCallback, &metadata, nullptr);
        if (decoder != nullptr) drflac_free(decoder, nullptr);
    } else if (extension == ".ogg") {
        int error = 0;
        const std::string filename = path.string();
        stb_vorbis* decoder = stb_vorbis_open_filename(filename.c_str(), &error, nullptr);
        if (decoder != nullptr) {
            const stb_vorbis_comment comments = stb_vorbis_get_comment(decoder);
            for (int i = 0; i < comments.comment_list_length; ++i) {
                AddMetadataComment(metadata, comments.comment_list[i]);
            }
            stb_vorbis_close(decoder);
        }
    }
    return metadata;
}

std::optional<double> AudioEngine::MetadataBpm(const AudioMetadata& metadata) {
    for (const char* key : {"BPM", "TBPM", "TEMPO"}) {
        const std::string value = metadata.Get(key);
        if (value.empty()) continue;
        try {
            const double bpm = std::stod(value);
            if (bpm >= 40.0 && bpm <= 240.0) return bpm;
        } catch (...) {
        }
    }
    return std::nullopt;
}

AudioAnalysis AudioEngine::AnalyzeWaveform(const Wave& wave) {
    AudioAnalysis result;
    if (wave.data == nullptr || wave.frameCount == 0 || wave.sampleRate == 0 || wave.sampleSize != 16) return result;
    result.durationSeconds = static_cast<double>(wave.frameCount) / wave.sampleRate;
    const auto* samples = static_cast<const std::int16_t*>(wave.data);
    const std::size_t channels = std::max(1u, wave.channels);
    const std::size_t framesPerBin = std::max(1u, wave.sampleRate / 100u);
    const std::size_t binCount = (wave.frameCount + framesPerBin - 1) / framesPerBin;
    std::vector<double> energy(binCount, 0.0);
    for (std::size_t bin = 0; bin < binCount; ++bin) {
        const std::size_t begin = bin * framesPerBin;
        const std::size_t end = std::min<std::size_t>(wave.frameCount, begin + framesPerBin);
        double sumSquares = 0.0;
        std::size_t count = 0;
        for (std::size_t frame = begin; frame < end; ++frame) {
            double mono = 0.0;
            for (std::size_t channel = 0; channel < channels; ++channel) {
                mono += samples[frame * channels + channel] / 32768.0;
            }
            mono /= static_cast<double>(channels);
            sumSquares += mono * mono;
            ++count;
        }
        energy[bin] = count == 0 ? 0.0 : std::sqrt(sumSquares / static_cast<double>(count));
    }

    result.waveformEnvelope.resize(binCount, 0.0f);
    const double maxEnergy = energy.empty() ? 0.0 : *std::max_element(energy.begin(), energy.end());
    if (maxEnergy > 0.0) {
        for (std::size_t i = 0; i < binCount; ++i) result.waveformEnvelope[i] = static_cast<float>(energy[i] / maxEnergy);
    }

    std::vector<double> onset(binCount, 0.0);
    for (std::size_t i = 1; i < binCount; ++i) onset[i] = std::max(0.0, energy[i] - energy[i - 1] * 0.82);
    const double peak = onset.empty() ? 0.0 : *std::max_element(onset.begin(), onset.end());
    constexpr std::size_t minPeriod = 25;
    constexpr std::size_t maxPeriod = 200;
    constexpr std::size_t tempoWindow = 600;
    constexpr std::size_t tempoHop = 50;
    std::vector<std::pair<std::size_t, double>> localPeriods;
    for (std::size_t center = 0; center < binCount; center += tempoHop) {
        const std::size_t begin = center > tempoWindow / 2 ? center - tempoWindow / 2 : 0;
        const std::size_t end = std::min(binCount, begin + tempoWindow);
        double bestScore = -1.0;
        double bestPeriod = 50.0;
        for (std::size_t lag = minPeriod; lag <= maxPeriod && lag < end - begin; ++lag) {
            double cross = 0.0;
            double left = 0.0;
            double right = 0.0;
            for (std::size_t i = begin + lag; i < end; ++i) {
                cross += onset[i] * onset[i - lag];
                left += onset[i] * onset[i];
                right += onset[i - lag] * onset[i - lag];
            }
            const double score = cross / std::sqrt(std::max(1e-12, left * right));
            if (score > bestScore) {
                bestScore = score;
                bestPeriod = static_cast<double>(lag);
            }
        }
        localPeriods.emplace_back(center, bestPeriod);
    }

    std::vector<double> expectedPeriod(binCount, 50.0);
    std::size_t tempoIndex = 0;
    for (std::size_t i = 0; i < binCount; ++i) {
        while (tempoIndex + 1 < localPeriods.size() && localPeriods[tempoIndex + 1].first < i) ++tempoIndex;
        if (tempoIndex + 1 >= localPeriods.size()) expectedPeriod[i] = localPeriods.back().second;
        else {
            const auto [leftFrame, leftPeriod] = localPeriods[tempoIndex];
            const auto [rightFrame, rightPeriod] = localPeriods[tempoIndex + 1];
            const double blend = rightFrame == leftFrame ? 0.0
                : static_cast<double>(i - leftFrame) / static_cast<double>(rightFrame - leftFrame);
            expectedPeriod[i] = leftPeriod + (rightPeriod - leftPeriod) * blend;
        }
    }

    struct BeatCandidate { std::size_t frame; double strength; };
    std::vector<BeatCandidate> candidates;
    if (peak > 1e-6) {
        constexpr std::size_t peakRadius = 4;
        for (std::size_t i = peakRadius; i + peakRadius < binCount; ++i) {
            if (onset[i] < peak * 0.008) continue;
            const double localPeak = *std::max_element(onset.begin() + static_cast<std::ptrdiff_t>(i - peakRadius),
                onset.begin() + static_cast<std::ptrdiff_t>(i + peakRadius + 1));
            if (onset[i] < localPeak || onset[i] < onset[i - 1] || onset[i] <= onset[i + 1]) continue;
            const double localStrength = onset[i] / std::max(localPeak, peak * 0.008);
            candidates.push_back({i, 0.35 + 0.65 * std::clamp(localStrength, 0.0, 1.0)});
        }
    }

    std::vector<double> pathScore(candidates.size(), 0.0);
    std::vector<int> previous(candidates.size(), -1);
    double bestPathScore = -1.0;
    int bestEnd = -1;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        pathScore[i] = 0.85 + candidates[i].strength;
        for (std::size_t j = i; j-- > 0;) {
            const std::size_t interval = candidates[i].frame - candidates[j].frame;
            if (interval > maxPeriod) break;
            if (interval < minPeriod) continue;
            const std::size_t midpoint = (candidates[i].frame + candidates[j].frame) / 2;
            const double ratio = static_cast<double>(interval) / expectedPeriod[midpoint];
            const double score = pathScore[j] + 0.85 + candidates[i].strength - 0.82 * std::abs(std::log(ratio));
            if (score > pathScore[i]) {
                pathScore[i] = score;
                previous[i] = static_cast<int>(j);
            }
        }
        if (pathScore[i] > bestPathScore) {
            bestPathScore = pathScore[i];
            bestEnd = static_cast<int>(i);
        }
    }

    if (bestEnd >= 0) {
        std::vector<std::size_t> frames;
        for (int index = bestEnd; index >= 0; index = previous[static_cast<std::size_t>(index)]) {
            frames.push_back(candidates[static_cast<std::size_t>(index)].frame);
        }
        std::reverse(frames.begin(), frames.end());
        if (frames.size() >= 4) {
            for (std::size_t frame : frames) result.beatTimes.push_back(static_cast<double>(frame) * 0.01);
        }
    }
    if (result.beatTimes.size() < 4) {
        result.beatTimes.clear();
        const double fallbackPeriod = localPeriods.empty() ? 50.0 : localPeriods.front().second;
        result.bpm = 6000.0 / fallbackPeriod;
        const std::size_t firstFrame = candidates.empty() ? 0 : candidates.front().frame;
        for (double time = static_cast<double>(firstFrame) * 0.01;
             time < result.durationSeconds; time += fallbackPeriod * 0.01) result.beatTimes.push_back(time);
    } else {
        std::vector<double> intervals;
        intervals.reserve(result.beatTimes.size() - 1);
        for (std::size_t i = 1; i < result.beatTimes.size(); ++i) {
            const double interval = result.beatTimes[i] - result.beatTimes[i - 1];
            if (interval > 0.0) intervals.push_back(60.0 / interval);
        }
        if (!intervals.empty()) {
            const auto middle = intervals.begin() + static_cast<std::ptrdiff_t>(intervals.size() / 2);
            std::nth_element(intervals.begin(), middle, intervals.end());
            result.bpm = *middle;
        }
    }
    if (!result.beatTimes.empty()) result.firstBeatMs = result.beatTimes.front() * 1000.0;
    return result;
}

Sound AudioEngine::MakeTone(float frequency, float duration, float volume) {
    constexpr unsigned int sampleRate = 44100;
    const unsigned int frameCount = static_cast<unsigned int>(sampleRate * duration);
    auto* samples = static_cast<std::int16_t*>(MemAlloc(frameCount * sizeof(std::int16_t)));
    for (unsigned int i = 0; i < frameCount; ++i) {
        const float time = static_cast<float>(i) / static_cast<float>(sampleRate);
        const float fade = std::min(1.0f, static_cast<float>(frameCount - i) / 500.0f);
        const float wave = std::sin(2.0f * static_cast<float>(Pi) * frequency * time);
        samples[i] = static_cast<std::int16_t>(wave * volume * fade * 32767.0f);
    }
    Wave wave{frameCount, sampleRate, 16, 1, samples};
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return sound;
}

Sound AudioEngine::MakeClap() {
    constexpr unsigned int sampleRate = 44100;
    constexpr unsigned int frameCount = sampleRate / 4;
    auto* samples = static_cast<std::int16_t*>(MemAlloc(frameCount * sizeof(std::int16_t)));
    std::uint32_t noiseState = 0x7f4a7c15u;
    float previousNoise = 0.0f;
    for (unsigned int i = 0; i < frameCount; ++i) {
        const float time = static_cast<float>(i) / static_cast<float>(sampleRate);
        noiseState ^= noiseState << 13;
        noiseState ^= noiseState >> 17;
        noiseState ^= noiseState << 5;
        const float noise = static_cast<float>(static_cast<std::int32_t>(noiseState)) / 2147483648.0f;
        const float transient = std::exp(-time * 38.0f) *
            (std::exp(-std::abs(time - 0.004f) * 520.0f) +
             0.72f * std::exp(-std::abs(time - 0.019f) * 390.0f) +
             0.48f * std::exp(-std::abs(time - 0.037f) * 320.0f));
        const float body = std::sin(2.0f * static_cast<float>(Pi) * (190.0f - 85.0f * time) * time)
            * std::exp(-time * 17.0f);
        const float clap = (noise - previousNoise * 0.72f) * transient * 0.64f + body * 0.22f;
        previousNoise = noise;
        samples[i] = static_cast<std::int16_t>(std::clamp(clap, -0.98f, 0.98f) * 32767.0f);
    }
    Wave wave{frameCount, sampleRate, 16, 1, samples};
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return sound;
}

std::vector<unsigned char> AudioEngine::MakePracticeWav(int variation) {
    constexpr unsigned int sampleRate = 44100;
    constexpr unsigned int beats = 8 * 4;
    constexpr unsigned int frameCount = sampleRate * beats * 60 / 120;
    std::vector<std::int16_t> pcm(frameCount);
    std::uint32_t noiseState = 0x9e3779b9u;
    float previousNoise = 0.0f;
    const std::array<std::array<double, 8>, 4> bassLines{{
        {{55.0, 55.0, 82.41, 73.42, 55.0, 65.41, 73.42, 82.41}},
        {{65.41, 73.42, 82.41, 98.0, 73.42, 82.41, 98.0, 110.0}},
        {{49.0, 49.0, 73.42, 82.41, 49.0, 65.41, 73.42, 98.0}},
        {{55.0, 65.41, 73.42, 82.41, 65.41, 73.42, 98.0, 82.41}}
    }};
    const auto& bassNotes = bassLines[static_cast<std::size_t>(std::clamp(variation, 0, 3))];
    for (unsigned int frame = 0; frame < frameCount; ++frame) {
        const double seconds = static_cast<double>(frame) / sampleRate;
        const unsigned int beat = static_cast<unsigned int>(seconds * 2.0);
        const double beatFraction = seconds * 2.0 - beat;
        const double sinceBeat = beatFraction * 0.5;
        const double eighthFraction = seconds * 4.0 - std::floor(seconds * 4.0);
        noiseState ^= noiseState << 13;
        noiseState ^= noiseState >> 17;
        noiseState ^= noiseState << 5;
        const float noise = static_cast<float>(static_cast<std::int32_t>(noiseState)) / 2147483648.0f;
        double mix = 0.0;
        if (beat % 4 == 0 || beat % 4 == 2) {
            mix += std::sin(2.0 * Pi * (91.0 - 70.0 * sinceBeat) * sinceBeat)
                * std::exp(-sinceBeat * 23.0) * 0.42;
        }
        if (beat % 4 == 1 || beat % 4 == 3) {
            mix += (noise - previousNoise * 0.8f) * std::exp(-sinceBeat * 28.0) * 0.20;
            mix += std::sin(2.0 * Pi * 185.0 * sinceBeat) * std::exp(-sinceBeat * 22.0) * 0.10;
        }
        if (eighthFraction < 0.055) mix += (noise - previousNoise) * 0.075 * std::exp(-eighthFraction * 115.0);
        const double bassEnvelope = std::exp(-beatFraction * 3.2);
        mix += std::sin(2.0 * Pi * bassNotes[beat % bassNotes.size()] * seconds) * bassEnvelope * 0.20;
        previousNoise = noise;
        pcm[frame] = static_cast<std::int16_t>(std::clamp(mix, -0.92, 0.92) * 32767.0);
    }

    Wave practiceWave{frameCount, sampleRate, 16, 1, pcm.data()};
    const std::uint32_t dataSize = practiceWave.frameCount * practiceWave.channels * sizeof(std::int16_t);
    std::vector<unsigned char> wav(44 + dataSize, 0);
    std::memcpy(wav.data(), "RIFF", 4);
    WriteLe32(wav, 4, 36 + dataSize);
    std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
    WriteLe32(wav, 16, 16);
    WriteLe16(wav, 20, 1);
    WriteLe16(wav, 22, static_cast<std::uint16_t>(practiceWave.channels));
    WriteLe32(wav, 24, practiceWave.sampleRate);
    WriteLe32(wav, 28, practiceWave.sampleRate * practiceWave.channels * 2);
    WriteLe16(wav, 32, static_cast<std::uint16_t>(practiceWave.channels * 2));
    WriteLe16(wav, 34, 16);
    std::memcpy(wav.data() + 36, "data", 4);
    WriteLe32(wav, 40, dataSize);
    std::memcpy(wav.data() + 44, practiceWave.data, dataSize);
    return wav;
}

}