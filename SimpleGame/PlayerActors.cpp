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

PlayerActor::PlayerActor()
{
    updatePhase = UpdatePhase::Player;
}

void PlayerActor::Update(float dt, ActorUpdateContext& context)
{
    stats.invulnerability_ = std::max(0.f, stats.invulnerability_ - dt);
    stats.fireTimer_ = std::max(0.f, stats.fireTimer_ - dt);
    if (npcAttackTarget)
    {
        const auto* target = dynamic_cast<NpcActor*>(context.scene.Find(npcAttackTarget));
        if (stats.Dead() || !target || !context.scene.IsActive(npcAttackTarget)
            || target->health <= 0 || target->combatLife != npcAttackTargetLife)
        {
            npcAttackTarget = 0;
            npcAttackTargetLife = 0;
        }
    }
    const double length = std::hypot(input.x, input.y);
    if (length <= 0 || stats.Dead())
    {
        return;
    }
    const double x = input.x / length, y = input.y / length;
    const double speed = stats.MovementSpeed() * (running ? 1.53 : 1.0);
    auto position = WorldPosition();
    const WorldPoint target{position.x + (x + y) * .70710678 * speed * dt,
                            position.y + (y - x) * .70710678 * speed * dt};
    context.navigation.MoveActor(position,
                                 target,
                                 float(Distance(position, target)),
                                 context.world);
    SetWorldPosition(position);
}

SmartphoneActor::SmartphoneActor()
{
    updatePhase = UpdatePhase::Weapon;
}

void SmartphoneActor::Update(float, ActorUpdateContext& context)
{
    auto owner = dynamic_cast<PlayerActor*>(context.scene.Find(Parent()));
    if (!owner)
    {
        return;
    }
    auto& stats = owner->stats;
    if (stats.fireTimer_ > 0 || stats.Dead())
    {
        return;
    }
    if (owner->npcAttackTarget)
    {
        context.society.AttackNpc(context, false);
        return;
    }
    if (owner->npcAttackRequested)
    {
        context.society.Command('h', context);
        return;
    }
    // An NPC attacking the player is a valid defensive target even with PK disabled.
    if (context.society.AttackNpc(context, false))
    {
        return;
    }
    const auto position = WorldPosition();
    const EnemyActor* closest = nullptr;
    double distance = stats.Range();
    for (const auto& enemy : context.scene.Actors<EnemyActor>())
    {
        const double candidate = Distance(position, enemy.WorldPosition());
        if (context.scene.IsActive(enemy.Id()) && enemy.health > 0 && enemy.spawnGrace <= 0
            && candidate <= distance
            && context.navigation.ClearPath(context.world, position, enemy.WorldPosition()))
        {
            closest = &enemy;
            distance = candidate;
        }
    }
    if (closest)
    {
        context.scene.SpawnAt<ProjectileActor>(context.events.GameplayRoot(),
                                               position,
                                               Direction(position, closest->WorldPosition()),
                                               closest->persistentId,
                                               stats.Damage(),
                                               stats.Range(),
                                               false);
        stats.fireTimer_ = stats.FireInterval();
    }
}
