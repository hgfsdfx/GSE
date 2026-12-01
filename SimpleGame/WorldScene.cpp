#include "stdafx.h"
#include "ProfileMetrics.h"
#include "World.h"
#include "SceneGraph.h"
#include "WorldActors.h"
#include <cmath>
#include <algorithm>

World::WalkabilitySnapshot World::CaptureWalkability() const
{
    const CpuProfileScope profile(CpuMetric::NavigationSnapshot);
    WalkabilitySnapshot snapshot;
    for (const auto& entry : chunks_)
    {
        auto& buildings = snapshot.chunks_[entry.first];
        if (!scene_)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const auto owner = chunks_.find({entry.first.x + dx, entry.first.y + dy});
                    if (owner != chunks_.end())
                    {
                        const double x = entry.first.x * ChunkSize;
                        const double y = entry.first.y * ChunkSize;
                        for (const auto& b : owner->second.buildings)
                        {
                            if (b.x + b.width + 8 >= x && b.x - 8 <= x + ChunkSize
                                && b.y + b.depth + 8 >= y && b.y - 8 <= y + ChunkSize)
                            {
                                buildings.push_back(b);
                            }
                        }
                    }
                }
            }
            continue;
        }
        const auto bucket = colliders_.find(entry.first);
        if (bucket == colliders_.end())
        {
            continue;
        }
        buildings.reserve(bucket->second.size());
        for (auto id : bucket->second)
        {
            const auto actor = dynamic_cast<const BuildingActor*>(scene_->Find(id));
            if (actor && scene_->IsActive(id))
            {
                buildings.push_back(actor->Geometry());
            }
        }
    }
    return snapshot;
}

bool World::WalkabilitySnapshot::CanWalk(WorldPoint point) const
{
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > CoordinateLimit
        || std::abs(point.y) > CoordinateLimit)
    {
        return false;
    }
    const ChunkKey key{static_cast<int64_t>(std::floor(point.x / ChunkSize)),
                       static_cast<int64_t>(std::floor(point.y / ChunkSize))};
    const auto chunk = chunks_.find(key);
    if (chunk == chunks_.end())
    {
        return false;
    }
    for (const auto& b : chunk->second)
    {
        if (point.x > b.x - 8 && point.x < b.x + b.width + 8 && point.y > b.y - 8
            && point.y < b.y + b.depth + 8)
        {
            return false;
        }
    }
    return true;
}

bool World::WalkabilitySnapshot::ClearPath(WorldPoint from, WorldPoint to) const
{
    const int64_t left = int64_t(std::floor(std::min(from.x, to.x) / ChunkSize));
    const int64_t right = int64_t(std::floor(std::max(from.x, to.x) / ChunkSize));
    const int64_t top = int64_t(std::floor(std::min(from.y, to.y) / ChunkSize));
    const int64_t bottom = int64_t(std::floor(std::max(from.y, to.y) / ChunkSize));
    for (auto y = top; y <= bottom; ++y)
    {
        for (auto x = left; x <= right; ++x)
        {
            const auto bucket = chunks_.find({x, y});
            if (bucket == chunks_.end())
            {
                return false;
            }
            for (const auto& b : bucket->second)
            {
                double enter = 0, leave = 1;
                const double start[] = {from.x, from.y}, delta[] = {to.x - from.x, to.y - from.y};
                const double low[] = {b.x - 8, b.y - 8};
                const double high[] = {b.x + b.width + 8, b.y + b.depth + 8};
                bool intersects = true;
                for (int axis = 0; axis < 2; ++axis)
                {
                    if (std::abs(delta[axis]) < .00001)
                    {
                        if (start[axis] <= low[axis] || start[axis] >= high[axis])
                        {
                            intersects = false;
                            break;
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
                    if (enter >= leave)
                    {
                        intersects = false;
                        break;
                    }
                }
                if (intersects)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

void World::BindScene(SceneGraph* scene)
{
    if (scene_ == scene)
    {
        return;
    }
    for (auto& entry : chunks_)
    {
        if (scene_)
        {
            scene_->Destroy(entry.second.actorRoot);
        }
        entry.second.actorRoot = 0;
        entry.second.buildingActors.clear();
        entry.second.deviceActors.clear();
    }
    scene_ = scene;
    if (scene_)
    {
        for (auto& entry : chunks_)
        {
            SpawnChunkActors(entry.second);
        }
    }
    RefreshColliders();
}

void World::SpawnChunkActors(Chunk& chunk)
{
    // Capture descriptors before actor-backed device lookup becomes active.
    const auto devices = Devices(chunk.key);
    auto& root = scene_->Spawn<ChunkActor>(0, chunk.key);
    chunk.actorRoot = root.Id();
    scene_->Spawn<GroundActor>(root.Id(), chunk.key);
    for (const auto& building : chunk.buildings)
    {
        chunk.buildingActors.push_back(
            scene_->Spawn<BuildingActor>(root.Id(), building, chunk.key).Id());
    }
    for (const auto& device : devices)
    {
        chunk.deviceActors.push_back(scene_->Spawn<DeviceActor>(root.Id(), device).Id());
    }
}

void World::RefreshColliders()
{
    const CpuProfileScope profile(CpuMetric::CollisionRefresh);
    std::vector<std::pair<uint64_t, Building>> geometry;
    if (scene_)
    {
        geometry.reserve(scene_->Count<BuildingActor>());
        for (const auto& actor : scene_->Actors<BuildingActor>())
        {
            if (scene_->IsActive(actor.Id()))
            {
                geometry.push_back({actor.Id(), actor.Geometry()});
            }
        }
    }
    bool changed = geometry.size() != colliderGeometry_.size();
    for (size_t i = 0; !changed && i < geometry.size(); ++i)
    {
        const auto& a = geometry[i].second;
        const auto& b = colliderGeometry_[i].second;
        changed = geometry[i].first != colliderGeometry_[i].first || a.x != b.x || a.y != b.y
                  || a.width != b.width || a.depth != b.depth || a.height != b.height;
    }
    if (!changed)
    {
        return;
    }
    colliderGeometry_ = std::move(geometry);
    ++collisionRevision_;
    colliders_.clear();
    for (const auto& entry : colliderGeometry_)
    {
        const auto& geometry = entry.second;
        const auto first = KeyAt({geometry.x - 8, geometry.y - 8});
        const auto last = KeyAt({geometry.x + geometry.width + 8, geometry.y + geometry.depth + 8});
        for (auto y = first.y; y <= last.y; ++y)
        {
            for (auto x = first.x; x <= last.x; ++x)
            {
                colliders_[{x, y}].push_back(entry.first);
            }
        }
    }
}
