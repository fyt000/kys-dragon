#pragma once
#include "kys_map_geometry.h"
#include <array>
#include <cstdint>
#include <vector>

namespace kysppc
{
// Click walking uses the same four directions as StepAction. A shortest
// route into a tile can have several final headings. Keep the best cost
// for each so the next straight step can break a tie further down the path.
class WalkPath
{
public:
    template <class Passable> void plan(TPosition start, TPosition target, int size, bool approach, Passable passable)
    {
        steps.clear();
        finish = -1;
        expected = start;
        // Clear only the previous search footprint, even on the world map.
        for (const auto& node : queue) index[node.x][node.y] = 0;
        queue.clear();
        if (size <= 0 || size > world::side || start.x < 0 || start.y < 0 || start.x >= size || start.y >= size
            || target.x < 0 || target.y < 0 || target.x >= size || target.y >= size)
            return;
        queue.push_back({ start.x, start.y, 0 });
        index[start.x][start.y] = 1;
        for (auto& arrival : queue.front().arrival) arrival.turns = 0;

        for (size_t i = 0; i < queue.size(); ++i)
        {
            const auto here = queue[i];
            if (here.x == target.x && here.y == target.y)
            {
                // All predecessors at the previous distance have now run.
                int heading = 1;
                for (int d : { 0, 3, 2 })
                    if (here.arrival[d].turns < here.arrival[heading].turns) heading = d;
                auto node = here;
                while (node.distance > 0)
                {
                    // Face a door or NPC from next door, never step onto it.
                    if (approach && node.distance == here.distance)
                        finish = heading;
                    else
                        steps.push_back(heading);
                    const int previous = node.arrival[heading].previous;
                    node = queue[index[node.x - facing::offsets[heading].x][node.y - facing::offsets[heading].y] - 1];
                    heading = previous;
                }
                return;
            }
            for (int d : { 2, 3, 0, 1 })
            {
                const int x = here.x + facing::offsets[d].x, y = here.y + facing::offsets[d].y;
                if (x < 0 || x >= size || y < 0 || y >= size) continue;
                auto& id = index[x][y];
                if (id && queue[id - 1].distance != here.distance + 1) continue;
                if (!(approach && x == target.x && y == target.y) && !passable(here.x, here.y, x, y)) continue;
                if (!id)
                {
                    // Bound the search as before, but finish relaxing all
                    // equal-distance edges of the tiles already discovered.
                    if (queue.size() >= maxNodes) continue;
                    queue.push_back({ x, y, here.distance + 1 });
                    id = static_cast<uint16_t>(queue.size());
                }
                auto& arrival = queue[id - 1].arrival[d];
                for (int previous : { 1, 0, 3, 2 })
                {
                    const int turns = here.arrival[previous].turns + (previous != d);
                    if (turns < arrival.turns) arrival = { turns, previous };
                }
            }
        }
    }

    bool empty() const { return steps.empty(); }

    int finishDirection() const { return finish; }

    int next(int x, int y)
    {
        if (empty() || x != expected.x || y != expected.y) return -1;
        const int d = steps.back();
        steps.pop_back();
        expected.x += facing::offsets[d].x;
        expected.y += facing::offsets[d].y;
        return d;
    }

private:
    static constexpr int maxNodes = 4097;

    struct Arrival
    {
        int turns = maxNodes, previous = -1;
    };

    struct Node
    {
        int x, y, distance;
        std::array<Arrival, facing::count> arrival{ };
    };

    uint16_t index[world::side][world::side]{ };
    std::vector<Node> queue;
    std::vector<int> steps;
    TPosition expected;
    int finish = -1;
};
}
