#include "stdafx.h"
#include "GameplayActors.h"
#include "SceneGraph.h"
#include "NavigationGrid.h"
#include "GameMath.h"
#include "Society.h"
#include <algorithm>
#include <cmath>
using GameMath::Direction;
using GameMath::Distance;

EnemyActor::EnemyActor()
{
    updatePhase = UpdatePhase::Enemy;
}

float EnemyActor::DamageTaken(float damage) const
{
    return kind == EnemyKind::Armored && droneHackRemaining > 0 ? damage * 1.25f : damage;
}

void EnemyActor::Update(float dt, ActorUpdateContext& context)
{
    const bool invading = raidTown >= 0;
    if (!invading && Society::InTownSafeZone(WorldPosition(), 24))
    {
        // Remove legacy saved enemies inside a town without granting combat rewards.
        Destroy();
        return;
    }
    hitFlash = std::max(0.f, hitFlash - dt);
    spawnGrace = std::max(0.f, spawnGrace - dt);
    const bool jammed = jammerRemaining > 0;
    const bool disabled = kind == EnemyKind::Scout && droneHackRemaining > 0;
    jammerRemaining = std::max(0.f, jammerRemaining - dt);
    jammerCooldown = std::max(0.f, jammerCooldown - dt);
    droneHackRemaining = std::max(0.f, droneHackRemaining - dt);
    if (jammed && jammerRemaining <= 0)
    {
        attackTimer = std::max(attackTimer, 1.f);
        pulseTimer = std::max(pulseTimer, 2.f);
    }
    if (health <= 0 || spawnGrace > 0 || disabled)
    {
        return;
    }
    const auto player = context.player.WorldPosition();
    auto position = WorldPosition();
    auto moveOutsideTown = [&](WorldPoint goal, float distance)
    {
        auto next = position;
        context.navigation.MoveActor(next, goal, distance, context.world);
        if (invading || !Society::BlocksMonsterTravel(position, next, 24))
        {
            position = next;
        }
    };
    if (invading && Distance(position, Society::TownCenter(raidTown)) > 1100)
    {
        npcThreat = 0;
        moveOutsideTown(Society::TownCenter(raidTown), 65.f * dt);
        SetWorldPosition(position);
        return;
    }
    if (kind != EnemyKind::Boss)
    {
        npcScanTimer = std::max(0.f, npcScanTimer - dt);
        auto npc = dynamic_cast<NpcActor*>(context.scene.Find(npcThreat));
        if (!npc || npc->health <= 0 || !context.scene.IsActive(npc->Id())
            || (!invading && Society::InTownSafeZone(npc->WorldPosition()))
            || Distance(position, npc->WorldPosition()) >= 450)
        {
            npc = nullptr;
            npcThreat = 0;
        }
        if (!npc && npcScanTimer <= 0)
        {
            // Stagger proactive scans; damage retaliation still sets npcThreat immediately.
            npcScanTimer = .25f + float(persistentId % 5) * .02f;
            // Retaliation keeps priority; otherwise engage the nearest visible target.
            const double playerDistance = Distance(position, player);
            const bool seesPlayer =
                !context.player.stats.Dead() && (invading || !Society::InTownSafeZone(player))
                && playerDistance < 450
                && (invading || !Society::BlocksMonsterTravel(position, player, 24))
                && context.navigation.ClearPath(context.world, position, player);
            double nearest = seesPlayer ? playerDistance : 450.0;
            for (auto& candidate : context.scene.Actors<NpcActor>())
            {
                const auto target = candidate.WorldPosition();
                const double distance = Distance(position, target);
                if (candidate.health <= 0 || !context.scene.IsActive(candidate.Id())
                    || distance >= nearest || (!invading && Society::InTownSafeZone(target))
                    || (!invading && Society::BlocksMonsterTravel(position, target, 24))
                    || !context.navigation.ClearPath(context.world, position, target))
                {
                    continue;
                }
                npc = &candidate;
                nearest = distance;
            }
            if (npc)
            {
                npcThreat = npc->Id();
            }
        }
        if (npc)
        {
            moveOutsideTown(npc->WorldPosition(), 65.f * dt);
            attackTimer -= dt;
            if (Distance(position, npc->WorldPosition()) < 24 && attackTimer <= 0
                && (invading || !Society::BlocksMonsterTravel(position, npc->WorldPosition()))
                && context.navigation.ClearPath(context.world, position, npc->WorldPosition()))
            {
                npc->health = std::max(0.f, npc->health - 10);
                npc->flash = .15f;
                attackTimer = 1;
                if (npc->health <= 0)
                {
                    context.society.NpcDefeated(*npc, context);
                }
            }
            SetWorldPosition(position);
            return;
        }
    }
    if (invading
        && (context.player.stats.Dead() || Distance(position, player) > 450
            || Society::InTownSafeZone(player) == false))
    {
        if (!npcThreat)
        {
            moveOutsideTown(Society::TownCenter(raidTown), 65.f * dt);
            SetWorldPosition(position);
            return;
        }
    }
    if (context.player.stats.Dead() || (!invading && Society::InTownSafeZone(player)))
    {
        return;
    }
    if (kind == EnemyKind::Boss)
    {
        const bool enraged = health < maxHealth * .5f;
        const WorldPoint goal{std::clamp(player.x, arenaMinimum.x, arenaMaximum.x),
                              std::clamp(player.y, arenaMinimum.y, arenaMaximum.y)};
        if (Distance(position, player) > 170)
        {
            moveOutsideTown(goal, (enraged ? 66.f : 48.f) * dt);
        }
        if (!jammed)
        {
            attackTimer -= dt;
            pulseTimer -= dt;
        }
        if (!jammed && attackTimer <= 0 && Distance(position, player) < 650
            && context.navigation.ClearPath(context.world, position, player))
        {
            const double angle = std::atan2(player.y - position.y, player.x - position.x);
            const int spread = enraged ? 3 : 2;
            for (int i = -spread; i <= spread; ++i)
            {
                const double a = angle + i * .20;
                context.scene.SpawnAt<ProjectileActor>(context.events.GameplayRoot(),
                                                       position,
                                                       WorldPoint{std::cos(a), std::sin(a)},
                                                       0,
                                                       enraged ? 16.f : 12.f,
                                                       520.f,
                                                       true);
            }
            attackTimer = enraged ? 2.1f : 3.1f;
        }
        if (!jammed && pulseTimer <= 0 && Distance(position, player) < 480)
        {
            context.scene.SpawnAt<PulseActor>(context.events.GameplayRoot(),
                                              player,
                                              1.3f,
                                              enraged ? 120.f : 100.f);
            pulseTimer = enraged ? 4.8f : 7.f;
        }
        if (Distance(position, player) < 37)
        {
            context.events.Hurt(20, player);
        }
    }
    else
    {
        const auto goal = context.navigation.FollowFlow(position, player, context.world);
        moveOutsideTown(goal, (kind == EnemyKind::Armored ? 48.f : 75.f) * dt);
        if (Distance(position, player) < 21)
        {
            context.events.Hurt(kind == EnemyKind::Armored ? 14.f : 9.f, player);
        }
    }
    SetWorldPosition(position);
}
