#include "Editor.h"

#include "Renderer.h"

#include <algorithm>
#include <cmath>

namespace orbit {
namespace {

const Color Mint{124, 255, 201, 255};
const Color Gold{255, 202, 103, 255};
const Color RoadEdge{79, 209, 197, 255};
const Color Panel{20, 30, 37, 245};

}

bool Editor::IsGameplayKey(int key) {
    return key != KEY_ESCAPE && key != KEY_TAB && !(key >= KEY_F1 && key <= KEY_F12);
}

void Editor::DrawWaveformTimeline(Rectangle timeline, const std::vector<float>& waveform,
    const std::vector<double>& beatTimes, double songDurationSeconds, int draggedBeatIndex,
    Font font, bool fontLoaded) {
    DrawRectangleRec(timeline, Color{11, 18, 24, 238});
    DrawRectangleLinesEx(timeline, 1.0f, Color{65, 98, 100, 255});
    const char* help = beatTimes.empty()
        ? "WAVEFORM / DROP A SONG TO ANALYZE"
        : "WAVEFORM / DRAG A BEAT MARKER  /  B ADDS ANCHOR";
    Renderer::DrawUiText(font, fontLoaded, help, static_cast<int>(timeline.x + 9.0f),
        static_cast<int>(timeline.y + 4.0f), 11.0f, Color{164, 193, 184, 255});
    const float centerY = timeline.y + 39.0f;
    DrawLine(static_cast<int>(timeline.x + 8.0f), static_cast<int>(centerY),
        static_cast<int>(timeline.x + timeline.width - 8.0f), static_cast<int>(centerY), Color{67, 91, 94, 255});
    if (!waveform.empty()) {
        const int plotLeft = static_cast<int>(timeline.x + 8.0f);
        const int plotWidth = std::max(1, static_cast<int>(timeline.width - 16.0f));
        for (int x = 0; x < plotWidth; ++x) {
            const std::size_t sampleIndex = std::min(waveform.size() - 1,
                static_cast<std::size_t>(x) * waveform.size() / static_cast<std::size_t>(plotWidth));
            const float amplitude = std::clamp(waveform[sampleIndex], 0.0f, 1.0f) * 15.0f;
            DrawLine(plotLeft + x, static_cast<int>(centerY), plotLeft + x,
                static_cast<int>(centerY - amplitude), Color{99, 213, 176, 175});
        }
    }
    if (songDurationSeconds <= 0.0) return;
    int lastMarkerX = -100;
    for (std::size_t i = 0; i < beatTimes.size(); ++i) {
        const int markerX = static_cast<int>(timeline.x +
            static_cast<float>(beatTimes[i] / songDurationSeconds) * timeline.width);
        if (markerX == lastMarkerX) continue;
        lastMarkerX = markerX;
        const Color marker = static_cast<int>(i) == draggedBeatIndex ? Gold :
            (i % 4 == 0 ? Mint : Color{122, 161, 160, 210});
        DrawLine(markerX, static_cast<int>(timeline.y + 20.0f), markerX,
            static_cast<int>(timeline.y + timeline.height - 4.0f), marker);
    }
}

void Editor::DrawButton(Font font, bool fontLoaded, int x, int y, const char* text, bool active) {
    DrawRectangle(x, y, 242, 34, active ? Color{45, 78, 66, 255} : Color{30, 44, 48, 255});
    DrawRectangleLines(x, y, 242, 34, active ? Color{103, 186, 148, 255} : Color{54, 75, 76, 255});
    Renderer::DrawUiText(font, fontLoaded, text, x + 11, y + 8, 14.0f, active ? Mint : RAYWHITE);
}

}