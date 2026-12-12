#include <raylib.h>
#include "AdofaiParser.h"
#include "PatternGenerator.h"
#include "AudioEngine.h"
#include "Renderer.h"
#include "Editor.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#define Rectangle Win32GdiRectangle
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#define DrawText Win32GdiDrawText
#define DrawTextEx Win32GdiDrawTextEx
#include <windows.h>
#include <commdlg.h>
#undef Rectangle
#undef CloseWindow
#undef ShowCursor
#undef DrawText
#undef DrawTextEx
#undef LoadImage
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

using orbit::BuildLevelJson;
using orbit::ChartDensity;
using orbit::GenerateBeatGrid;
using orbit::AudioEngine;
using orbit::AudioMetadata;
using orbit::AudioAnalysis;
using orbit::Editor;
using orbit::Renderer;
using orbit::Level;
using orbit::LoadLevelFile;
using orbit::MakeDefaultLevel;
using orbit::RebuildPositions;
using orbit::Tile;

constexpr double Pi = 3.14159265358979323846;
constexpr float TileSpacing = 112.0f;
constexpr int WindowWidth = 1280;
constexpr int WindowHeight = 800;

const Color Ink{13, 20, 27, 255};
const Color Panel{20, 30, 37, 245};
const Color Line{65, 87, 94, 255};
const Color Mint{124, 255, 201, 255};
const Color Fire{255, 59, 48, 255};
const Color Ice{0, 168, 255, 255};
const Color Gold{255, 202, 103, 255};
const Color RoadFill{30, 36, 51, 255};
const Color RoadEdge{79, 209, 197, 255};

struct InputPulse {
    std::int64_t timestampUs;
    int keyCode = KEY_SPACE;
    int mouseButton = -1;
};

struct ErrorMark {
    float errorMs;
    Color color;
};

struct Particle {
    Vector2 position;
    Vector2 velocity;
    float life;
    Color color;
};

enum class RunState { Ready, Countdown, Playing, Failed };
double Normalize360(double angle) {
    angle = std::fmod(angle, 360.0);
    return angle < 0.0 ? angle + 360.0 : angle;
}

double TravelAngle(double incomingAngle, double outgoingAngle, bool clockwise) {
    const double startAngle = Normalize360(incomingAngle + 180.0);
    double travel = clockwise ? Normalize360(startAngle - outgoingAngle)
                              : Normalize360(outgoingAngle - startAngle);
    return travel == 0.0 ? 360.0 : travel;
}

bool IsAudioFile(const fs::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return extension == ".mp3" || extension == ".wav" || extension == ".ogg" || extension == ".flac";
}

Vector2 Add(Vector2 a, Vector2 b) { return Vector2{a.x + b.x, a.y + b.y}; }
Vector2 Sub(Vector2 a, Vector2 b) { return Vector2{a.x - b.x, a.y - b.y}; }
Vector2 Scale(Vector2 value, float scalar) { return Vector2{value.x * scalar, value.y * scalar}; }

class GameEngine {
public:
    static constexpr int CountdownBeats = 4;

    Level level = MakeDefaultLevel();
    Music music{};
    bool musicLoaded = false;
    bool practiceMusic = false;
    std::vector<unsigned char> practiceWavBytes;
    Font uiFont{};
    bool uiFontLoaded = false;
    std::array<Sound, 8> hitVoices{};
    std::size_t nextHitVoice = 0;
    Sound tickSound{};
    RunState state = RunState::Countdown;
    int currentTile = 0;
    int checkpointTile = 0;
    int earlyMashCount = 0;
    int hitCount = 0;
    int pureCount = 0;
    int selectedAngle = 90;
    bool clockwise = true;
    bool editor = false;
    bool autoplay = false;
    bool pendingTwirl = false;
    bool pendingSpeed = false;
    bool showHelp = true;
    double bpm = 120.0;
    double incomingAngle = 0.0;
    double segmentStart = 0.0;
    double segmentDuration = 0.5;
    double countdownStart = 0.0;
    double musicStartSteady = 0.0;
    double gameClock = 0.0;
    double countdownDuration = 2.0;
    double hitErrorMs = 0.0;
    std::string status = "Drop a chart or audio file to begin";
    std::string loadedName = "Orbit Beat / Practice Loop";
    std::vector<InputPulse> inputs;
    std::vector<ErrorMark> errorMarks;
    std::vector<Particle> particles;
    std::vector<std::int64_t> bpmTapTimes;
    std::vector<double> detectedBeatTimes;
    std::vector<double> chartBeatTimes;
    std::vector<double> baseBeatBpms;
    std::vector<float> waveformEnvelope;
    std::optional<double> metadataTempoBpm;
    double songDurationSeconds = 0.0;
    double baseTempoBpm = 120.0;
    double baseOffsetMs = 0.0;
    double manualOffsetAdjustment = 0.0;
    double tempoMultiplier = 1.0;
    ChartDensity chartDensity = ChartDensity::Beats;
    bool autoGeneratedChart = false;
    bool showcaseLoaded = true;
    int showcaseIndex = 0;
    bool holdActive = false;
    int holdKeyCode = KEY_SPACE;
    int holdMouseButton = -1;
    double holdReleaseTime = 0.0;
    bool draggingBeatMarker = false;
    int draggedBeatIndex = -1;
    std::array<Vector2, 24> fireTrail{};
    std::array<Vector2, 24> iceTrail{};
    int trailHead = 0;
    int trailCount = 0;
    int countdownTick = 0;
    Vector2 cameraTarget{0.0f, 0.0f};
    Vector2 cameraVelocity{0.0f, 0.0f};
    float cameraZoom = 1.0f;
    float shake = 0.0f;
    float flash = 0.0f;
    double lastClockSample = 0.0;
    double activeMultiplier = 1.0;

    void Initialize() {
        InitWindow(WindowWidth, WindowHeight, "ORBIT BEAT | Rhythm Game");
        SetWindowMinSize(800, 540);
        SetTargetFPS(144);
        uiFont = LoadFontEx("C:/Windows/Fonts/segoeui.ttf", 48, nullptr, 0);
        if (!IsFontValid(uiFont)) uiFont = LoadFontEx("C:/Windows/Fonts/arial.ttf", 48, nullptr, 0);
        uiFontLoaded = IsFontValid(uiFont);
        if (uiFontLoaded) SetTextureFilter(uiFont.texture, TEXTURE_FILTER_BILINEAR);
        InitAudioDevice();
        for (Sound& voice : hitVoices) voice = AudioEngine::MakeClap();
        tickSound = AudioEngine::MakeTone(1320.0f, 0.055f, 0.52f);
        LoadShowcase(0);
        SetExitKey(KEY_NULL);
    }

    void Shutdown() {
        if (musicLoaded) UnloadMusicStream(music);
        for (Sound voice : hitVoices) if (voice.frameCount > 0) UnloadSound(voice);
        if (tickSound.frameCount > 0) UnloadSound(tickSound);
        if (uiFontLoaded) UnloadFont(uiFont);
        CloseAudioDevice();
        CloseWindow();
    }

    void LoadPracticeMusic(int variation = 0) {
        practiceWavBytes = AudioEngine::MakePracticeWav(variation);
        music = LoadMusicStreamFromMemory(".wav", practiceWavBytes.data(),
            static_cast<int>(practiceWavBytes.size()));
        musicLoaded = IsMusicValid(music);
        practiceMusic = musicLoaded;
        if (musicLoaded) music.looping = true;
    }

    void UnloadCurrentMusic() {
        if (musicLoaded) UnloadMusicStream(music);
        musicLoaded = false;
        practiceMusic = false;
        practiceWavBytes.clear();
    }

    void PlayHitSound() {
        Sound& voice = hitVoices[nextHitVoice];
        nextHitVoice = (nextHitVoice + 1) % hitVoices.size();
        PlaySound(voice);
    }

    void LoadShowcase(int index) {
        showcaseIndex = ((index % 4) + 4) % 4;
        UnloadCurrentMusic();
        level = Level{};
        level.bpm = 120.0;
        level.countdownTicks = CountdownBeats;
        level.directory = fs::current_path();
        checkpointTile = 0;
        static const std::array<std::array<double, 16>, 4> patterns{{
            {{0, 90, 0, 90, 0, 180, 0, 90, 0, 90, 0, 180, 0, 90, 0, 0}},
            {{45, 315, 45, 315, 45, 315, 45, 315, 45, 315, 45, 315, 45, 315, 45, 315}},
            {{0, 180, 999, 90, 0, 180, 45, 315, 999, 90, 0, 180, 90, 0, 999, 45}},
            {{0, 45, 90, 0, 135, 180, 90, 0, 45, 90, 180, 135, 0, 90, 45, 180}}
        }};
        const std::array<const char*, 4> names{
            "Showcase 1 / Corner Steps", "Showcase 2 / Diagonal Drift",
            "Showcase 3 / Loop Garden", "Showcase 4 / Tempo Workshop"};
        for (std::size_t i = 0; i < patterns[static_cast<std::size_t>(showcaseIndex)].size(); ++i) {
            Tile tile;
            tile.angle = patterns[static_cast<std::size_t>(showcaseIndex)][i];
            if (showcaseIndex == 1 && (i == 4 || i == 12)) tile.twirl = true;
            if (showcaseIndex == 2 && i == 8) tile.twirl = true;
            if (showcaseIndex == 2 && (i == 2 || i == 8 || i == 14)) tile.angle = 999.0;
            if (showcaseIndex == 3 && i == 4) tile.multiplier = 1.25;
            if (showcaseIndex == 3 && i == 8) tile.bpm = 96.0;
            if (showcaseIndex == 3 && (i == 3 || i == 11)) tile.holdBeats = 1.0;
            if (i == 7) tile.checkpoint = true;
            level.tiles.push_back(tile);
        }
        RebuildPositions(level);
        showcaseLoaded = true;
        autoGeneratedChart = false;
        detectedBeatTimes.clear();
        chartBeatTimes.clear();
        baseBeatBpms.clear();
        waveformEnvelope.clear();
        baseTempoBpm = level.bpm;
        baseOffsetMs = 0.0;
        manualOffsetAdjustment = 0.0;
        tempoMultiplier = 1.0;
        loadedName = names[static_cast<std::size_t>(showcaseIndex)];
        LoadPracticeMusic(showcaseIndex);
        ResetRun();
    }

    void ResetRun() {
        if (musicLoaded && IsMusicStreamPlaying(music)) StopMusicStream(music);
        holdActive = false;
        currentTile = std::clamp(checkpointTile, 0, static_cast<int>(level.tiles.size()) - 1);
        bpm = level.bpm;
        incomingAngle = currentTile > 0 ? level.tiles[static_cast<std::size_t>(currentTile - 1)].angle
                                        : (level.tiles.empty() ? 0.0 : level.tiles[0].angle);
        clockwise = true;
        activeMultiplier = 1.0;
        checkpointTile = 0;
        for (int i = 0; i <= currentTile; ++i) ApplyTileActions(i);
        const double resumeSongTime = autoGeneratedChart && static_cast<std::size_t>(currentTile) < chartBeatTimes.size()
            ? chartBeatTimes[static_cast<std::size_t>(currentTile)] : 0.0;
        segmentStart = std::max(0.0, resumeSongTime - level.offsetMs / 1000.0);
        segmentDuration = DurationForCurrentTile();
        countdownDuration = static_cast<double>(CountdownBeats) * 60.0 / level.bpm;
        countdownStart = 0.0;
        gameClock = 0.0;
        state = RunState::Ready;
        countdownTick = 0;
        earlyMashCount = 0;
        hitCount = 0;
        pureCount = 0;
        errorMarks.clear();
        trailHead = 0;
        trailCount = 0;
        status = "Press any key or click to start";
        inputs.clear();
        if (musicLoaded) {
            SetMusicPitch(music, static_cast<float>(level.pitch));
            SeekMusicStream(music, static_cast<float>(resumeSongTime));
        }
    }

    void BeginCountdown() {
        if (state != RunState::Ready) return;
        state = RunState::Countdown;
        countdownStart = GetTime();
        countdownDuration = static_cast<double>(CountdownBeats) * 60.0 / level.bpm;
        countdownTick = 1;
        PlaySound(tickSound);
        status = "3 ... 2 ... 1 ... GO!";
    }

    double DurationForCurrentTile() const {
        if (currentTile < 0 || currentTile >= static_cast<int>(level.tiles.size())) return 0.5;
        const Tile& tile = level.tiles[static_cast<std::size_t>(currentTile)];
        if (tile.angle == 999.0) return 60.0 / bpm;
        return (TravelAngle(incomingAngle, tile.angle, clockwise) / 180.0) * 60.0 / bpm;
    }

    void ApplyTileActions(int index) {
        if (index < 0 || index >= static_cast<int>(level.tiles.size())) return;
        const Tile& tile = level.tiles[static_cast<std::size_t>(index)];
        if (tile.twirl) clockwise = !clockwise;
        if (tile.bpm) {
            bpm = std::max(1.0, *tile.bpm);
            activeMultiplier = 1.0;
        }
        if (tile.multiplier) activeMultiplier = std::clamp(*tile.multiplier, 0.1, 10.0);
        if (tile.checkpoint) checkpointTile = index;
        if (tile.bpm || tile.multiplier) bpm = std::max(1.0, (tile.bpm ? *tile.bpm : level.bpm) * activeMultiplier);
    }

    void StartMusic() {
        state = RunState::Playing;
        musicStartSteady = GetTime();
        segmentDuration = DurationForCurrentTile();
        if (musicLoaded) PlayMusicStream(music);
        status = "GO!";
        flash = 1.0f;
    }

    double ReadGameClock() {
        if (state == RunState::Countdown) return 0.0;
        if (musicLoaded) {
            UpdateMusicStream(music);
            const double adjusted = static_cast<double>(GetMusicTimePlayed(music)) - level.offsetMs / 1000.0;
            return std::max(0.0, adjusted);
        }
        return std::max(0.0, GetTime() - musicStartSteady);
    }

    void LoadAudio(const fs::path& path) {
        UnloadCurrentMusic();
        const AudioMetadata metadata = AudioEngine::ReadMetadata(path);
        Wave decoded = LoadWave(path.string().c_str());
        const AudioAnalysis analysis = AudioEngine::AnalyzeWaveform(decoded);
        if (decoded.data != nullptr) UnloadWave(decoded);

        level = MakeDefaultLevel();
        level.tiles.clear();
        level.directory = path.parent_path();
        level.songFilename = path.string();
        checkpointTile = 0;
        baseTempoBpm = AudioEngine::MetadataBpm(metadata).value_or(analysis.bpm);
        level.bpm = baseTempoBpm;
        detectedBeatTimes = analysis.beatTimes;
        waveformEnvelope = analysis.waveformEnvelope;
        songDurationSeconds = analysis.durationSeconds;
        tempoMultiplier = 1.0;
        chartDensity = ChartDensity::Beats;
        manualOffsetAdjustment = 0.0;
        metadataTempoBpm = AudioEngine::MetadataBpm(metadata);
        baseTempoBpm = metadataTempoBpm.value_or(analysis.bpm);
        autoGeneratedChart = true;
        showcaseLoaded = false;
        level.countdownTicks = CountdownBeats;
        GenerateAutoChart();

        music = LoadMusicStream(path.string().c_str());
        if (!IsMusicValid(music)) {
            status = "Audio could not be decoded: " + path.filename().string();
            return;
        }
        musicLoaded = true;
        SetMusicPitch(music, static_cast<float>(level.pitch));
        const std::string title = metadata.Get("TITLE");
        const std::string artist = metadata.Get("ARTIST");
        loadedName = title.empty() ? path.stem().string() : title;
        if (!artist.empty()) loadedName += " - " + artist;
        status = TextFormat("Detected %.1f BPM / offset %.0f ms", level.bpm, level.offsetMs);
        ResetRun();
    }

    void GenerateAutoChart() {
        const int preservedTile = currentTile;
        orbit::BeatGrid grid = GenerateBeatGrid(detectedBeatTimes, songDurationSeconds, baseTempoBpm, chartDensity);
        chartBeatTimes = std::move(grid.times);
        baseBeatBpms = std::move(grid.bpms);
        baseTempoBpm = metadataTempoBpm.value_or(grid.medianBpm);
        level.bpm = baseTempoBpm * tempoMultiplier;
        baseOffsetMs = chartBeatTimes.front() * 1000.0 - 60000.0 / baseBeatBpms.front() / tempoMultiplier;
        level.offsetMs = baseOffsetMs + manualOffsetAdjustment;

        constexpr std::array<double, 8> chartAngles{0.0, 90.0, 45.0, 0.0, 45.0, 90.0, 0.0, 135.0};
        level.tiles.clear();
        level.tiles.reserve(chartBeatTimes.size());
        for (std::size_t i = 0; i < chartBeatTimes.size(); ++i) {
            Tile tile;
            tile.angle = chartAngles[i % chartAngles.size()];
            tile.twirl = i > 0 && i % 32 == 0;
            tile.bpm = baseBeatBpms[i] * tempoMultiplier;
            level.tiles.push_back(tile);
        }
        RebuildPositions(level);
        currentTile = std::clamp(preservedTile, 0, static_cast<int>(level.tiles.size()) - 1);
        if (state == RunState::Playing) {
            incomingAngle = currentTile > 0 ? level.tiles[static_cast<std::size_t>(currentTile - 1)].angle
                                            : level.tiles[0].angle;
            segmentStart = gameClock;
            ApplyTileActions(currentTile);
            segmentDuration = DurationForCurrentTile();
        }
    }

    void SetTempoMultiplier(double multiplier) {
        tempoMultiplier = std::clamp(multiplier, 0.25, 4.0);
        if (autoGeneratedChart && !baseBeatBpms.empty()) {
            for (std::size_t i = 0; i < level.tiles.size() && i < baseBeatBpms.size(); ++i) {
                level.tiles[i].bpm = baseBeatBpms[i] * tempoMultiplier;
            }
            level.bpm = baseTempoBpm * tempoMultiplier;
            baseOffsetMs = chartBeatTimes.front() * 1000.0 - 60000.0 / baseBeatBpms.front() / tempoMultiplier;
            level.offsetMs = baseOffsetMs + manualOffsetAdjustment;
            const std::size_t active = static_cast<std::size_t>(std::clamp(currentTile, 0,
                static_cast<int>(baseBeatBpms.size()) - 1));
            bpm = baseBeatBpms[active] * tempoMultiplier;
            if (state == RunState::Playing) segmentDuration = DurationForCurrentTile();
        } else {
            level.bpm = baseTempoBpm * tempoMultiplier;
            bpm = level.bpm;
        }
        status = TextFormat("Tempo scale: %.1fx", tempoMultiplier);
    }

    void CycleChartDensity() {
        chartDensity = static_cast<ChartDensity>((static_cast<int>(chartDensity) + 1) % 3);
        if (autoGeneratedChart) GenerateAutoChart();
        const char* labels[] = {"1x Beats", "2x Eighth-Notes", "Mixed Rhythms"};
        status = TextFormat("Chart density: %s", labels[static_cast<int>(chartDensity)]);
    }

    void LoadChart(const fs::path& path) {
        Level loaded;
        std::string error;
        if (!LoadLevelFile(path, loaded, error)) {
            status = "Chart error: " + error;
            return;
        }
        UnloadCurrentMusic();
        level = std::move(loaded);
        checkpointTile = 0;
        autoGeneratedChart = false;
        showcaseLoaded = false;
        loadedName = path.filename().string();
        if (!level.songFilename.empty()) {
            fs::path songPath(level.songFilename);
            if (songPath.is_relative()) songPath = level.directory / songPath;
            if (fs::exists(songPath)) {
                music = LoadMusicStream(songPath.string().c_str());
                musicLoaded = IsMusicValid(music);
                if (musicLoaded) SetMusicPitch(music, static_cast<float>(level.pitch));
            }
        }
        status = "Loaded " + loadedName;
        ResetRun();
    }

    void LoadDropped(const fs::path& path) {
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            for (const auto& entry : fs::recursive_directory_iterator(path, ec)) {
                if (entry.is_regular_file() && IsAudioFile(entry.path())) {
                    LoadAudio(entry.path());
                    return;
                }
            }
            status = "No supported audio found in folder";
            return;
        }
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        if (extension == ".adofai" || extension == ".json") LoadChart(path);
        else if (IsAudioFile(path)) LoadAudio(path);
        else status = "Drop a .adofai, .flac, .mp3, .wav, or .ogg file";
    }

    void AddEditorTile() {
        Tile tile;
        tile.angle = selectedAngle;
        tile.twirl = pendingTwirl;
        tile.multiplier = pendingSpeed ? std::optional<double>(1.5) : std::nullopt;
        if (selectedAngle == 999) tile.angle = 999.0;
        level.tiles.push_back(tile);
        RebuildPositions(level);
        pendingTwirl = false;
        pendingSpeed = false;
        status = "Chart tile " + std::to_string(level.tiles.size() - 1) + " added";
    }

    void ExportChart() {
        const fs::path directory = level.directory.empty() ? fs::current_path() : level.directory;
        const fs::path output = directory / "export.adofai";
        try {
            std::ofstream file(output, std::ios::binary);
            file << std::setw(2) << BuildLevelJson(level) << '\n';
            status = "Exported " + output.string();
        } catch (const std::exception& exception) {
            status = "Export failed: " + std::string(exception.what());
        }
    }

    void PollInputs(std::int64_t frameSteadyUs) {
        int key = GetKeyPressed();
        while (key != 0) {
            if (key == KEY_TAB) {
                editor = !editor;
                status = editor ? "Editor mode" : "Play mode";
            } else if (key == KEY_ESCAPE) {
                if (editor) editor = false;
                else status = "Drag a level or audio file to load it";
            } else if (key == KEY_F1) {
                autoplay = !autoplay;
                status = autoplay ? "Otto autoplay on" : "Otto autoplay off";
            } else if (key == KEY_F2) {
                LoadShowcase(showcaseIndex + 1);
            } else if (key == KEY_T && !editor && state == RunState::Playing) {
                TapBpm(ClockMicros());
                inputs.push_back(InputPulse{ClockMicros(), key, -1});
            } else if (key == KEY_B && state == RunState::Playing && autoGeneratedChart) {
                AddManualBeatAnchor(ClockMicros(), frameSteadyUs);
                inputs.push_back(InputPulse{ClockMicros(), key, -1});
            } else if (editor && key == KEY_SPACE) {
                AddEditorTile();
            } else if (!editor && Editor::IsGameplayKey(key)) {
                if (state == RunState::Ready) BeginCountdown();
                else if (state == RunState::Failed) {
                    ResetRun();
                    BeginCountdown();
                } else if (state == RunState::Playing) {
                    inputs.push_back(InputPulse{ClockMicros(), key, -1});
                }
            }
            key = GetKeyPressed();
        }
        for (int button : {MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE}) {
            if (IsMouseButtonPressed(button)) {
                const Vector2 mouse = GetMousePosition();
                if (!editor && mouse.x < 218.0f && mouse.y >= 57.0f && mouse.y <= 98.0f) {
                    OpenLevelDialog();
                } else if (!editor && HandleHudClick(mouse)) {
                } else if (editor && button == MOUSE_BUTTON_LEFT && BeginBeatMarkerDrag(mouse)) {
                } else if (editor && mouse.x > GetScreenWidth() - 285) {
                    HandleEditorClick(mouse);
                } else if (!editor && state == RunState::Ready) {
                    BeginCountdown();
                } else if (!editor && state == RunState::Failed) {
                    ResetRun();
                    BeginCountdown();
                } else if (!editor && state == RunState::Playing) {
                    inputs.push_back(InputPulse{ClockMicros(), KEY_NULL, button});
                }
            }
        }
        if (editor && draggingBeatMarker && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            UpdateDraggedBeatMarker(GetMousePosition());
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            draggingBeatMarker = false;
            draggedBeatIndex = -1;
        }
        (void)frameSteadyUs;
    }

    void OpenLevelDialog() {
        std::array<char, MAX_PATH> selectedPath{};
        static constexpr char filter[] =
            "Charts and audio\0*.adofai;*.json;*.flac;*.mp3;*.wav;*.ogg\0All files\0*.*\0\0";
        OPENFILENAMEA dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = static_cast<HWND>(GetWindowHandle());
        dialog.lpstrFilter = filter;
        dialog.lpstrFile = selectedPath.data();
        dialog.nMaxFile = static_cast<DWORD>(selectedPath.size());
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        dialog.lpstrTitle = "Load a chart or song";
        if (GetOpenFileNameA(&dialog)) LoadDropped(selectedPath.data());
    }

    void AdjustBpm(double amount) {
        if (autoGeneratedChart && baseTempoBpm > 0.0) {
            const double target = std::clamp(baseTempoBpm * tempoMultiplier + amount, 40.0, 240.0);
            SetTempoMultiplier(target / baseTempoBpm);
        } else {
            level.bpm = std::clamp(level.bpm + amount, 40.0, 240.0);
            bpm = level.bpm;
            if (state == RunState::Playing) segmentDuration = DurationForCurrentTile();
            status = TextFormat("BPM: %.1f", bpm);
        }
    }

    void AdjustOffset(double amount) {
        if (autoGeneratedChart) {
            manualOffsetAdjustment = std::clamp(manualOffsetAdjustment + amount, -2000.0, 2000.0);
            level.offsetMs = baseOffsetMs + manualOffsetAdjustment;
        } else {
            level.offsetMs = std::clamp(level.offsetMs + amount, -2000.0, 2000.0);
        }
        status = TextFormat("Offset: %.0f ms", level.offsetMs);
    }

    void TapBpm(std::int64_t timestamp) {
        if (!bpmTapTimes.empty() && timestamp - bpmTapTimes.back() > 2000000) bpmTapTimes.clear();
        bpmTapTimes.push_back(timestamp);
        if (bpmTapTimes.size() > 9) bpmTapTimes.erase(bpmTapTimes.begin());
        if (bpmTapTimes.size() < 2) {
            status = "Tap again on the beat";
            return;
        }
        std::vector<double> intervals;
        for (std::size_t i = 1; i < bpmTapTimes.size(); ++i) {
            intervals.push_back(static_cast<double>(bpmTapTimes[i] - bpmTapTimes[i - 1]) / 1000000.0);
        }
        std::sort(intervals.begin(), intervals.end());
        const double median = intervals[intervals.size() / 2];
        if (median > 0.0) AdjustBpm(60.0 / median - bpm);
        bpmTapTimes.clear();
        bpmTapTimes.push_back(timestamp);
    }

    bool HandleHudClick(Vector2 mouse) {
        if (mouse.y < 57.0f || mouse.y > 110.0f) return false;
        const float left = static_cast<float>(GetScreenWidth()) - 585.0f;
        const auto hit = [mouse](float x, float y, float width, float height) {
            return CheckCollisionPointRec(mouse, Rectangle{x, y, width, height});
        };
        if (hit(left + 48.0f, 62.0f, 27.0f, 29.0f)) AdjustBpm(-1.0);
        else if (hit(left + 121.0f, 62.0f, 27.0f, 29.0f)) AdjustBpm(1.0);
        else if (hit(left + 153.0f, 62.0f, 44.0f, 29.0f)) SetTempoMultiplier(0.5);
        else if (hit(left + 201.0f, 62.0f, 40.0f, 29.0f)) SetTempoMultiplier(2.0);
        else if (hit(left + 314.0f, 62.0f, 27.0f, 29.0f)) AdjustOffset(-5.0);
        else if (hit(left + 420.0f, 62.0f, 27.0f, 29.0f)) AdjustOffset(5.0);
        else if (hit(left + 462.0f, 62.0f, 105.0f, 29.0f)) TapBpm(ClockMicros());
        else if (hit(left + 355.0f, 91.0f, 212.0f, 17.0f)) CycleChartDensity();
        else return false;
        return true;
    }

    Rectangle TimelineRect(int width, int height) const {
        return Rectangle{28.0f, static_cast<float>(height) - 153.0f,
            std::max(120.0f, static_cast<float>(width) - 366.0f), 58.0f};
    }

    bool BeginBeatMarkerDrag(Vector2 mouse) {
        if (detectedBeatTimes.empty() || songDurationSeconds <= 0.0) return false;
        const Rectangle timeline = TimelineRect(GetScreenWidth(), GetScreenHeight());
        if (!CheckCollisionPointRec(mouse, timeline)) return false;
        float nearestDistance = 9.0f;
        int nearestIndex = -1;
        for (std::size_t i = 0; i < detectedBeatTimes.size(); ++i) {
            const float markerX = timeline.x + static_cast<float>(detectedBeatTimes[i] / songDurationSeconds) * timeline.width;
            const float distance = std::abs(mouse.x - markerX);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                nearestIndex = static_cast<int>(i);
            }
        }
        if (nearestIndex < 0) return false;
        draggedBeatIndex = nearestIndex;
        draggingBeatMarker = true;
        return true;
    }

    void UpdateDraggedBeatMarker(Vector2 mouse) {
        if (draggedBeatIndex < 0 || draggedBeatIndex >= static_cast<int>(detectedBeatTimes.size())) return;
        const Rectangle timeline = TimelineRect(GetScreenWidth(), GetScreenHeight());
        const double ratio = std::clamp((mouse.x - timeline.x) / timeline.width, 0.0f, 1.0f);
        double time = ratio * songDurationSeconds;
        const std::size_t index = static_cast<std::size_t>(draggedBeatIndex);
        if (index > 0) time = std::max(time, detectedBeatTimes[index - 1] + 0.08);
        if (index + 1 < detectedBeatTimes.size()) time = std::min(time, detectedBeatTimes[index + 1] - 0.08);
        if (std::abs(time - detectedBeatTimes[index]) < 0.008) return;
        detectedBeatTimes[index] = time;
        GenerateAutoChart();
        status = "Beat anchor moved";
    }

    void AddManualBeatAnchor(std::int64_t timestamp, std::int64_t frameSteadyUs) {
        const double adjustedTime = gameClock + static_cast<double>(timestamp - frameSteadyUs) / 1000000.0;
        const double songTime = std::clamp(adjustedTime + level.offsetMs / 1000.0, 0.0,
            std::max(0.0, songDurationSeconds));
        auto position = std::lower_bound(detectedBeatTimes.begin(), detectedBeatTimes.end(), songTime);
        if (position != detectedBeatTimes.end() && std::abs(*position - songTime) < 0.08) {
            *position = songTime;
        } else if (position != detectedBeatTimes.begin() && std::abs(*(position - 1) - songTime) < 0.08) {
            *(position - 1) = songTime;
        } else {
            detectedBeatTimes.insert(position, songTime);
        }
        GenerateAutoChart();
        const auto nextBeat = std::upper_bound(chartBeatTimes.begin(), chartBeatTimes.end(), songTime);
        currentTile = nextBeat == chartBeatTimes.begin() ? 0
            : std::clamp(static_cast<int>(std::distance(chartBeatTimes.begin(), nextBeat) - 1),
                0, static_cast<int>(level.tiles.size()) - 1);
        incomingAngle = currentTile > 0 ? level.tiles[static_cast<std::size_t>(currentTile - 1)].angle
                                        : level.tiles[0].angle;
        segmentStart = gameClock;
        ApplyTileActions(currentTile);
        segmentDuration = DurationForCurrentTile();
        status = "Manual beat anchor added";
    }

    static std::int64_t ClockMicros() {
        return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
    }

    void HandleEditorClick(Vector2 mouse) {
        const float x = static_cast<float>(GetScreenWidth()) - 262.0f;
        if (mouse.y > 152.0f && mouse.y < 208.0f) {
            const std::array<int, 9> choices{15, 30, 45, 60, 90, 120, 135, 150, 180};
            const int column = std::clamp(static_cast<int>((mouse.x - x) / 55.0f), 0, 4);
            const int row = mouse.y < 180.0f ? 0 : 1;
            selectedAngle = choices[std::min(row * 5 + column, 8)];
        } else if (mouse.y >= 218.0f && mouse.y < 256.0f) {
            selectedAngle = 999;
        } else if (mouse.y >= 264.0f && mouse.y < 302.0f) {
            pendingTwirl = !pendingTwirl;
        } else if (mouse.y >= 310.0f && mouse.y < 348.0f) {
            pendingSpeed = !pendingSpeed;
        } else if (mouse.y >= 356.0f && mouse.y < 394.0f) {
            level.bpm = std::clamp(level.bpm + 10.0, 30.0, 400.0);
            status = "Editor tempo: " + std::to_string(static_cast<int>(level.bpm)) + " BPM";
        } else if (mouse.y >= 402.0f && mouse.y < 440.0f) {
            autoplay = !autoplay;
            status = autoplay ? "Autoplay on" : "Autoplay off";
        } else if (mouse.y >= 448.0f && mouse.y < 486.0f) {
            ExportChart();
        }
    }

    double WindowDegrees() const {
        const double pure = std::min(15.0, 0.025 * bpm * 3.0);
        (void)pure;
        return 45.0;
    }

    Color JudgeColor(double errorDegrees) const {
        const double magnitude = std::abs(errorDegrees);
        if (magnitude <= 15.0) return Mint;
        if (magnitude <= 30.0) return errorDegrees < 0.0 ? Color{174, 245, 91, 255} : Color{219, 232, 87, 255};
        return Color{255, 166, 77, 255};
    }

    void HandleHit(double inputTime, int keyCode = KEY_SPACE, int mouseButton = -1) {
        if (state != RunState::Playing || currentTile >= static_cast<int>(level.tiles.size())) return;
        if (holdActive) return;
        const double targetTime = segmentStart + segmentDuration;
        const double errorSeconds = inputTime - targetTime;
        const double errorDegrees = errorSeconds * bpm * 3.0;
        const double windowDegrees = WindowDegrees();
        if (errorDegrees < -windowDegrees) {
            ++earlyMashCount;
            status = earlyMashCount >= 3 ? "OVERLOAD / Restarting" : "Too early!";
            if (earlyMashCount >= 3) FailRun(true);
            return;
        }
        if (errorDegrees > windowDegrees) {
            FailRun(false);
            return;
        }
        const Color judgement = JudgeColor(errorDegrees);
        hitErrorMs = errorSeconds * 1000.0;
        errorMarks.push_back(ErrorMark{static_cast<float>(hitErrorMs), judgement});
        if (errorMarks.size() > 28) errorMarks.erase(errorMarks.begin());
        ++hitCount;
        if (std::abs(errorDegrees) <= std::min(15.0, 0.025 * bpm * 3.0)) ++pureCount;
        earlyMashCount = 0;
        PlayHitSound();
        flash = 1.0f;
        status = errorDegrees < 0.0 ? "EARLY / " : (errorDegrees > 0.0 ? "LATE / " : "ON BEAT / ");
        status += std::to_string(static_cast<int>(std::round(std::abs(hitErrorMs)))) + " ms";

        const Tile& tile = level.tiles[static_cast<std::size_t>(currentTile)];
        if (tile.holdBeats) {
            holdActive = true;
            holdKeyCode = keyCode;
            holdMouseButton = mouseButton;
            holdReleaseTime = targetTime + *tile.holdBeats * 60.0 / bpm;
            segmentStart = targetTime;
            segmentDuration = holdReleaseTime - targetTime;
            status = "HOLD / release on the end beat";
            return;
        }
        CompleteCurrentTile(targetTime);
    }

    void CompleteCurrentTile(double targetTime) {
        if (currentTile >= static_cast<int>(level.tiles.size())) return;
        const Tile& tile = level.tiles[static_cast<std::size_t>(currentTile)];
        segmentStart = targetTime;
        if (tile.angle == 999.0) {
            incomingAngle = Normalize360(incomingAngle + 180.0);
            clockwise = !clockwise;
        } else {
            incomingAngle = tile.angle;
        }
        ++currentTile;
        if (currentTile >= static_cast<int>(level.tiles.size())) {
            state = RunState::Failed;
            status = "Chart complete / Tab to edit";
            return;
        }
        ApplyTileActions(currentTile);
        segmentDuration = DurationForCurrentTile();
    }

    bool IsHoldInputDown() const {
        if (holdMouseButton >= 0) return IsMouseButtonDown(holdMouseButton);
        return holdKeyCode > 0 && IsKeyDown(holdKeyCode);
    }

    void FailRun(bool overload) {
        state = RunState::Failed;
        holdActive = false;
        shake = 1.0f;
        status = overload ? "Overload / Restarting at checkpoint" : "Miss / Restarting at checkpoint";
        const Vector2 center = level.tiles[static_cast<std::size_t>(std::clamp(currentTile, 0,
            static_cast<int>(level.tiles.size()) - 1))].position;
        for (int i = 0; i < 36; ++i) {
            const float angle = static_cast<float>(i) * 10.0f * static_cast<float>(Pi) / 180.0f;
            const float speed = static_cast<float>(70 + (i % 5) * 21);
            particles.push_back(Particle{center, Vector2{std::cos(angle) * speed, std::sin(angle) * speed},
                0.9f, i % 2 == 0 ? Fire : Ice});
        }
    }

    void Update(double dt, std::int64_t frameSteadyUs) {
        if (IsFileDropped()) {
            FilePathList dropped = LoadDroppedFiles();
            for (unsigned int i = 0; i < dropped.count; ++i) LoadDropped(dropped.paths[i]);
            UnloadDroppedFiles(dropped);
        }
        if (state == RunState::Countdown) {
            const double elapsed = GetTime() - countdownStart;
            const int beatsElapsed = std::clamp(static_cast<int>(elapsed * level.bpm / 60.0) + 1,
                1, CountdownBeats);
            while (countdownTick < beatsElapsed) {
                PlaySound(tickSound);
                ++countdownTick;
            }
            if (elapsed >= countdownDuration) StartMusic();
        }
        if (state == RunState::Playing) {
            gameClock = ReadGameClock();
            PollInputs(frameSteadyUs);
            const double missLimit = (WindowDegrees() / (bpm * 3.0));
            if (holdActive) {
                const bool held = autoplay || IsHoldInputDown();
                const double releaseError = gameClock - holdReleaseTime;
                if (autoplay && releaseError >= 0.0) {
                    holdActive = false;
                    CompleteCurrentTile(holdReleaseTime);
                } else if (releaseError > missLimit) {
                    FailRun(false);
                } else if (!held && releaseError < -missLimit) {
                    FailRun(true);
                } else if (!held) {
                    holdActive = false;
                    CompleteCurrentTile(holdReleaseTime);
                }
            } else {
                if (autoplay && gameClock >= segmentStart + segmentDuration) {
                    HandleHit(segmentStart + segmentDuration);
                }
                if (!holdActive && gameClock > segmentStart + segmentDuration + missLimit) FailRun(false);
            }
            while (!inputs.empty()) {
                const InputPulse pulse = inputs.front();
                inputs.erase(inputs.begin());
                const double pulseTime = gameClock + static_cast<double>(pulse.timestampUs - frameSteadyUs) / 1000000.0;
                HandleHit(pulseTime, pulse.keyCode, pulse.mouseButton);
            }
        } else {
            PollInputs(frameSteadyUs);
        }
        for (Particle& particle : particles) {
            particle.position = Add(particle.position, Scale(particle.velocity, static_cast<float>(dt)));
            particle.velocity = Scale(particle.velocity, 0.985f);
            particle.life -= static_cast<float>(dt);
        }
        std::erase_if(particles, [](const Particle& particle) { return particle.life <= 0.0f; });
        flash = std::max(0.0f, flash - static_cast<float>(dt) * 2.8f);
        shake = std::max(0.0f, shake - static_cast<float>(dt) * 2.2f);
        UpdateCamera(dt);
    }

    void UpdateCamera(double dt) {
        if (level.tiles.empty()) return;
        const int index = std::clamp(currentTile, 0, static_cast<int>(level.tiles.size()) - 1);
        const Vector2 target = level.tiles[static_cast<std::size_t>(index)].position;
        constexpr float spring = 14.0f;
        cameraVelocity.x += (target.x - cameraTarget.x) * spring * spring * static_cast<float>(dt)
            - 2.0f * spring * cameraVelocity.x * static_cast<float>(dt);
        cameraVelocity.y += (target.y - cameraTarget.y) * spring * spring * static_cast<float>(dt)
            - 2.0f * spring * cameraVelocity.y * static_cast<float>(dt);
        cameraTarget = Add(cameraTarget, Scale(cameraVelocity, static_cast<float>(dt)));
        const double phase = segmentDuration > 0.0 ? (gameClock - segmentStart) / segmentDuration : 0.0;
        cameraZoom = 1.0f + 0.018f * static_cast<float>(std::sin(phase * 2.0 * Pi));
    }

    void Draw() {
        const int width = GetScreenWidth();
        const int height = GetScreenHeight();
        ClearBackground(level.backgroundColor);
        Renderer::DrawBackgroundGrid(width, height);
        Camera2D camera{};
        const float shakeX = shake > 0.0f ? static_cast<float>(GetRandomValue(-5, 5)) * shake : 0.0f;
        const float shakeY = shake > 0.0f ? static_cast<float>(GetRandomValue(-5, 5)) * shake : 0.0f;
        camera.offset = Vector2{width * 0.48f + shakeX, height * 0.54f + shakeY};
        camera.target = cameraTarget;
        camera.rotation = 0.0f;
        camera.zoom = cameraZoom;
        BeginMode2D(camera);
        DrawTrack();
        DrawPlanets();
        DrawParticles();
        EndMode2D();
        DrawHud(width, height);
        if (flash > 0.0f) DrawRectangle(0, 0, width, height, Color{150, 255, 209, static_cast<unsigned char>(flash * 22.0f)});
    }

    void DrawTrack() const {
        if (level.tiles.empty()) return;
        const std::size_t end = std::min(level.tiles.size(), static_cast<std::size_t>(currentTile + 14));
        const std::size_t begin = currentTile > 5 ? static_cast<std::size_t>(currentTile - 5) : 0;
        for (std::size_t i = begin; i < end; ++i) {
            const Tile& tile = level.tiles[i];
            if (i + 1 < level.tiles.size()) {
                const Tile& next = level.tiles[i + 1];
                const bool active = i == static_cast<std::size_t>(currentTile);
                const bool hold = tile.holdBeats.has_value();
                const float outlineWidth = hold ? 92.0f : 66.0f;
                const float fillWidth = hold ? 80.0f : 56.0f;
                if (active) DrawLineEx(tile.position, next.position, outlineWidth + 12.0f,
                    Color{RoadEdge.r, RoadEdge.g, RoadEdge.b, 48});
                DrawLineEx(tile.position, next.position, outlineWidth,
                    active ? RoadEdge : Color{151, 185, 190, 230});
                DrawLineEx(tile.position, next.position, fillWidth, hold ? Color{47, 54, 72, 255} : RoadFill);
                if (hold) DrawLineEx(tile.position, next.position, 3.0f, Gold);
            }
        }
        for (std::size_t i = begin; i < end; ++i) {
            const Tile& tile = level.tiles[i];
            const bool active = i == static_cast<std::size_t>(currentTile);
            if (active) {
                DrawCircleGradient(static_cast<int>(tile.position.x), static_cast<int>(tile.position.y), 60.0f,
                    Color{RoadEdge.r, RoadEdge.g, RoadEdge.b, 105}, Color{RoadEdge.r, RoadEdge.g, RoadEdge.b, 0});
            }
            DrawPoly(tile.position, 8, 34.0f, 22.5f, active ? RoadEdge : Color{151, 185, 190, 255});
            DrawPoly(tile.position, 8, 29.0f, 22.5f, RoadFill);
            DrawPolyLinesEx(tile.position, 8, 31.5f, 22.5f, active ? 2.8f : 2.0f,
                active ? Color{79, 209, 197, 255} : Color{202, 220, 223, 245});
            if (tile.angle == 999.0) {
                DrawTriangle(Vector2{tile.position.x + 24.0f, tile.position.y - 31.0f},
                    Vector2{tile.position.x + 39.0f, tile.position.y - 3.0f},
                    Vector2{tile.position.x + 10.0f, tile.position.y - 5.0f},
                    active ? Gold : level.secondaryTrackColor);
            }
            if (tile.checkpoint) {
                DrawCircleLines(static_cast<int>(tile.position.x), static_cast<int>(tile.position.y), 22.0f, Gold);
                DrawLineEx(Vector2{tile.position.x - 12.0f, tile.position.y - 20.0f},
                    Vector2{tile.position.x - 12.0f, tile.position.y + 20.0f}, 2.0f, Gold);
                DrawTriangle(Vector2{tile.position.x - 10.0f, tile.position.y - 19.0f},
                    Vector2{tile.position.x + 8.0f, tile.position.y - 12.0f},
                    Vector2{tile.position.x - 10.0f, tile.position.y - 5.0f}, Gold);
            }
            if (tile.holdBeats) {
                DrawRectangle(static_cast<int>(tile.position.x - 5.0f), static_cast<int>(tile.position.y - 16.0f),
                    10, 32, Gold);
                DrawRectangle(static_cast<int>(tile.position.x - 2.0f), static_cast<int>(tile.position.y - 12.0f),
                    4, 24, RoadFill);
            }
            if (tile.twirl) {
                const float y = tile.position.y - 43.0f;
                DrawLineEx(Vector2{tile.position.x - 8.0f, y}, Vector2{tile.position.x + 8.0f, y}, 2.0f, Mint);
                DrawTriangle(Vector2{tile.position.x + 11.0f, y}, Vector2{tile.position.x + 4.0f, y - 4.0f},
                    Vector2{tile.position.x + 4.0f, y + 4.0f}, Mint);
                DrawLineEx(Vector2{tile.position.x + 8.0f, y + 7.0f}, Vector2{tile.position.x - 8.0f, y + 7.0f}, 2.0f, Mint);
                DrawTriangle(Vector2{tile.position.x - 11.0f, y + 7.0f}, Vector2{tile.position.x - 4.0f, y + 3.0f},
                    Vector2{tile.position.x - 4.0f, y + 11.0f}, Mint);
            }
            if (tile.bpm || tile.multiplier) {
                const bool speedUp = tile.multiplier ? *tile.multiplier > 1.0
                    : tile.bpm.value_or(level.bpm) > level.bpm;
                DrawUiText(speedUp ? ">>" : "<<", static_cast<int>(tile.position.x + 15.0f),
                    static_cast<int>(tile.position.y - 24.0f), 14.0f, speedUp ? Fire : Ice);
            }
        }
    }

    void DrawPlanets() {
        if (level.tiles.empty()) return;
        const Vector2 pivot = level.tiles[static_cast<std::size_t>(std::clamp(currentTile, 0,
            static_cast<int>(level.tiles.size()) - 1))].position;
        const double travel = level.tiles[static_cast<std::size_t>(std::clamp(currentTile, 0,
            static_cast<int>(level.tiles.size()) - 1))].angle == 999.0
            ? 180.0 : TravelAngle(incomingAngle, level.tiles[static_cast<std::size_t>(currentTile)].angle, clockwise);
        if (travel >= 359.0) {
            const float pulse = 70.0f + 4.0f * static_cast<float>(std::sin(GetTime() * 5.0));
            DrawCircleLines(static_cast<int>(pivot.x), static_cast<int>(pivot.y), pulse, Color{Gold.r, Gold.g, Gold.b, 205});
            DrawCircleLines(static_cast<int>(pivot.x), static_cast<int>(pivot.y), pulse + 5.0f,
                Color{Gold.r, Gold.g, Gold.b, 95});
        }
        double progress = 0.0;
        if (state == RunState::Ready) {
            progress = std::fmod(GetTime() * 0.055, 1.0);
        } else if (state == RunState::Countdown) {
            progress = std::clamp((GetTime() - countdownStart) / countdownDuration, 0.0, 1.0);
        } else if (segmentDuration > 0.0) {
            progress = std::clamp((gameClock - segmentStart) / segmentDuration, 0.0, 1.0);
        }
        const double direction = clockwise ? -1.0 : 1.0;
        const double angle = (Normalize360(incomingAngle + 180.0) + direction * travel * progress) * Pi / 180.0;
        const float radius = 56.0f;
        const Vector2 firePos{pivot.x + static_cast<float>(std::cos(angle) * radius),
            pivot.y - static_cast<float>(std::sin(angle) * radius)};
        const Vector2 icePos{pivot.x - static_cast<float>(std::cos(angle) * radius),
            pivot.y + static_cast<float>(std::sin(angle) * radius)};
        DrawLineEx(firePos, icePos, 2.0f, Color{207, 220, 219, 125});
        fireTrail[static_cast<std::size_t>(trailHead)] = firePos;
        iceTrail[static_cast<std::size_t>(trailHead)] = icePos;
        trailHead = (trailHead + 1) % static_cast<int>(fireTrail.size());
        trailCount = std::min(static_cast<int>(fireTrail.size()), trailCount + 1);
        BeginBlendMode(BLEND_ADDITIVE);
        for (int i = 1; i < trailCount; ++i) {
            const int oldest = (trailHead + static_cast<int>(fireTrail.size()) - trailCount) % static_cast<int>(fireTrail.size());
            const int previous = (oldest + i - 1) % static_cast<int>(fireTrail.size());
            const int current = (oldest + i) % static_cast<int>(fireTrail.size());
            const float weight = static_cast<float>(i) / static_cast<float>(trailCount);
            const float thickness = 2.0f + weight * 7.0f;
            const auto alpha = static_cast<unsigned char>(weight * 135.0f);
            DrawLineEx(fireTrail[static_cast<std::size_t>(previous)], fireTrail[static_cast<std::size_t>(current)], thickness,
                Color{Fire.r, Fire.g, Fire.b, alpha});
            DrawLineEx(iceTrail[static_cast<std::size_t>(previous)], iceTrail[static_cast<std::size_t>(current)], thickness,
                Color{Ice.r, Ice.g, Ice.b, alpha});
        }
        DrawCircleGradient(static_cast<int>(firePos.x), static_cast<int>(firePos.y), 42.0f,
            Color{Fire.r, Fire.g, Fire.b, 180}, Color{Fire.r, Fire.g, Fire.b, 0});
        DrawCircleGradient(static_cast<int>(icePos.x), static_cast<int>(icePos.y), 42.0f,
            Color{Ice.r, Ice.g, Ice.b, 180}, Color{Ice.r, Ice.g, Ice.b, 0});
        EndBlendMode();
        DrawCircleV(firePos, 18.0f, Fire);
        DrawCircleV(icePos, 18.0f, Ice);
        DrawCircleV(firePos, 6.0f, Color{255, 235, 214, 255});
        DrawCircleV(icePos, 6.0f, Color{229, 248, 255, 255});
        DrawCircleV(pivot, 3.0f, Color{235, 247, 235, 220});
    }

    void DrawParticles() const {
        for (const Particle& particle : particles) {
            const unsigned char alpha = static_cast<unsigned char>(std::clamp(particle.life / 0.9f, 0.0f, 1.0f) * 255.0f);
            DrawCircleV(particle.position, 3.0f, Color{particle.color.r, particle.color.g, particle.color.b, alpha});
        }
    }

    void DrawHud(int width, int height) const {
        DrawRectangle(0, 0, width, 112, Color{10, 16, 21, 240});
        DrawRectangle(0, 111, width, 1, Color{125, 255, 201, 70});
        DrawUiText("ORBIT BEAT", 30, 10, 29.0f, Mint);
        DrawRectangle(30, 57, 178, 39, Color{36, 62, 61, 255});
        DrawRectangleLines(30, 57, 178, 39, RoadEdge);
        DrawUiText("LOAD SONG / .ADOFAI", 42, 67, 14.0f, RAYWHITE);
        DrawUiText("or drop a chart / audio file", 224, 67, 15.0f, Color{171, 190, 187, 255});
        const std::string title = loadedName;
        DrawUiText(title.c_str(), std::max(420, width / 2 - MeasureUiText(title.c_str(), 21.0f) / 2), 15, 21.0f, RAYWHITE);
        DrawUiText(TextFormat("TILE %02d / %02d", std::min(currentTile + 1, static_cast<int>(level.tiles.size())),
            static_cast<int>(level.tiles.size())), width - 186, 24, 15.0f, Color{157, 181, 177, 255});
        DrawQuickControls(width);
        DrawCircle(34, height - 33, 5, Fire);
        DrawUiText("FIRE", 46, height - 43, 14.0f, Color{224, 172, 164, 255});
        DrawCircle(103, height - 33, 5, Ice);
        DrawUiText("ICE", 115, height - 43, 14.0f, Color{164, 207, 224, 255});
        DrawUiText(TextFormat("HITS %03d", hitCount), width - 178, height - 49, 15.0f, Color{194, 212, 207, 255});
        DrawUiText(TextFormat("PURE %03d", pureCount), width - 86, height - 49, 15.0f, Mint);
        DrawUiText(status.c_str(), 32, height - 80, 16.0f,
            state == RunState::Failed ? Color{255, 133, 119, 255} : Color{185, 204, 198, 255});
        DrawHitMeter(width, height);
        if (state == RunState::Ready) {
            const char* prompt = "PRESS ANY KEY OR CLICK TO START";
            const int promptWidth = MeasureUiText(prompt, 27.0f);
            DrawUiText(prompt, width / 2 - promptWidth / 2, height / 2 + 96, 27.0f, RAYWHITE);
            DrawUiText("TILE 01  /  WAITING FOR YOUR CUE", width / 2 - 154, height / 2 + 137,
                14.0f, Color{153, 183, 175, 255});
        }
        if (state == RunState::Countdown) DrawCountdown(width, height);
        if (editor) {
            DrawEditorTimeline(width, height);
            DrawEditorPanel(width, height);
        } else if (showHelp) {
            DrawUiText("SPACE / CLICK  HIT", width - 278, 124, 15.0f, RAYWHITE);
            DrawUiText("TAB EDITOR   F1 OTTO   F2 NEXT SET", width - 278, 149, 13.0f, Color{155, 181, 173, 255});
        }
        if (state == RunState::Failed) {
            const char* message = currentTile >= static_cast<int>(level.tiles.size()) ? "CHART CLEAR" : "BEAT LOST";
            DrawUiText(message, width / 2 - MeasureUiText(message, 42.0f) / 2, height / 2 - 98, 42.0f, RAYWHITE);
            DrawUiText("ANY KEY OR CLICK TO RESTART", width / 2 - 125, height / 2 - 42, 17.0f, Mint);
        }
    }

    void DrawHitMeter(int width, int height) const {
        const float center = width * 0.5f;
        const float y = static_cast<float>(height) - 36.0f;
        DrawLineEx(Vector2{center - 150.0f, y}, Vector2{center + 150.0f, y}, 2.0f, Color{86, 108, 108, 210});
        for (int degree : {-45, -30, -15, 0, 15, 30, 45}) {
            const float x = center + static_cast<float>(degree) * (150.0f / 45.0f);
            DrawLine(static_cast<int>(x), static_cast<int>(y - (degree == 0 ? 9.0f : 5.0f)),
                static_cast<int>(x), static_cast<int>(y + 5.0f), degree == 0 ? Mint : Line);
        }
        for (std::size_t i = 0; i < errorMarks.size(); ++i) {
            const float x = center + std::clamp(errorMarks[i].errorMs * static_cast<float>(bpm * 3.0 / 1000.0), -45.0f, 45.0f) * (150.0f / 45.0f);
            DrawCircle(static_cast<int>(x), static_cast<int>(y - 10.0f - (i % 2) * 4), 3, errorMarks[i].color);
        }
        DrawUiText("EARLY", static_cast<int>(center - 196.0f), static_cast<int>(y - 8.0f), 12.0f, Color{161, 197, 165, 255});
        DrawUiText("LATE", static_cast<int>(center + 164.0f), static_cast<int>(y - 8.0f), 12.0f, Color{212, 181, 128, 255});
    }

    void DrawQuickControls(int width) const {
        const float left = static_cast<float>(width) - 585.0f;
        DrawUiText("BPM:", static_cast<int>(left), 68, 14.0f, Color{157, 181, 177, 255});
        DrawQuickButton(left + 48.0f, "-");
        DrawUiText(TextFormat("%.0f", bpm), static_cast<int>(left + 82.0f), 67, 16.0f, Gold);
        DrawQuickButton(left + 121.0f, "+");
        DrawScaleButton(left + 153.0f, 44.0f, "0.5x", tempoMultiplier == 0.5);
        DrawScaleButton(left + 201.0f, 40.0f, "2x", tempoMultiplier == 2.0);
        DrawUiText("OFFSET:", static_cast<int>(left + 247.0f), 68, 14.0f, Color{157, 181, 177, 255});
        DrawQuickButton(left + 314.0f, "-");
        DrawUiText(TextFormat("%.0fms", level.offsetMs), static_cast<int>(left + 347.0f), 67, 15.0f, RAYWHITE);
        DrawQuickButton(left + 420.0f, "+");
        DrawRectangle(static_cast<int>(left + 462.0f), 62, 105, 29, Color{36, 62, 61, 255});
        DrawRectangleLines(static_cast<int>(left + 462.0f), 62, 105, 29, RoadEdge);
        DrawUiText("TAP BPM", static_cast<int>(left + 476.0f), 68, 14.0f, Mint);
        const char* density = chartDensity == ChartDensity::Beats ? "GRID: 1X BEATS"
            : chartDensity == ChartDensity::EighthNotes ? "GRID: 2X EIGHTH-NOTES" : "GRID: MIXED RHYTHMS";
        DrawRectangle(static_cast<int>(left + 355.0f), 92, 212, 17, Color{24, 35, 42, 245});
        DrawRectangleLines(static_cast<int>(left + 355.0f), 92, 212, 17, Color{72, 98, 102, 255});
        DrawUiText(density, static_cast<int>(left + 365.0f), 93, 12.0f, Color{177, 207, 195, 255});
    }

    void DrawQuickButton(float x, const char* text) const {
        DrawRectangle(static_cast<int>(x), 62, 27, 29, Color{34, 45, 54, 255});
        DrawRectangleLines(static_cast<int>(x), 62, 27, 29, Color{93, 120, 128, 255});
        DrawUiText(text, static_cast<int>(x + 9.0f), 66, 17.0f, RAYWHITE);
    }

    void DrawScaleButton(float x, float width, const char* text, bool active) const {
        DrawRectangle(static_cast<int>(x), 62, static_cast<int>(width), 29,
            active ? Color{47, 86, 73, 255} : Color{34, 45, 54, 255});
        DrawRectangleLines(static_cast<int>(x), 62, static_cast<int>(width), 29,
            active ? RoadEdge : Color{93, 120, 128, 255});
        const int textWidth = MeasureUiText(text, 13.0f);
        DrawUiText(text, static_cast<int>(x + (width - textWidth) * 0.5f), 69, 13.0f,
            active ? Mint : RAYWHITE);
    }

    void DrawEditorTimeline(int width, int height) const {
        const Rectangle timeline = TimelineRect(width, height);
        Editor::DrawWaveformTimeline(timeline, waveformEnvelope, detectedBeatTimes,
            songDurationSeconds, draggedBeatIndex, uiFont, uiFontLoaded);
    }

    void DrawCountdown(int width, int height) const {
        const double elapsed = GetTime() - countdownStart;
        const int beat = std::clamp(static_cast<int>(elapsed * level.bpm / 60.0), 0, CountdownBeats - 1);
        const std::array<const char*, CountdownBeats> labels{"3", "2", "1", "GO!"};
        const char* label = labels[static_cast<std::size_t>(beat)];
        const float pulse = 1.0f + 0.07f * static_cast<float>(std::sin(elapsed * level.bpm * Pi / 30.0));
        const float fontSize = 76.0f * pulse;
        DrawRectangle(0, 112, width, height - 212, Color{8, 14, 17, 125});
        const char* title = "COUNT IN";
        DrawUiText(title, width / 2 - MeasureUiText(title, 19.0f) / 2, height / 2 - 90, 19.0f,
            Color{167, 193, 184, 255});
        DrawUiText(label, width / 2 - MeasureUiText(label, fontSize) / 2, height / 2 - 40,
            fontSize, Mint);
        DrawUiText(TextFormat("%.0f BPM", level.bpm), width / 2 - 38, height / 2 + 62,
            16.0f, Color{178, 201, 192, 255});
    }

    void DrawEditorPanel(int width, int height) const {
        const int x = width - 288;
        DrawRectangle(x, 87, 270, std::max(420, height - 180), Panel);
        DrawRectangle(x, 87, 3, std::max(420, height - 180), Mint);
        DrawUiText("CHART EDITOR", x + 17, 103, 19.0f, Mint);
        DrawUiText(TextFormat("%d tiles   /   Space adds", static_cast<int>(level.tiles.size())), x + 17, 128, 14.0f, Color{165, 188, 182, 255});
        DrawUiText("ANGLE", x + 17, 151, 13.0f, Color{136, 165, 156, 255});
        const std::array<int, 9> choices{15, 30, 45, 60, 90, 120, 135, 150, 180};
        for (int i = 0; i < static_cast<int>(choices.size()); ++i) {
            const int row = i / 5;
            const int col = i % 5;
            const Rectangle button{static_cast<float>(x + 14 + col * 48), static_cast<float>(164 + row * 31), 43, 25};
            const bool active = selectedAngle == choices[static_cast<std::size_t>(i)];
            DrawRectangleRec(button, active ? Color{50, 106, 83, 255} : Color{32, 46, 49, 255});
            DrawUiText(TextFormat("%d", choices[static_cast<std::size_t>(i)]), static_cast<int>(button.x + 4), static_cast<int>(button.y + 5), 13.0f, active ? Mint : RAYWHITE);
        }
        DrawEditorButton(x + 14, 230, "999   MIDSPIN", selectedAngle == 999);
        DrawEditorButton(x + 14, 276, pendingTwirl ? "TWIRL   ON" : "TWIRL   OFF", pendingTwirl);
        DrawEditorButton(x + 14, 322, pendingSpeed ? "SPEED   x1.5" : "SPEED   x1.0", pendingSpeed);
        DrawEditorButton(x + 14, 368, TextFormat("TEMPO   %d BPM   +10", static_cast<int>(level.bpm)), false);
        DrawEditorButton(x + 14, 414, autoplay ? "OTTO   ON" : "OTTO   OFF", autoplay);
        DrawEditorButton(x + 14, 460, "EXPORT   export.adofai", true);
        DrawUiText("TAP SPACE WHILE MUSIC PLAYS", x + 15, 511, 12.0f, Color{142, 169, 161, 255});
        DrawUiText("B adds a beat anchor during playback", x + 15, 530, 12.0f, Color{142, 169, 161, 255});
    }

    void DrawEditorButton(int x, int y, const char* text, bool active) const {
        Editor::DrawButton(uiFont, uiFontLoaded, x, y, text, active);
    }

    void DrawUiText(const char* text, int x, int y, float size, Color color) const {
        Renderer::DrawUiText(uiFont, uiFontLoaded, text, x, y, size, color);
    }

    int MeasureUiText(const char* text, float size) const {
        return Renderer::MeasureUiText(uiFont, uiFontLoaded, text, size);
    }
};

} // namespace

int main() {
    GameEngine game;
    game.Initialize();
    while (!WindowShouldClose()) {
        const double dt = std::min(GetFrameTime(), 0.05f);
        const std::int64_t frameSteadyUs = GameEngine::ClockMicros();
        game.Update(dt, frameSteadyUs);
        BeginDrawing();
        game.Draw();
        EndDrawing();
    }
    game.Shutdown();
    return 0;
}
