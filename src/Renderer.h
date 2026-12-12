#pragma once

#include <raylib.h>

namespace orbit {

class Renderer {
public:
    static void DrawBackgroundGrid(int width, int height);
    static void DrawUiText(Font font, bool fontLoaded, const char* text, int x, int y, float size, Color color);
    static int MeasureUiText(Font font, bool fontLoaded, const char* text, float size);
};

}