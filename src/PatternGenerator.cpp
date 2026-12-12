#include "PatternGenerator.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace orbit {

BeatGrid GenerateBeatGrid(const std::vector<double>& detectedBeatTimes,
    double durationSeconds, double fallbackBpm, ChartDensity density) {
    BeatGrid result;
    if (detectedBeatTimes.size() < 2) {
        const double interval = 60.0 / std::clamp(fallbackBpm, 30.0, 400.0);
        const double end = std::max(durationSeconds, interval * 4.0);
        for (double time = 0.0; time <= end; time += interval) result.times.push_back(time);
    } else {
        result.times.reserve(detectedBeatTimes.size() * (density == ChartDensity::Beats ? 1 : 2));
        for (std::size_t i = 0; i + 1 < detectedBeatTimes.size(); ++i) {
            result.times.push_back(detectedBeatTimes[i]);
            const bool subdivide = density == ChartDensity::EighthNotes ||
                (density == ChartDensity::Mixed && i % 2 == 1);
            if (subdivide) result.times.push_back((detectedBeatTimes[i] + detectedBeatTimes[i + 1]) * 0.5);
        }
        result.times.push_back(detectedBeatTimes.back());
    }
    if (result.times.size() < 2) result.times = {0.0, 60.0 / std::clamp(fallbackBpm, 30.0, 400.0)};

    result.bpms.reserve(result.times.size());
    for (std::size_t i = 0; i < result.times.size(); ++i) {
        const double interval = i + 1 < result.times.size()
            ? result.times[i + 1] - result.times[i]
            : result.times[i] - result.times[i - 1];
        result.bpms.push_back(std::clamp(60.0 / std::max(0.08, interval), 30.0, 400.0));
    }

    std::vector<double> sortedBpms = result.bpms;
    const std::size_t middle = sortedBpms.size() / 2;
    std::nth_element(sortedBpms.begin(), sortedBpms.begin() + static_cast<std::ptrdiff_t>(middle), sortedBpms.end());
    result.medianBpm = sortedBpms[middle];
    return result;
}

}