#pragma once

#include <raylib.h>

#include <vector>

namespace orbit {

class Editor {
public:
    static bool IsGameplayKey(int key);
    static void DrawWaveformTimeline(Rectangle timeline, const std::vector<float>& waveform,
        const std::vector<double>& beatTimes, double songDurationSeconds, int draggedBeatIndex,
        Font font, bool fontLoaded);
    static void DrawButton(Font font, bool fontLoaded, int x, int y, const char* text, bool active);
};

}