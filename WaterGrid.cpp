#include "WaterGrid.h"

#include <algorithm>

namespace DekiTerrain
{

int WaterGridLines(float from, float to, float fineFrom, float fineTo, int fineCells, float* out, int most)
{
    int count = 0;
    const auto add = [&](float at)
    {
        if (count < most && (count == 0 || at > out[count - 1]))
        {
            out[count++] = at;
        }
    };
    if (to <= from || most < 2)
    {
        return 0;
    }
    // No ground on the sheet: its cells even across it, as many.
    if (fineTo <= from || fineFrom >= to || fineTo <= fineFrom)
    {
        fineFrom = from;
        fineTo = to;
    }
    if (fineCells < 1)
    {
        add(from);
        add(to);
        return count;
    }
    const float step = (fineTo - fineFrom) / static_cast<float>(fineCells);
    // The fine lines on the sheet.
    const int first = std::max(0, static_cast<int>((from - fineFrom) / step));
    const int last = std::min(fineCells, static_cast<int>((to - fineFrom) / step + 1.0f));
    const float low = std::max(fineFrom + step * static_cast<float>(first), from);
    // Doubling down to the sheet's near edge, the nearest the ground first.
    // The last cell to an edge takes in what is left past it rather than
    // leave a sliver.
    float below[64];
    int belowCount = 0;
    float width = step;
    float at = low;
    while (at > from && belowCount < 64)
    {
        at -= width;
        if (at - from < width)
        {
            at = from;
        }
        below[belowCount++] = at;
        width *= 2.0f;
    }
    for (int i = belowCount - 1; i >= 0; --i)
    {
        add(below[i]);
    }
    for (int i = first; i <= last; ++i)
    {
        add(std::min(std::max(fineFrom + step * static_cast<float>(i), from), to));
    }
    // And up to the far edge.
    width = step;
    at = count > 0 ? out[count - 1] : from;
    while (at < to && count < most)
    {
        at = std::min(at + width, to);
        if (to - at < width)
        {
            at = to;
        }
        add(at);
        width *= 2.0f;
    }
    return count;
}

}  // namespace DekiTerrain
