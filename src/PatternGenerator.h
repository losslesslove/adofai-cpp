#pragma once

#include <vector>

namespace orbit {

enum class ChartDensity { Beats, EighthNotes, Mixed };

struct BeatGrid {
    std::vector<double> times;
    std::vector<double> bpms;
    double medianBpm = 120.0;
};

BeatGrid GenerateBeatGrid(const std::vector<double>& detectedBeatTimes,
    double durationSeconds, double fallbackBpm, ChartDensity density);

}