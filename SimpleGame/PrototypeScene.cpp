#include "stdafx.h"
#include "Prototype.h"
#include <algorithm>

void Prototype::ClearNpcTarget()
{
    auto& player = level_.Player();
    player.npcAttackTarget = 0;
    player.npcAttackTargetLife = 0;
    player.npcAttackRequested = false;
}

void Prototype::SelectNpcAt(Point screen)
{
    if (townPickerOpen_)
    {
        for (size_t town = 0; town < townHitRegions_.size(); ++town)
        {
            const auto& region = townHitRegions_[town];
            if (screen.x >= region.x && screen.x <= region.x + region.width && screen.y >= region.y
                && screen.y <= region.y + region.height)
            {
                if (level_.TeleportToTown(int(town), world_, StreamRadius()))
                {
                    DismissTownPicker();
                    camera_ = level_.Player().WorldPosition();
                    modelVisuals_.clear();
                    target_ = {};
                    hacking_ = {};
                    Notify(std::string(Society::TownName(int(town))) + " / 순간이동 완료");
                }
                else
                {
                    Notify("도시 안에서 이동 가능한 위치를 찾지 못했습니다");
                }
                break;
            }
        }
        return;
    }
    if (paused_ || level_.Player().stats.Dead() || screen.x < 0 || screen.y < 0
        || screen.x >= r_.Width() || screen.y >= r_.Height())
    {
        return;
    }
    for (const auto& region : hudHitRegions_)
    {
        if (screen.x >= region.x && screen.x <= region.x + region.width && screen.y >= region.y
            && screen.y <= region.y + region.height)
        {
            return;
        }
    }
    const auto& scene = level_.Scene();
    const NpcActor* selected = nullptr;
    double selectedDepth = 0;
    for (const auto& npc : scene.Actors<NpcActor>())
    {
        if (!scene.IsActive(npc.Id()) || !scene.IsVisible(npc.Id()) || npc.health <= 0)
        {
            continue;
        }
        const auto position = npc.WorldPosition();
        const auto feet = Project(position.x, position.y);
        const double depth = ActorDepth(npc);
        if (screen.x >= feet.x - 18 * zoom_ && screen.x <= feet.x + 18 * zoom_
            && screen.y >= feet.y - 52 * zoom_ && screen.y <= feet.y + 4 * zoom_
            && (!selected || depth > selectedDepth))
        {
            selected = &npc;
            selectedDepth = depth;
        }
    }
    // Match the building silhouettes used by the isometric renderer, so hidden NPCs
    // cannot be selected through a foreground roof or wall.
    if (selected)
    {
        auto inside = [&](const std::array<Point, 4>& polygon)
        {
            bool positive = false, negative = false;
            for (size_t i = 0; i < polygon.size(); ++i)
            {
                const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
                const float cross = (b.x - a.x) * (screen.y - a.y) - (b.y - a.y) * (screen.x - a.x);
                positive = positive || cross > 0;
                negative = negative || cross < 0;
            }
            return !(positive && negative);
        };
        for (const auto& building : scene.Actors<BuildingActor>())
        {
            if (!scene.IsActive(building.Id()) || !scene.IsVisible(building.Id())
                || ActorDepth(building) <= selectedDepth)
            {
                continue;
            }
            const auto b = building.Geometry();
            const auto a = Project(b.x, b.y, b.height);
            const auto c = Project(b.x + b.width, b.y, b.height);
            const auto d = Project(b.x + b.width, b.y + b.depth, b.height);
            const auto e = Project(b.x, b.y + b.depth, b.height);
            const auto f = Project(b.x + b.width, b.y);
            const auto g = Project(b.x + b.width, b.y + b.depth);
            const auto h = Project(b.x, b.y + b.depth);
            if (inside({a, c, d, e}) || inside({c, f, g, d}) || inside({e, d, g, h}))
            {
                selected = nullptr;
                break;
            }
        }
    }
    ClearNpcTarget();
    if (selected)
    {
        auto& player = level_.Player();
        player.npcAttackTarget = selected->Id();
        player.npcAttackTargetLife = selected->combatLife;
        Notify(selected->Name() + " 공격 지정 / 사거리·시야 확보 시 발사 / 우클릭 취소");
    }
}

bool Prototype::DismissTownPicker()
{
    if (!townPickerOpen_)
    {
        return false;
    }
    townPickerOpen_ = false;
    townHitRegions_.clear();
    ReleaseKeys();
    return true;
}

void Prototype::BindActorRenderers()
{
    actorRenderer_.Register<ModelActor>(
        [this](const ModelActor& actor)
        {
            DrawModelActor(actor);
        });
    actorRenderer_.Register<HouseActor>(
        [this](const HouseActor& house)
        {
            DrawHouse(house);
        });
    actorRenderer_.Register<NpcActor>(
        [this](const NpcActor& npc)
        {
            DrawNpc(npc);
        });
    actorRenderer_.Register<TownActor>(
        [this](const TownActor& town)
        {
            DrawTown(town);
        });
    actorRenderer_.Register<GroundActor>(
        [this](const GroundActor& actor)
        {
            Ground(actor);
        });
    actorRenderer_.Register<BuildingActor>(
        [this](const BuildingActor& actor)
        {
            DrawBuilding(actor.Geometry(), actor.key);
        });
    actorRenderer_.Register<DeviceActor>(
        [this](const DeviceActor& actor)
        {
            DrawDevice(actor.Description());
        });
    actorRenderer_.Register<TrafficActor>(
        [this](const TrafficActor& actor)
        {
            DrawTraffic(actor);
        });
    actorRenderer_.Register<PlayerActor>(
        [this](const PlayerActor& actor)
        {
            DrawPlayer(actor);
        });
    actorRenderer_.Register<SmartphoneActor>(
        [this](const SmartphoneActor& actor)
        {
            DrawSmartphone(actor);
        });
    actorRenderer_.Register<EnemyActor>(
        [this](const EnemyActor& actor)
        {
            DrawEnemyActor(actor);
        });
    actorRenderer_.Register<ProjectileActor>(
        [this](const ProjectileActor& actor)
        {
            DrawProjectileActor(actor);
        });
    actorRenderer_.Register<LootActor>(
        [this](const LootActor& actor)
        {
            DrawLootActor(actor);
        });
    actorRenderer_.Register<PulseActor>(
        [this](const PulseActor& actor)
        {
            DrawPulse(actor);
        });
    actorRenderer_.Register<CombatNumberActor>(
        [this](const CombatNumberActor& actor)
        {
            DrawCombatNumber(actor);
        });
    actorRenderer_.depth = [this](const Actor& actor)
    {
        return ActorDepth(actor);
    };
    actorRenderer_.inView = [this](const Actor& actor)
    {
        return ActorInView(actor);
    };
}

bool Prototype::ActorInView(const Actor& actor) const
{
    if (dynamic_cast<const GroupActor*>(&actor))
    {
        return false;
    }
    if (dynamic_cast<const PresentationActor*>(&actor) || dynamic_cast<const ModelActor*>(&actor))
    {
        return true;
    }
    const auto position = actor.WorldPosition();
    double x = position.x, y = position.y, width = 0, depth = 0;
    float height = 0;
    if (const auto* building = dynamic_cast<const BuildingActor*>(&actor))
    {
        width = building->shape.width;
        depth = building->shape.depth;
        height = building->shape.height + 60;
    }
    else if (dynamic_cast<const GroundActor*>(&actor))
    {
        width = depth = World::ChunkSize;
    }
    else if (dynamic_cast<const TownActor*>(&actor))
    {
        x -= 700;
        y -= 700;
        width = depth = 1400;
    }
    else
    {
        const auto p = Project(x, y);
        const float margin = 200 * zoom_;
        return p.x >= -margin && p.x <= r_.Width() + margin && p.y >= -margin
               && p.y <= r_.Height() + margin;
    }
    const float left = Project(x, y + depth).x;
    const float right = Project(x + width, y).x;
    const float top = Project(x, y, height).y;
    const float bottom = Project(x + width, y + depth).y;
    return right >= -40 && left <= r_.Width() + 40 && bottom >= -40 && top <= r_.Height() + 40;
}

void Prototype::EnsurePresentationActors()
{
    auto& scene = level_.Scene();
    if (!scene.Actors<PresentationRootActor>().empty())
    {
        return;
    }
    const auto root = scene.Spawn<PresentationRootActor>(0).Id();
    scene.Spawn<PresentationActor>(root,
                                   RenderLayer::GroundEffect,
                                   [this]
                                   {
                                       DrawLevelGround();
                                   });
    scene.Spawn<PresentationActor>(root,
                                   RenderLayer::Marker,
                                   [this]
                                   {
                                       DrawMarkers();
                                   });
    scene.Spawn<PresentationActor>(root,
                                   RenderLayer::Hud,
                                   [this]
                                   {
                                       Hud();
                                   });
}

void Prototype::PrepareDepthBuildings()
{
    const CpuProfileScope profile(CpuMetric::DepthPrepare);
    // Snapshot once per Draw: actor transforms and visibility may change between frames.
    // Store values, not actor pointers that could outlive scene destruction.
    for (auto& entry : depthBuildings_)
    {
        entry.second.clear();
    }
    const auto& scene = level_.Scene();
    for (const auto& actor : scene.Actors<BuildingActor>())
    {
        if (!actor.active || !actor.visible || !ActorInView(actor) || !scene.IsActive(actor.Id())
            || !scene.IsVisible(actor.Id()))
        {
            continue;
        }
        const auto geometry = actor.Geometry();
        const DepthBuilding building{geometry, actor.Depth()};
        // Include both front-edge correction strips, including neighboring chunks.
        const auto first = world_.KeyAt({geometry.x - 8, geometry.y - 8});
        const auto last =
            world_.KeyAt({geometry.x + geometry.width + 55, geometry.y + geometry.depth + 55});
        for (auto y = first.y; y <= last.y; ++y)
        {
            for (auto x = first.x; x <= last.x; ++x)
            {
                depthBuildings_[{x, y}].push_back(building);
            }
        }
    }
    for (auto it = depthBuildings_.begin(); it != depthBuildings_.end();)
    {
        if (it->second.empty())
        {
            it = depthBuildings_.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

double Prototype::ActorDepth(const Actor& actor) const
{
    double depth = actor.Depth();
    if (actor.renderLayer != RenderLayer::World || dynamic_cast<const BuildingActor*>(&actor))
    {
        return depth;
    }
    const auto point = actor.WorldPosition();
    const auto bucket = depthBuildings_.find(world_.KeyAt(point));
    if (bucket == depthBuildings_.end())
    {
        return depth;
    }
    for (const auto& building : bucket->second)
    {
        const auto& b = building.geometry;
        const bool south = point.y >= b.y + b.depth && point.y < b.y + b.depth + 55
                           && point.x >= b.x - 8 && point.x <= b.x + b.width + 8;
        const bool east = point.x >= b.x + b.width && point.x < b.x + b.width + 55
                          && point.y >= b.y - 8 && point.y <= b.y + b.depth + 8;
        if (south || east)
        {
            depth = std::max(depth, building.depth + 1);
        }
    }
    return depth;
}

void Prototype::DrawTraffic(const TrafficActor& actor)
{
    const auto p = actor.WorldPosition();
    auto quad = [&](double x, double y, double width, double depth, Color color)
    {
        r_.Quad(Project(x, y),
                Project(x + width, y),
                Project(x + width, y + depth),
                Project(x, y + depth),
                color);
    };
    quad(p.x, p.y, 24, 39, Color(.17f, .25f, .33f));
    quad(p.x + 2, p.y + 7, 20, 12, Color(.27f, .49f, .58f));
    r_.Line(Project(p.x, p.y + 39),
            Project(p.x + 24, p.y + 39),
            2,
            Color(.82f, .9f, .94f).Emissive(4));
    r_.Line(Project(p.x, p.y), Project(p.x + 24, p.y), 2, Color(.97f, .26f, .59f).Emissive(3));
}
