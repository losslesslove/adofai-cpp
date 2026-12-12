#include "Renderer.h"

#include <algorithm>
#include <cmath>

namespace orbit {

void Renderer::DrawBackgroundGrid(int width, int height) {
    const Color grid{255, 255, 255, 11};
    const int spacing = 48;
    const int offset = static_cast<int>(std::fmod(GetTime() * 4.0, spacing));
    for (int x = -spacing + offset; x < width; x += spacing) DrawLine(x, 0, x, height, grid);
    for (int y = -spacing + offset; y < height; y += spacing) DrawLine(0, y, width, y, grid);
    DrawCircleGradient(width / 2, height / 2, std::min(width, height) * 0.58f,
        Color{40, 77, 68, 34}, Color{13, 20, 27, 0});
}

void Renderer::DrawUiText(Font font, bool fontLoaded, const char* text, int x, int y, float size, Color color) {
    if (fontLoaded) DrawTextEx(font, text, Vector2{static_cast<float>(x), static_cast<float>(y)}, size, 0.4f, color);
    else DrawText(text, x, y, std::max(1, static_cast<int>(size)), color);
}

int Renderer::MeasureUiText(Font font, bool fontLoaded, const char* text, float size) {
    if (fontLoaded) return static_cast<int>(MeasureTextEx(font, text, size, 0.4f).x);
    return MeasureText(text, std::max(1, static_cast<int>(size)));
}

}