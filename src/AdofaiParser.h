#pragma once

#include <raylib.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace orbit {

using Json = nlohmann::json;

struct Tile {
    double angle = 0.0;
    Vector2 position{0.0f, 0.0f};
    bool twirl = false;
    bool checkpoint = false;
    std::optional<double> bpm;
    std::optional<double> multiplier;
    std::optional<double> holdBeats;
    std::string hitsound;
};

struct Level {
    std::vector<Tile> tiles;
    std::filesystem::path directory;
    std::string songFilename;
    double bpm = 120.0;
    double offsetMs = 0.0;
    double pitch = 1.0;
    int countdownTicks = 4;
    Color trackColor{128, 178, 169, 255};
    Color secondaryTrackColor{255, 185, 102, 255};
    Color backgroundColor{13, 20, 27, 255};
};

Level MakeDefaultLevel();
void RebuildPositions(Level& level);
bool LoadLevelFile(const std::filesystem::path& path, Level& output, std::string& error);
Json BuildLevelJson(const Level& level);

}