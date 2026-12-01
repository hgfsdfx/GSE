#include "stdafx.h"
#include "ProfileMetrics.h"
#include "World.h"
#include "SceneGraph.h"
#include "WorldActors.h"
#include "Society.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <string>
#include <utility>
#include <Windows.h>

uint64_t World::Hash(uint64_t v)
{
    v ^= v >> 30;
    v *= 0xbf58476d1ce4e5b9ULL;
    v ^= v >> 27;
    v *= 0x94d049bb133111ebULL;
    return v ^ (v >> 31);
}

ChunkKey World::KeyAt(WorldPoint p) const
{
    return {static_cast<int64_t>(std::floor(p.x / ChunkSize)),
            static_cast<int64_t>(std::floor(p.y / ChunkSize))};
}

namespace
{
    constexpr double StreetSpacing = 960, LotSpacing = 230;

    uint64_t DistrictHash(ChunkKey cell, uint64_t seed)
    {
        return World::Hash(seed ^ World::Hash(uint64_t(cell.x))
                           ^ (World::Hash(uint64_t(cell.y)) << 1));
    }

    ChunkKey StreetCell(WorldPoint p)
    {
        return {int64_t(std::floor(p.x / StreetSpacing)), int64_t(std::floor(p.y / StreetSpacing))};
    }

    double PointDistance(WorldPoint a, WorldPoint b)
    {
        return std::hypot(a.x - b.x, a.y - b.y);
    }

    double SegmentDistance(WorldPoint p, WorldPoint a, WorldPoint b)
    {
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double length = dx * dx + dy * dy;
        const double t = length > .001
                             ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0)
                             : 0;
        return PointDistance(p, {a.x + dx * t, a.y + dy * t});
    }

    WorldPoint StreetNode(ChunkKey cell, uint64_t seed)
    {
        for (int town = 0; town < Society::TownCount; ++town)
        {
            const auto center = Society::TownCenter(town);
            if (StreetCell(center) == cell)
            {
                return center;
            }
        }
        const auto h = DistrictHash(cell, seed);
        WorldPoint p{cell.x * StreetSpacing + 240 + double(h % 480),
                     cell.y * StreetSpacing + 240 + double((h >> 16) % 480)};
        for (int town = 0; town < Society::TownCount; ++town)
        {
            const auto center = Society::TownCenter(town);
            const double distance = PointDistance(p, center);
            if (distance < 850)
            {
                p = {center.x + (p.x - center.x) * 850 / distance,
                     center.y + (p.y - center.y) * 850 / distance};
            }
        }
        return p;
    }

    WorldPoint TownPort(WorldPoint node, WorldPoint away)
    {
        for (int town = 0; town < Society::TownCount; ++town)
        {
            if (PointDistance(node, Society::TownCenter(town)) < 1)
            {
                const double dx = away.x - node.x, dy = away.y - node.y;
                if (std::abs(dx) > std::abs(dy))
                {
                    return {node.x + (dx < 0 ? -620 : 620), node.y};
                }
                return {node.x, node.y + (dy < 0 ? -620 : 620)};
            }
        }
        return node;
    }

    std::vector<WorldPoint> StreetEdge(ChunkKey first, ChunkKey last, uint64_t seed)
    {
        const bool reversed = last < first;
        if (reversed)
        {
            std::swap(first, last);
        }
        const auto a = StreetNode(first, seed), b = StreetNode(last, seed);
        const auto start = TownPort(a, b), end = TownPort(b, a);
        std::vector<WorldPoint> path{a};
        if (PointDistance(a, start) > 1)
        {
            path.push_back(start);
        }
        bool detour = false;
        for (int town = 0; town < Society::TownCount; ++town)
        {
            const auto center = Society::TownCenter(town);
            if (PointDistance(a, center) < 1 || PointDistance(b, center) < 1
                || SegmentDistance(center, start, end) >= 700)
            {
                continue;
            }
            const double angle = std::atan2(start.y - center.y, start.x - center.x);
            const double endAngle = std::atan2(end.y - center.y, end.x - center.x);
            const double turn = std::remainder(endAngle - angle, 6.283185307179586);
            const int steps = std::max(1, int(std::ceil(std::abs(turn) / .35)));
            for (int i = 0; i <= steps; ++i)
            {
                const double theta = angle + turn * i / steps;
                path.push_back(
                    {center.x + std::cos(theta) * 900, center.y + std::sin(theta) * 900});
            }
            detour = true;
            break;
        }
        if (!detour)
        {
            const double dx = end.x - start.x, dy = end.y - start.y;
            const double length = std::max(1.0, std::hypot(dx, dy));
            const auto h = DistrictHash(first, seed) ^ DistrictHash(last, seed);
            const double bend = double(h % 181) - 90;
            const WorldPoint control{(start.x + end.x) * .5 - dy / length * bend,
                                     (start.y + end.y) * .5 + dx / length * bend};
            for (int i = 1; i < 6; ++i)
            {
                const double t = i / 6.0, u = 1 - t;
                path.push_back({u * u * start.x + 2 * u * t * control.x + t * t * end.x,
                                u * u * start.y + 2 * u * t * control.y + t * t * end.y});
            }
        }
        path.push_back(end);
        if (PointDistance(end, b) > 1)
        {
            path.push_back(b);
        }
        if (reversed)
        {
            std::reverse(path.begin(), path.end());
        }
        return path;
    }

    bool Intersects(const Building& b, const RoadSegment& road)
    {
        const double margin = road.width * .5 + 24;
        double enter = 0, leave = 1;
        const double start[] = {road.from.x, road.from.y};
        const double delta[] = {road.to.x - road.from.x, road.to.y - road.from.y};
        const double low[] = {b.x - margin, b.y - margin};
        const double high[] = {b.x + b.width + margin, b.y + b.depth + margin};
        for (int axis = 0; axis < 2; ++axis)
        {
            if (std::abs(delta[axis]) < .001)
            {
                if (start[axis] < low[axis] || start[axis] > high[axis])
                {
                    return false;
                }
                continue;
            }
            double first = (low[axis] - start[axis]) / delta[axis];
            double last = (high[axis] - start[axis]) / delta[axis];
            if (first > last)
            {
                std::swap(first, last);
            }
            enter = std::max(enter, first);
            leave = std::min(leave, last);
            if (enter > leave)
            {
                return false;
            }
        }
        return true;
    }

    bool LotsOverlap(const Building& a, const Building& b, double gap)
    {
        return a.x < b.x + b.width + gap && a.x + a.width + gap > b.x && a.y < b.y + b.depth + gap
               && a.y + a.depth + gap > b.y;
    }

    Building StreetLot(ChunkKey cell, uint64_t seed)
    {
        const auto h = DistrictHash(cell, seed);
        const float width = float(80 + h % 5 * 20), depth = float(72 + (h >> 8) % 5 * 20);
        return {cell.x * LotSpacing + 115 + double((h >> 32) % 144) - 72 - width * .5
                    + World::BuildingOffsetX,
                cell.y * LotSpacing + 115 + double((h >> 48) % 144) - 72 - depth * .5
                    + World::BuildingOffsetY,
                width,
                depth,
                float(70 + (h >> 16) % 6 * 24),
                unsigned((h >> 24) % 5),
                false};
    }
} // namespace

std::vector<RoadSegment> World::Roads(ChunkKey key) const
{
    const double left = key.x * ChunkSize - 220, top = key.y * ChunkSize - 220;
    const double right = left + ChunkSize + 440, bottom = top + ChunkSize + 440;
    std::vector<RoadSegment> roads;
    auto edge = [&](ChunkKey from, ChunkKey to, float width, bool arterial)
    {
        const auto path = StreetEdge(from, to, generationSeed_);
        for (size_t i = 1; i < path.size(); ++i)
        {
            const auto a = path[i - 1], b = path[i];
            if (std::max(a.x, b.x) + width < left || std::min(a.x, b.x) - width > right
                || std::max(a.y, b.y) + width < top || std::min(a.y, b.y) - width > bottom
                || PointDistance(a, b) < .01)
            {
                continue;
            }
            roads.push_back({a, b, width, arterial});
        }
    };
    for (int64_t row = int64_t(std::floor(top / StreetSpacing)) - 2;
         row <= int64_t(std::floor(bottom / StreetSpacing)) + 2;
         ++row)
    {
        for (int64_t col = int64_t(std::floor(left / StreetSpacing)) - 2;
             col <= int64_t(std::floor(right / StreetSpacing)) + 2;
             ++col)
        {
            edge({col, row}, {col + 1, row}, 78, true);
            edge({col, row}, {col, row + 1}, 64, true);
            if (DistrictHash({col, row}, generationSeed_) % 4 == 0)
            {
                edge({col, row}, {col + 1, row + 1}, 44, false);
            }
        }
    }
    return roads;
}

std::vector<WorldPoint> World::RoadRoute(WorldPoint from, WorldPoint goal) const
{
    auto nearest = [&](WorldPoint point)
    {
        const auto center = StreetCell(point);
        auto best = center;
        double distance = std::numeric_limits<double>::max();
        for (int y = -1; y <= 1; ++y)
        {
            for (int x = -1; x <= 1; ++x)
            {
                const ChunkKey candidate{center.x + x, center.y + y};
                const double next = PointDistance(point, StreetNode(candidate, generationSeed_));
                if (next < distance)
                {
                    best = candidate;
                    distance = next;
                }
            }
        }
        return best;
    };
    auto cell = nearest(from);
    const auto target = nearest(goal);
    if (cell == target)
    {
        return {goal};
    }
    std::vector<WorldPoint> route{StreetNode(cell, generationSeed_)};
    for (int steps = 0; !(cell == target) && steps < 128; ++steps)
    {
        auto next = cell;
        if (std::abs(target.x - cell.x) > std::abs(target.y - cell.y))
        {
            next.x += target.x > cell.x ? 1 : -1;
        }
        else
        {
            next.y += target.y > cell.y ? 1 : -1;
        }
        const auto edge = StreetEdge(cell, next, generationSeed_);
        route.insert(route.end(), edge.begin() + 1, edge.end());
        cell = next;
    }
    route.push_back(goal);
    return route;
}

Chunk World::Generate(ChunkKey key) const
{
    Chunk chunk;
    chunk.key = key;
    const auto roads = Roads(key);
    const double x = key.x * ChunkSize, y = key.y * ChunkSize;
    const Building arena{ChunkSize, ChunkSize, float(ChunkSize), float(ChunkSize), 0, 0, false};
    // Lots belong to global jittered samples, not to a rectangular plot in each chunk.
    // The anchor only selects the owner for streaming; footprints may cross boundaries.
    for (int64_t row = int64_t(std::floor((y - 200) / LotSpacing));
         row <= int64_t(std::floor((y + ChunkSize + 200) / LotSpacing));
         ++row)
    {
        for (int64_t col = int64_t(std::floor((x - 200) / LotSpacing));
             col <= int64_t(std::floor((x + ChunkSize + 200) / LotSpacing));
             ++col)
        {
            const ChunkKey cell{col, row};
            const auto h = DistrictHash(cell, generationSeed_);
            auto building = StreetLot(cell, generationSeed_);
            if (!(KeyAt({building.x, building.y}) == key) || h % 7 == 0
                || (levelOne_ && LotsOverlap(building, arena, 24)))
            {
                continue;
            }
            bool blocked = false;
            for (const auto& road : roads)
            {
                blocked = blocked || Intersects(building, road);
            }
            // Stable neighbor priority avoids overlaps across chunk ownership boundaries.
            for (int dy = -1; dy <= 1 && !blocked; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const ChunkKey neighbor{col + dx, row + dy};
                    const auto priority = DistrictHash(neighbor, generationSeed_);
                    if ((priority < h || (priority == h && neighbor < cell)) && priority % 7 != 0
                        && LotsOverlap(building, StreetLot(neighbor, generationSeed_), 44))
                    {
                        blocked = true;
                        break;
                    }
                }
            }
            for (int dy = -1; dy <= 1 && !blocked; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    for (const auto& device : Devices({key.x + dx, key.y + dy}))
                    {
                        const double px =
                            std::clamp(device.position.x, building.x, building.x + building.width);
                        const double py =
                            std::clamp(device.position.y, building.y, building.y + building.depth);
                        blocked =
                            blocked
                            || std::hypot(px - device.position.x, py - device.position.y) < 60;
                    }
                }
            }
            for (int town = 0; levelOne_ && town < Society::TownCount && !blocked; ++town)
            {
                const auto center = Society::TownCenter(town);
                const double px =
                    std::clamp(center.x, building.x - 8, building.x + building.width + 8);
                const double py =
                    std::clamp(center.y, building.y - 8, building.y + building.depth + 8);
                blocked =
                    std::hypot(px - center.x, py - center.y) <= Society::TownBuildingClearRadius;
            }
            if (!blocked)
            {
                building.hackable = chunk.buildings.empty();
                chunk.buildings.push_back(building);
            }
        }
    }
    return chunk;
}

bool World::FindWalkableNear(WorldPoint& point, double radius) const
{
    if (CanWalk(point))
    {
        return true;
    }
    const auto original = point;
    for (double distance = 16; distance <= radius; distance += 16)
    {
        const int samples = std::max(12, int(std::ceil(distance * 6.283185307 / 16)));
        for (int i = 0; i < samples; ++i)
        {
            const double angle = i * 6.283185307 / samples;
            const WorldPoint candidate{original.x + std::cos(angle) * distance,
                                       original.y + std::sin(angle) * distance};
            if (CanWalk(candidate))
            {
                point = candidate;
                return true;
            }
        }
    }
    return false;
}

void World::Stream(WorldPoint player, int radius)
{
    const CpuProfileScope profile(CpuMetric::WorldStream);
    const ChunkKey center = KeyAt(player);
    bool addedChunks = false;
    bool removedChunks = false;
    for (auto it = chunks_.begin(); it != chunks_.end();)
    {
        if (std::abs(it->first.x - center.x) > radius || std::abs(it->first.y - center.y) > radius)
        {
            if (scene_)
            {
                scene_->Destroy(it->second.actorRoot);
            }
            it = chunks_.erase(it);
            removedChunks = true;
        }
        else
        {
            ++it;
        }
    }
    for (int y = -radius; y <= radius; ++y)
    {
        for (int x = -radius; x <= radius; ++x)
        {
            const ChunkKey key{center.x + x, center.y + y};
            if (chunks_.find(key) == chunks_.end())
            {
                auto inserted = chunks_.emplace(key, Generate(key));
                addedChunks = true;
                if (scene_)
                {
                    SpawnChunkActors(inserted.first->second);
                }
            }
        }
    }
    if (addedChunks || removedChunks)
    {
        ++collisionRevision_;
    }
    RefreshColliders();
    if (scene_ && addedChunks)
    {
        // Distant NPCs travel without streamed collision data. Reconcile them once
        // when the player brings their district into the active world.
        for (auto& npc : scene_->Actors<NpcActor>())
        {
            auto position = npc.WorldPosition();
            if (scene_->IsActive(npc.Id()) && chunks_.count(KeyAt(position)) && !CanWalk(position)
                && FindWalkableNear(position))
            {
                npc.SetWorldPosition(position);
                npc.localRoute.clear();
                npc.localRouteStep = 0;
                npc.localRouteRetry = 0;
            }
        }
    }
}

const ChunkChanges& World::Changes(const ChunkKey& key) const
{
    static const ChunkChanges untouched;
    const auto it = changes_.find(key);
    return it == changes_.end() ? untouched : it->second;
}

bool World::HasOutage(const ChunkKey& key) const
{
    if (key.x == 0 && key.y == 0)
    {
        return true;
    }
    if (levelOne_ && key.x >= 0 && key.x < 3 && key.y >= 0 && key.y < 3)
    {
        return false;
    }
    return Hash(Hash(static_cast<uint64_t>(key.x)) ^ (Hash(static_cast<uint64_t>(key.y)) << 1)
                ^ Seed)
               % 7
           == 0;
}

bool World::Powered(const ChunkKey& key) const
{
    return !HasOutage(key) || Changes(key).eventSolved;
}

bool World::CanWalk(WorldPoint point) const
{
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > CoordinateLimit
        || std::abs(point.y) > CoordinateLimit)
    {
        return false;
    }
    const auto it = chunks_.find(KeyAt(point));
    if (it == chunks_.end())
    {
        return false;
    }
    if (scene_)
    {
        const auto bucket = colliders_.find(KeyAt(point));
        if (bucket != colliders_.end())
        {
            for (auto id : bucket->second)
            {
                const auto building = dynamic_cast<const BuildingActor*>(scene_->Find(id));
                if (building && scene_->IsActive(id) && building->Contains(point))
                {
                    return false;
                }
            }
        }
        return true;
    }
    const auto center = it->first;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const auto owner = chunks_.find({center.x + dx, center.y + dy});
            if (owner == chunks_.end())
            {
                continue;
            }
            for (const auto& b : owner->second.buildings)
            {
                if (point.x > b.x - 8 && point.x < b.x + b.width + 8 && point.y > b.y - 8
                    && point.y < b.y + b.depth + 8)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

std::vector<Device> World::Devices(const ChunkKey& key) const
{
    const auto chunk = chunks_.find(key);
    if (scene_ && chunk != chunks_.end() && chunk->second.actorRoot)
    {
        std::vector<Device> result;
        for (auto id : chunk->second.deviceActors)
        {
            const auto actor = dynamic_cast<const DeviceActor*>(scene_->Find(id));
            if (actor && scene_->IsActive(id))
            {
                result.push_back(actor->Description());
            }
        }
        return result;
    }
    const double x = key.x * ChunkSize, y = key.y * ChunkSize;
    if (levelOne_ && key == ChunkKey{1, 1})
    {
        return {{key, DeviceType::BossJammer, {x + 320, y + 555}}};
    }
    std::vector<Device> result{{key, DeviceType::Power, {x + 116, y + 118}},
                               {key, DeviceType::Camera, {x + 346, y + 153}},
                               {key, DeviceType::Building, {x + 235, y + 324}}};
    if (levelOne_ && key == ChunkKey{0, 1})
    {
        result.push_back({key, DeviceType::CombatRelay, {x + 116, y + 250}});
    }
    return result;
}

Device World::NearestDevice(WorldPoint point, bool bossJammerAvailable) const
{
    Device best;
    best.distance = HackRange;
    const auto first = KeyAt({point.x - HackRange, point.y - HackRange});
    const auto last = KeyAt({point.x + HackRange, point.y + HackRange});
    for (auto x = first.x; x <= last.x; ++x)
    {
        for (auto y = first.y; y <= last.y; ++y)
        {
            const ChunkKey key{x, y};
            if (chunks_.count(key) == 0)
            {
                continue;
            }
            for (auto device : Devices(key))
            {
                if (device.type == DeviceType::BossJammer && !bossJammerAvailable)
                {
                    continue;
                }
                device.distance =
                    std::hypot(device.position.x - point.x, device.position.y - point.y);
                if (device.distance < best.distance)
                {
                    best = device;
                    best.valid = true;
                }
            }
        }
    }
    return best;
}

bool World::CameraReporting(const Device& device) const
{
    return device.type == DeviceType::Camera && Powered(device.key)
           && !Changes(device.key).cameraOff;
}

bool World::CameraDetects(WorldPoint point) const
{
    const auto key = KeyAt(point);
    if (!Powered(key) || Changes(key).cameraOff)
    {
        return false;
    }
    for (const auto& device : Devices(key))
    {
        if (CameraReporting(device)
            && std::hypot(device.position.x - point.x, device.position.y - point.y) < CameraRange)
        {
            return true;
        }
    }
    return false;
}

int World::Credits() const
{
    int64_t credits = 0;
    for (const auto& entry : changes_)
    {
        credits += (entry.second.eventSolved ? 150 : 0) + (entry.second.dataTaken ? 75 : 0);
    }
    return static_cast<int>(std::min<int64_t>(credits, std::numeric_limits<int>::max()));
}

bool World::Save(const std::filesystem::path& path, WorldPoint player) const
{
    // Never write a save larger than this version of the loader can read.
    if (changes_.size() > 1000000)
    {
        return false;
    }
    auto temp = path;
    temp += L".tmp";
    std::ofstream file(temp, std::ios::trunc);
    if (!file)
    {
        return false;
    }
    file << "GSE_NIGHT_CITY 2 " << Seed << '\n'
         << std::setprecision(17) << player.x << ' ' << player.y << '\n'
         << changes_.size() << '\n';
    for (const auto& entry : changes_)
    {
        file << entry.first.x << ' ' << entry.first.y << ' ' << entry.second.lightsOff << ' '
             << entry.second.cameraOff << ' ' << entry.second.eventSolved << ' '
             << entry.second.dataTaken << '\n';
    }
    file.flush();
    if (!file)
    {
        return false;
    }
    file.close();
    if (file.fail())
    {
        return false;
    }
    return MoveFileExW(temp.c_str(),
                       path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)
           != 0;
}

bool World::Load(const std::filesystem::path& path, WorldPoint& player)
{
    std::ifstream file(path);
    if (!file)
    {
        std::error_code error;
        saveWarning_ = std::filesystem::exists(path, error) || bool(error);
        return false;
    }
    saveWarning_ = true;
    std::string header;
    int version = 0;
    uint64_t seed = 0;
    size_t count = 0;
    WorldPoint loaded;
    if (!(file >> header >> version >> seed >> loaded.x >> loaded.y >> count)
        || header != "GSE_NIGHT_CITY" || (version != 1 && version != 2) || seed != Seed
        || count > 1000000 || !std::isfinite(loaded.x) || !std::isfinite(loaded.y)
        || std::abs(loaded.x) > CoordinateLimit || std::abs(loaded.y) > CoordinateLimit)
    {
        return false;
    }
    std::map<ChunkKey, ChunkChanges> parsed;
    for (size_t i = 0; i < count; ++i)
    {
        ChunkKey key;
        int lights, camera, event, data;
        if (!(file >> key.x >> key.y >> lights >> camera >> event >> data) || key.x < -1562500000LL
            || key.x > 1562500000LL || key.y < -1562500000LL || key.y > 1562500000LL || lights < 0
            || lights > 1 || camera < 0 || camera > 1 || event < 0 || event > 1 || data < 0
            || data > 1 || parsed.count(key))
        {
            return false;
        }
        parsed[key] = {lights != 0, camera != 0, event != 0, data != 0};
    }
    file >> std::ws;
    if (!file.eof())
    {
        return false;
    }
    changes_ = std::move(parsed);
    player = loaded;
    saveWarning_ = false;
    return true;
}

void World::ConfigureLevelOne(uint64_t seed)
{
    if (scene_)
    {
        for (const auto& entry : chunks_)
        {
            scene_->Destroy(entry.second.actorRoot);
        }
    }
    colliders_.clear();
    colliderGeometry_.clear();
    ++collisionRevision_;
    generationSeed_ = seed;
    levelOne_ = true;
    chunks_.clear();
    changes_.clear();
}

bool World::WriteChanges(std::ostream& stream) const
{
    if (changes_.size() > 1000000)
    {
        return false;
    }
    stream << changes_.size() << '\n';
    for (const auto& entry : changes_)
    {
        stream << entry.first.x << ' ' << entry.first.y << ' ' << entry.second.lightsOff << ' '
               << entry.second.cameraOff << ' ' << entry.second.eventSolved << ' '
               << entry.second.dataTaken << '\n';
    }
    return bool(stream);
}

bool World::ReadChanges(std::istream& stream)
{
    size_t count = 0;
    if (!(stream >> count) || count > 1000000)
    {
        return false;
    }
    std::map<ChunkKey, ChunkChanges> parsed;
    for (size_t i = 0; i < count; ++i)
    {
        ChunkKey key;
        int lights = 0, camera = 0, event = 0, data = 0;
        if (!(stream >> key.x >> key.y >> lights >> camera >> event >> data)
            || key.x < -1562500000LL || key.x > 1562500000LL || key.y < -1562500000LL
            || key.y > 1562500000LL || lights < 0 || lights > 1 || camera < 0 || camera > 1
            || event < 0 || event > 1 || data < 0 || data > 1 || parsed.count(key))
        {
            return false;
        }
        parsed[key] = {lights != 0, camera != 0, event != 0, data != 0};
    }
    changes_ = std::move(parsed);
    return true;
}
