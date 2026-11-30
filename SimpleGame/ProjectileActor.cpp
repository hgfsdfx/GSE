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

ProjectileActor::ProjectileActor(WorldPoint directionValue,
                                 uint64_t target,
                                 float damageValue,
                                 float range,
                                 bool hostileValue)
    : direction(directionValue),
      targetId(target),
      damage(damageValue),
      distanceLeft(range),
      hostile(hostileValue)
{

    updatePhase = UpdatePhase::Projectile;
}

void ProjectileActor::Update(float dt, ActorUpdateContext& context)
{
    if (context.player.stats.Dead() && (!sourceNpc || hostile))
    {
        Destroy();
        return;
    }
    auto position = WorldPosition();
    NpcActor* source = nullptr;
    if (sourceNpc)
    {
        source = dynamic_cast<NpcActor*>(context.scene.Find(sourceNpc));
        if (!source || source->health <= 0 || !context.scene.IsActive(sourceNpc)
            || source->combatLife != sourceNpcLife)
        {
            Destroy();
            return;
        }
    }
    NpcActor* npc = nullptr;
    if (targetNpc)
    {
        npc = dynamic_cast<NpcActor*>(context.scene.Find(targetNpc));
        if (!npc || npc->health <= 0 || !context.scene.IsActive(targetNpc)
            || npc->combatLife != targetNpcLife)
        {
            Destroy();
            return;
        }
        direction = Direction(position, npc->WorldPosition());
    }
    else if (!hostile)
    {
        bool found = false;
        for (const auto& enemy : context.scene.Actors<EnemyActor>())
        {
            if (enemy.persistentId == targetId && enemy.health > 0
                && context.scene.IsActive(enemy.Id()))
            {
                direction = Direction(position, enemy.WorldPosition());
                found = true;
                break;
            }
        }
        if (source && !found)
        {
            Destroy();
            return;
        }
    }
    const float speed = source ? 360.f : (hostile ? 185.f : 620.f);
    const float travel = std::min(distanceLeft, speed * dt);
    const int steps = std::max(1, int(std::ceil(travel / 4)));
    for (int i = 0; i < steps && distanceLeft > 0 && !PendingDestroy(); ++i)
    {
        const auto previous = position;
        position.x += direction.x * travel / steps;
        position.y += direction.y * travel / steps;
        distanceLeft -= travel / steps;
        if (!context.world.CanWalk(position)
            || (hostile && !source && Society::BlocksMonsterTravel(previous, position)))
        {
            distanceLeft = 0;
            break;
        }
        if (hostile)
        {
            if (Distance(position, context.player.WorldPosition()) < 12)
            {
                if (source)
                {
                    context.society.HitPlayerByNpc(*source, damage, context);
                }
                else
                {
                    context.events.Hurt(damage, context.player.WorldPosition());
                }
                distanceLeft = 0;
            }
        }
        else if (npc)
        {
            if (Distance(position, npc->WorldPosition()) < 12)
            {
                context.society.HitNpcByPlayer(*npc, damage, defensiveNpcShot, context);
                distanceLeft = 0;
                break;
            }
        }
        else
        {
            for (auto& enemy : context.scene.Actors<EnemyActor>())
            {
                if (context.scene.IsActive(enemy.Id()) && enemy.health > 0 && enemy.spawnGrace <= 0
                    && (!source
                        || (enemy.persistentId == targetId && enemy.kind != EnemyKind::Boss))
                    && Distance(position, enemy.WorldPosition())
                           < (enemy.kind == EnemyKind::Boss ? 29 : 15))
                {
                    if (source)
                    {
                        context.society.HitMonsterByNpc(*source, enemy, damage, context);
                        distanceLeft = 0;
                        break;
                    }
                    const float appliedDamage = enemy.DamageTaken(damage);
                    enemy.health -= appliedDamage;
                    enemy.hitFlash = .12f;
                    context.scene.SpawnAt<CombatNumberActor>(context.events.GameplayRoot(),
                                                             enemy.WorldPosition(),
                                                             int(appliedDamage));
                    if (enemy.health <= 0)
                    {
                        context.events.EnemyDefeated(enemy);
                    }
                    distanceLeft = 0;
                    break;
                }
            }
        }
    }
    SetWorldPosition(position);
    if (distanceLeft <= .001f)
    {
        Destroy();
    }
}
