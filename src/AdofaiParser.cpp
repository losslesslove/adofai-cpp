#include "AdofaiParser.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace orbit {
namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr float TileSpacing = 112.0f;

std::string SanitizeTrailingCommas(const std::string& source) {
    std::string result;
    result.reserve(source.size());
    bool inString = false;
    bool escaped = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char ch = source[i];
        if (inString) {
            result.push_back(ch);
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') inString = false;
            continue;
        }
        if (ch == '"') {
            inString = true;
            result.push_back(ch);
            continue;
        }
        if (ch == ',') {
            std::size_t next = i + 1;
            while (next < source.size() && std::isspace(static_cast<unsigned char>(source[next]))) ++next;
            if (next < source.size() && (source[next] == ']' || source[next] == '}')) continue;
        }
        result.push_back(ch);
    }
    return result;
}

Color ParseHexColor(const Json& value, Color fallback) {
    if (!value.is_string()) return fallback;
    std::string hex = value.get<std::string>();
    if (!hex.empty() && hex.front() == '#') hex.erase(hex.begin());
    if (hex.size() != 6) return fallback;
    try {
        const auto channel = [&hex](std::size_t offset) {
            return static_cast<unsigned char>(std::stoul(hex.substr(offset, 2), nullptr, 16));
        };
        return Color{channel(0), channel(2), channel(4), 255};
    } catch (...) {
        return fallback;
    }
}

double LegacyAngle(char code) {
    switch (code) {
        case 'R': return 0.0;
        case 'U': return 90.0;
        case 'L': return 180.0;
        case 'D': return 270.0;
        case 'E': return 45.0;
        case 'Q': return 135.0;
        case 'Z': return 225.0;
        case 'C': return 315.0;
        case 'H': return 22.5;
        case 'J': return 67.5;
        case 'T': return 112.5;
        case 'G': return 157.5;
        case 'M': return 202.5;
        case 'B': return 247.5;
        case 'F': return 292.5;
        case 'N': return 337.5;
        case '!': return 999.0;
        default: return 0.0;
    }
}

}

void RebuildPositions(Level& level) {
    if (level.tiles.empty()) level.tiles.emplace_back();
    level.tiles[0].position = Vector2{0.0f, 0.0f};
    for (std::size_t i = 1; i < level.tiles.size(); ++i) {
        const Tile& previous = level.tiles[i - 1];
        if (previous.angle == 999.0) {
            level.tiles[i].position = previous.position;
            continue;
        }
        const double radians = previous.angle * Pi / 180.0;
        level.tiles[i].position = Vector2{
            previous.position.x + static_cast<float>(std::cos(radians) * TileSpacing),
            previous.position.y - static_cast<float>(std::sin(radians) * TileSpacing)};
    }
}

Level MakeDefaultLevel() {
    Level level;
    const std::array<double, 16> angles{
        0, 90, 45, 180, 270, 135, 0, 225, 90, 315, 180, 45, 270, 135, 0, 999};
    for (double angle : angles) {
        Tile tile;
        tile.angle = angle;
        level.tiles.push_back(tile);
    }
    RebuildPositions(level);
    return level;
}

bool LoadLevelFile(const std::filesystem::path& path, Level& output, std::string& error) {
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("Unable to open chart file.");
        std::ostringstream contents;
        contents << file.rdbuf();
        const Json root = Json::parse(SanitizeTrailingCommas(contents.str()));
        Level level;
        level.directory = path.parent_path();
        const Json settings = root.value("settings", Json::object());
        level.songFilename = settings.value("songFilename", std::string{});
        level.bpm = std::max(1.0, settings.value("bpm", 120.0));
        level.offsetMs = settings.value("offset", 0.0);
        level.pitch = std::clamp(settings.value("pitch", 1.0), 0.25, 4.0);
        level.countdownTicks = std::clamp(settings.value("countdownTicks", 4), 1, 16);
        level.trackColor = ParseHexColor(settings.value("trackColor", Json{}), level.trackColor);
        level.secondaryTrackColor = ParseHexColor(settings.value("secondaryTrackColor", Json{}), level.secondaryTrackColor);
        level.backgroundColor = ParseHexColor(settings.value("backgroundColor", Json{}), level.backgroundColor);

        if (root.contains("angleData") && root["angleData"].is_array()) {
            for (const Json& value : root["angleData"]) {
                Tile tile;
                tile.angle = value.is_number() ? value.get<double>() : 0.0;
                level.tiles.push_back(tile);
            }
        } else if (root.contains("pathData") && root["pathData"].is_string()) {
            for (char code : root["pathData"].get<std::string>()) {
                if (std::isspace(static_cast<unsigned char>(code))) continue;
                Tile tile;
                tile.angle = LegacyAngle(code);
                level.tiles.push_back(tile);
            }
        }
        if (level.tiles.empty()) level.tiles.emplace_back();

        if (root.contains("actions") && root["actions"].is_array()) {
            for (const Json& action : root["actions"]) {
                if (!action.is_object()) continue;
                const int floor = std::clamp(action.value("floor", 0), 0,
                    static_cast<int>(level.tiles.size()) - 1);
                Tile& tile = level.tiles[static_cast<std::size_t>(floor)];
                const std::string name = action.value("eventType", std::string{});
                if (name == "Twirl") tile.twirl = true;
                else if (name == "Checkpoint") tile.checkpoint = true;
                else if (name == "SetSpeed") {
                    const std::string type = action.value("speedType", std::string("Bpm"));
                    if (type == "Multiplier") tile.multiplier = action.value("bpmMultiplier", 1.0);
                    else tile.bpm = action.value("beatsPerMinute", level.bpm);
                } else if (name == "SetHitsound") {
                    tile.hitsound = action.value("hitsound", std::string{});
                } else if (name == "Hold") {
                    tile.holdBeats = std::clamp(action.value("duration", action.value("beats", 1.0)), 0.25, 16.0);
                }
            }
        }
        RebuildPositions(level);
        output = std::move(level);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

Json BuildLevelJson(const Level& level) {
    Json angles = Json::array();
    Json actions = Json::array();
    for (std::size_t i = 0; i < level.tiles.size(); ++i) {
        const Tile& tile = level.tiles[i];
        angles.push_back(tile.angle);
        if (tile.twirl) actions.push_back({{"floor", i}, {"eventType", "Twirl"}});
        if (tile.checkpoint) actions.push_back({{"floor", i}, {"eventType", "Checkpoint"}});
        if (tile.bpm) actions.push_back({{"floor", i}, {"eventType", "SetSpeed"},
            {"speedType", "Bpm"}, {"beatsPerMinute", *tile.bpm}});
        if (tile.multiplier) actions.push_back({{"floor", i}, {"eventType", "SetSpeed"},
            {"speedType", "Multiplier"}, {"bpmMultiplier", *tile.multiplier}});
        if (!tile.hitsound.empty()) actions.push_back({{"floor", i},
            {"eventType", "SetHitsound"}, {"hitsound", tile.hitsound}});
        if (tile.holdBeats) actions.push_back({{"floor", i},
            {"eventType", "Hold"}, {"duration", *tile.holdBeats}});
    }
    std::ostringstream track;
    track << '#' << std::uppercase << std::hex << std::setfill('0')
          << std::setw(2) << static_cast<int>(level.trackColor.r)
          << std::setw(2) << static_cast<int>(level.trackColor.g)
          << std::setw(2) << static_cast<int>(level.trackColor.b);
    std::ostringstream secondary;
    secondary << '#' << std::uppercase << std::hex << std::setfill('0')
              << std::setw(2) << static_cast<int>(level.secondaryTrackColor.r)
              << std::setw(2) << static_cast<int>(level.secondaryTrackColor.g)
              << std::setw(2) << static_cast<int>(level.secondaryTrackColor.b);
    std::ostringstream background;
    background << '#' << std::uppercase << std::hex << std::setfill('0')
               << std::setw(2) << static_cast<int>(level.backgroundColor.r)
               << std::setw(2) << static_cast<int>(level.backgroundColor.g)
               << std::setw(2) << static_cast<int>(level.backgroundColor.b);
    return Json{
        {"angleData", angles},
        {"settings", {{"songFilename", level.songFilename}, {"bpm", level.bpm},
            {"offset", level.offsetMs}, {"pitch", level.pitch},
            {"countdownTicks", level.countdownTicks}, {"trackColor", track.str()},
            {"secondaryTrackColor", secondary.str()}, {"backgroundColor", background.str()}}},
        {"actions", actions}};
}

}