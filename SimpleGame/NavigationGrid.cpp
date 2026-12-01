#include "stdafx.h"
#include "ProfileMetrics.h"
#include "NavigationGrid.h"
#include "GameMath.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>
using GameMath::Direction;
using GameMath::Distance;

namespace
{
    template <class CollisionWorld>
    bool IsPathClear(const CollisionWorld& world, WorldPoint a, WorldPoint b)
    {
        const int steps = std::max(1, int(std::ceil(Distance(a, b) / 6)));
        for (int i = 0; i <= steps; ++i)
        {
            const double t = double(i) / steps;
            if (!world.CanWalk({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}))
            {
                return false;
            }
        }
        return true;
    }
} // namespace

int NavigationGrid::CellAt(WorldPoint point) const
{
    const double x = point.x - flowOrigin_.x;
    const double y = point.y - flowOrigin_.y;
    if (x < 0 || y < 0 || x >= DistrictSize || y >= DistrictSize)
    {
        return -1;
    }
    return int(y / CellSize) * GridSide + int(x / CellSize);
}

WorldPoint NavigationGrid::CellCenter(int cell) const
{
    return {flowOrigin_.x + (cell % GridSide + .5) * CellSize,
            flowOrigin_.y + (cell / GridSide + .5) * CellSize};
}

bool NavigationGrid::ClearPath(const World& world, WorldPoint a, WorldPoint b) const
{
    return IsPathClear(world, a, b);
}

void NavigationGrid::BuildFlow(const World& world, WorldPoint player)
{
    const CpuProfileScope profile(CpuMetric::Navigation);
    const CpuProfileScope buildProfile(CpuMetric::NavigationBuild);
    const WorldPoint origin{std::floor(player.x / CellSize) * CellSize - DistrictSize / 2,
                            std::floor(player.y / CellSize) * CellSize - DistrictSize / 2};
    if (!topologyReady_ || origin.x != flowOrigin_.x || origin.y != flowOrigin_.y
        || collisionRevision_ != world.CollisionRevision())
    {
        flowOrigin_ = origin;
        const auto collision = world.CaptureWalkability();
        edges_.fill(0);
        for (int cell = 0; cell < GridSide * GridSide; ++cell)
        {
            walkable_[cell] = collision.CanWalk(CellCenter(cell));
        }
        for (int cell = 0; cell < GridSide * GridSide; ++cell)
        {
            if (!walkable_[cell])
            {
                continue;
            }
            for (int direction = 0; direction < 2; ++direction)
            {
                const int next = cell + (direction == 0 ? 1 : GridSide);
                if ((direction == 0 && cell % GridSide == GridSide - 1)
                    || next >= GridSide * GridSide || !walkable_[next])
                {
                    continue;
                }
                if (collision.ClearPath(CellCenter(cell), CellCenter(next)))
                {
                    edges_[cell] |= uint8_t(1 << direction);
                    edges_[next] |= uint8_t(1 << (direction + 2));
                }
            }
        }
        topologyReady_ = true;
        collisionRevision_ = world.CollisionRevision();
    }
    distance_.fill(-1);
    int goal = -1;
    double closest = 90;
    const int playerCell = CellAt(player);
    for (int cell = 0; cell < GridSide * GridSide; ++cell)
    {
        if (!walkable_[cell]
            || (playerCell >= 0
                && (std::abs(cell % GridSide - playerCell % GridSide) > 3
                    || std::abs(cell / GridSide - playerCell / GridSide) > 3)))
        {
            continue;
        }
        const double distance = Distance(CellCenter(cell), player);
        if (distance < closest && ClearPath(world, CellCenter(cell), player))
        {
            goal = cell;
            closest = distance;
        }
    }
    if (goal < 0)
    {
        return;
    }
    std::array<int, GridSide * GridSide> queue;
    size_t tail = 1;
    queue[0] = goal;
    distance_[goal] = 0;
    const int offsets[] = {1, GridSide, -1, -GridSide};
    for (size_t head = 0; head < tail; ++head)
    {
        const int cell = queue[head];
        for (int direction = 0; direction < 4; ++direction)
        {
            if (!(edges_[cell] & (1 << direction)))
            {
                continue;
            }
            const int next = cell + offsets[direction];
            if (distance_[next] < 0)
            {
                distance_[next] = distance_[cell] + 1;
                queue[tail++] = next;
            }
        }
    }
}

WorldPoint NavigationGrid::FollowFlow(WorldPoint from, WorldPoint player, const World& world) const
{
    if (Distance(from, player) < 450 && ClearPath(world, from, player))
    {
        return player;
    }
    const int cell = CellAt(from);
    if (cell < 0)
    {
        return from;
    }
    int best = -1;
    int distance = std::numeric_limits<int>::max();
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const int nx = cell % GridSide + x, ny = cell / GridSide + y;
            if (nx < 0 || ny < 0 || nx >= GridSide || ny >= GridSide)
            {
                continue;
            }
            const int candidate = ny * GridSide + nx;
            if (distance_[candidate] >= 0 && distance_[candidate] < distance
                && ClearPath(world, from, CellCenter(candidate)))
            {
                distance = distance_[candidate];
                best = candidate;
            }
        }
    }
    return best >= 0 ? CellCenter(best) : from;
}

std::vector<WorldPoint> NavigationGrid::FindRoute(WorldPoint from,
                                                  WorldPoint goal,
                                                  const World& world) const
{
    if (Distance(from, goal) < 450 && ClearPath(world, from, goal))
    {
        return {goal};
    }
    if (!topologyReady_ || CellAt(from) < 0 || CellAt(goal) < 0)
    {
        return {};
    }
    if (!RouteSearchAvailable())
    {
        if (ProfilingEnabled)
        {
            ++CpuProfile.calls[size_t(CpuMetric::NavigationDeferred)];
        }
        return {};
    }
    --routeSearchesLeft_;
    const CpuProfileScope profile(CpuMetric::Navigation);
    const CpuProfileScope routeProfile(CpuMetric::NavigationRoute);
    auto entrance = [&](WorldPoint point)
    {
        const int cell = CellAt(point);
        if (cell < 0)
        {
            return -1;
        }
        int best = -1;
        double closest = 100;
        for (int y = std::max(0, cell / GridSide - 1);
             y <= std::min(GridSide - 1, cell / GridSide + 1);
             ++y)
        {
            for (int x = std::max(0, cell % GridSide - 1);
                 x <= std::min(GridSide - 1, cell % GridSide + 1);
                 ++x)
            {
                const int next = y * GridSide + x;
                const auto center = CellCenter(next);
                const double distance = Distance(point, center);
                if (walkable_[next] && distance < closest && ClearPath(world, point, center))
                {
                    best = next;
                    closest = distance;
                }
            }
        }
        return best;
    };
    const int start = entrance(from), end = entrance(goal);
    if (start < 0 || end < 0)
    {
        return {};
    }
    std::array<int, GridSide * GridSide> previous;
    std::array<int, GridSide * GridSide> queue;
    previous.fill(-1);
    previous[start] = start;
    size_t tail = 1;
    queue[0] = start;
    for (size_t head = 0; head < tail && previous[end] < 0; ++head)
    {
        const int cell = queue[head];
        const int offsets[] = {1, GridSide, -1, -GridSide};
        for (int direction = 0; direction < 4; ++direction)
        {
            if (!(edges_[cell] & (1 << direction)))
            {
                continue;
            }
            const int next = cell + offsets[direction];
            if (previous[next] < 0)
            {
                previous[next] = cell;
                queue[tail++] = next;
            }
        }
    }
    if (previous[end] < 0)
    {
        return {};
    }
    std::vector<WorldPoint> route{goal};
    for (int cell = end;; cell = previous[cell])
    {
        route.push_back(CellCenter(cell));
        if (cell == start)
        {
            break;
        }
    }
    std::reverse(route.begin(), route.end());
    return route;
}

void NavigationGrid::MoveActor(WorldPoint& point,
                               WorldPoint target,
                               float distance,
                               const World& world)
{
    const auto direction = Direction(point, target);
    distance = std::min(distance, float(Distance(point, target)));
    const int steps = std::max(1, int(std::ceil(distance / 4)));
    for (int i = 0; i < steps; ++i)
    {
        WorldPoint next{point.x + direction.x * distance / steps, point.y};
        if (world.CanWalk(next))
        {
            point = next;
        }
        next = {point.x, point.y + direction.y * distance / steps};
        if (world.CanWalk(next))
        {
            point = next;
        }
    }
}
