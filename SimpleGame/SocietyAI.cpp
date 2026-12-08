#include "stdafx.h"
#include "Society.h"
#include "SceneGraph.h"
#include "NavigationGrid.h"
#include "GameMath.h"
#include "ProfileMetrics.h"
#include <algorithm>
#include <cmath>
using GameMath::Distance;

void Society::SetDestination(NpcActor& npc, WorldPoint point)
{
    npc.destination = point;
    npc.goalAssigned = true;
    npc.route = {point};
    npc.roadRoutePending = true;
    npc.routeStep = 0;
    npc.localRoute.clear();
    npc.localRouteStep = 0;
    npc.localRouteRetry = .02f * (npc.identity % 20);
    npc.work = 0;
}

bool Society::Travel(NpcActor& npc, float dt, ActorUpdateContext& context)
{
    npc.localRouteRetry = std::max(0.f, npc.localRouteRetry - dt);
    auto point = npc.WorldPosition();
    if (npc.againstPlayer)
    {
        const auto target = context.player.WorldPosition();
        const auto goal = context.navigation.FollowFlow(point, target, context.world);
        context.navigation.MoveActor(point, goal, 100.f * dt, context.world);
        npc.SetWorldPosition(point);
        return Distance(point, target) < 65;
    }
    if (npc.roadRoutePending)
    {
        // Local errands use navigation detours; inter-district travel follows the
        // same world-space network used by road rendering and building placement.
        npc.route = Distance(point, npc.destination) < 650
                        ? std::vector<WorldPoint>{npc.destination}
                        : context.world.RoadRoute(point, npc.destination);
        npc.routeStep = 0;
        npc.roadRoutePending = false;
    }
    while (npc.routeStep < int(npc.route.size()) && Distance(point, npc.route[npc.routeStep]) < 5)
    {
        ++npc.routeStep;
        npc.localRoute.clear();
        npc.localRouteStep = 0;
        npc.localRouteRetry = 0;
    }
    if (npc.routeStep >= int(npc.route.size()))
    {
        return true;
    }
    auto& waypoint = npc.route[npc.routeStep];
    if (context.world.Chunks().count(context.world.KeyAt(waypoint))
        && !context.world.CanWalk(waypoint))
    {
        if (!context.world.FindWalkableNear(waypoint))
        {
            return false;
        }
        if (npc.routeStep == int(npc.route.size()) - 1)
        {
            npc.destination = waypoint;
        }
        npc.localRoute.clear();
        npc.localRouteStep = 0;
        npc.localRouteRetry = 0;
    }
    auto goal = waypoint;
    if (context.world.Chunks().count(context.world.KeyAt(point))
        && context.world.Chunks().count(context.world.KeyAt(goal)))
    {
        if (npc.localRouteRetry <= 0)
        {
            if (context.navigation.ClearPath(context.world, point, goal))
            {
                npc.localRoute.clear();
                npc.localRouteStep = 0;
                npc.localRouteRetry = 1.5f + .03f * (npc.identity % 10);
            }
            else if (context.navigation.RouteSearchAvailable())
            {
                npc.localRoute = context.navigation.FindRoute(point, goal, context.world);
                npc.localRouteStep = 0;
                npc.localRouteRetry = 1.5f + .03f * (npc.identity % 10);
            }
            else
            {
                // Keep following the cached detour while waiting for a search slot.
                npc.localRouteRetry = .04f + .01f * (npc.identity % 7);
                if (ProfilingEnabled)
                {
                    ++CpuProfile.calls[size_t(CpuMetric::NavigationDeferred)];
                }
            }
        }
        while (npc.localRouteStep < npc.localRoute.size()
               && Distance(point, npc.localRoute[npc.localRouteStep]) < 5)
        {
            ++npc.localRouteStep;
        }
        if (npc.localRouteStep < npc.localRoute.size())
        {
            goal = npc.localRoute[npc.localRouteStep];
        }
    }
    const double distance = Distance(point, goal);
    if (distance < .001)
    {
        return false;
    }
    const double step = std::min(distance, (npc.job == NpcJob::Raider ? 100.0 : 78.0) * dt);
    WorldPoint next = point;
    const WorldPoint proposed{point.x + (goal.x - point.x) * step / distance,
                              point.y + (goal.y - point.y) * step / distance};
    const bool currentLoaded = context.world.Chunks().count(context.world.KeyAt(point)) != 0;
    const bool nextLoaded = context.world.Chunks().count(context.world.KeyAt(proposed)) != 0;
    // Outside loaded chunks, actors continue on the same reserved road network.
    // A loaded chunk always uses actual collision, so changed buildings cannot be crossed.
    if (!currentLoaded || !nextLoaded)
    {
        if (!nextLoaded || context.world.CanWalk(proposed))
        {
            next = proposed;
        }
    }
    else
    {
        context.navigation.MoveActor(next, goal, float(step), context.world);
    }
    npc.SetWorldPosition(next);
    return false;
}

bool Society::TryStartPlayerCombat(NpcActor& npc, ActorUpdateContext& context)
{
    if (npc.againstPlayer || npc.identity == 4 || context.player.stats.Dead()
        || npc.health < npc.MaxHealth() * .4f
        || Distance(npc.WorldPosition(), context.player.WorldPosition()) > PlayerPkDetectionRange)
    {
        return false;
    }
    const bool plunderer = npc.plunderWeight > .7f;
    const bool pkOpponent = pkEnabled && npc.job == NpcJob::Hunter;
    const auto player = context.player.WorldPosition();
    const bool pursuingGuard =
        !plunderer && !pkOpponent && npc.job == NpcJob::Guard && wanted >= 25
        && (cameraReport_
            || context.navigation.ClearPath(context.world, npc.WorldPosition(), player));
    if (!plunderer && !pkOpponent && !pursuingGuard)
    {
        return false;
    }
    // Player detection is independent of NPC work completion and NPC-vs-NPC combat.
    npc.target = 0;
    npc.againstPlayer = true;
    npc.action = NpcAction::Raid;
    npc.pursuit = {};
    if (pursuingGuard)
    {
        npc.pursuit.active = true;
        npc.pursuit.lastKnown = player;
    }
    SetDestination(npc, player);
    npc.think = .5f;
    Log(npc.Name() + (pursuingGuard ? " / 수배 추격 시작" : " / 고스트와 PK 교전 시작"));
    context.events.Say(npc.Name() + " 교전 / 스마트폰 자동 반격 · H 수동 공격");
    return true;
}

void Society::UpdateWantedPursuit(NpcActor& npc, float dt, ActorUpdateContext& context)
{
    auto& pursuit = npc.pursuit;
    auto position = npc.WorldPosition();
    auto endPursuit = [&]()
    {
        pursuit = {};
        npc.againstPlayer = false;
        npc.target = 0;
        npc.action = NpcAction::Rest;
        npc.destinationTown = npc.home;
        SetDestination(npc, npc.HomePosition());
    };
    if (context.player.stats.Dead() || npc.health < npc.MaxHealth() * .25f)
    {
        endPursuit();
        return;
    }
    const auto player = context.player.WorldPosition();
    const double playerDistance = Distance(position, player);
    const bool direct = playerDistance <= PlayerPkDetectionRange
                        && context.navigation.ClearPath(context.world, position, player);
    const bool observed = direct || cameraReport_.has_value();
    if (observed)
    {
        pursuit.lastKnown = direct ? player : *cameraReport_;
        npc.destination = pursuit.lastKnown;
    }
    const double distance = Distance(position, pursuit.lastKnown);
    if (distance > 1400)
    {
        endPursuit();
        return;
    }
    if (observed)
    {
        pursuit.searching = false;
        pursuit.route.clear();
        if (direct && playerDistance < PlayerPkAttackRange)
        {
            StrikePlayer(npc, context);
        }
        else
        {
            const auto goal =
                direct ? player
                       : context.navigation.FollowFlow(position, pursuit.lastKnown, context.world);
            context.navigation.MoveActor(position, goal, 100.f * dt, context.world);
            npc.SetWorldPosition(position);
        }
        return;
    }
    if (!pursuit.searching)
    {
        pursuit.searching = true;
        pursuit.searchTime = 5;
        pursuit.routeRetry = pursuit.stuckTime = 0;
        pursuit.routeStep = 0;
    }
    if (distance <= 12)
    {
        pursuit.searchTime -= dt;
        if (pursuit.searchTime <= 0)
        {
            endPursuit();
            Log(npc.Name() + " / 마지막 확인 지점 수색 종료");
        }
        return;
    }
    pursuit.searchTime = 5;
    pursuit.routeRetry -= dt;
    if (pursuit.routeStep >= pursuit.route.size() && pursuit.routeRetry <= 0)
    {
        pursuit.route = context.navigation.FindRoute(position, pursuit.lastKnown, context.world);
        pursuit.routeStep = 0;
        pursuit.routeRetry = 1;
    }
    while (pursuit.routeStep < pursuit.route.size()
           && Distance(position, pursuit.route[pursuit.routeStep]) < 5)
    {
        ++pursuit.routeStep;
    }
    const auto before = position;
    if (pursuit.routeStep < pursuit.route.size())
    {
        context.navigation.MoveActor(position,
                                     pursuit.route[pursuit.routeStep],
                                     100.f * dt,
                                     context.world);
        npc.SetWorldPosition(position);
    }
    if (Distance(before, position) > .0001)
    {
        pursuit.stuckTime = 0;
    }
    else
    {
        if (pursuit.routeRetry <= 0)
        {
            pursuit.route.clear();
            pursuit.routeStep = 0;
        }
        pursuit.stuckTime += dt;
        if (pursuit.stuckTime >= 5)
        {
            endPursuit();
        }
    }
}

void Society::Decide(NpcActor& npc, ActorUpdateContext& context)
{
    ++npc.decisions;
    npc.target = 0;
    npc.againstPlayer = false;
    npc.pursuit = {};
    npc.destinationTown = npc.home;
    const float deficit = 1 - npc.health / npc.MaxHealth();
    NpcAction choice = NpcAction::Hunt;
    const float financialNeed = npc.credits < 40 ? 1.6f : npc.credits < 100 ? 1.f : .6f;
    float best = .6f * npc.wealthWeight * financialNeed + (npc.job == NpcJob::Hunter ? .9f : 0);
    auto consider = [&](NpcAction action, float utility)
    {
        if (utility > best)
        {
            choice = action;
            best = utility;
        }
    };
    consider(NpcAction::Rest, deficit * (2 + npc.survivalWeight));
    consider(NpcAction::Study, npc.insightWeight * .7f + (npc.job == NpcJob::Seeker ? .8f : 0));
    consider(NpcAction::Hack, npc.insightWeight * .5f + (npc.job == NpcJob::Hacker ? 1.1f : 0));
    if (npc.cargo > 0 || npc.job == NpcJob::Merchant)
    {
        consider(NpcAction::Trade,
                 npc.wealthWeight * financialNeed + (npc.job == NpcJob::Merchant ? 1.1f : .4f)
                     + std::min(2.f, npc.cargo * .25f));
    }
    const NpcActor* victim = nullptr;
    double value = 0;
    for (const auto& other : context.scene.Actors<NpcActor>())
    {
        if (other.Id() == npc.Id() || other.health <= 0 || !context.scene.IsActive(other.Id()))
        {
            continue;
        }
        const double distance = Distance(npc.WorldPosition(), other.WorldPosition());
        if (distance > 900)
        {
            continue;
        }
        const double score = npc.job == NpcJob::Guard
                                 ? (other.notoriety > 10 && distance < 450 ? other.notoriety : 0)
                                 : (other.credits + other.cargo * 8.0) / (1 + distance / 150);
        if (score > value)
        {
            value = score;
            victim = &other;
        }
    }
    if (victim)
    {
        consider(NpcAction::Raid, npc.plunderWeight * npc.wealthWeight * financialNeed * 2.4f);
        if (npc.job == NpcJob::Guard)
        {
            choice = NpcAction::Raid;
        }
    }
    if (npc.health < npc.MaxHealth() * .3f)
    {
        choice = NpcAction::Rest;
    }
    if (npc.identity == 4)
    {
        choice = npc.health < npc.MaxHealth() * .8f ? NpcAction::Rest : NpcAction::Trade;
    }
    if (choice == NpcAction::Trade && npc.job == NpcJob::Merchant && npc.identity != 4
        && npc.cargo == 0 && npc.credits < BuyPrice(0))
    {
        choice = NpcAction::Hunt;
    }
    npc.action = choice;
    auto destination = npc.HomePosition();
    if (choice == NpcAction::Raid)
    {
        npc.target = victim ? victim->Id() : 0;
        destination = npc.againstPlayer ? context.player.WorldPosition() : victim->WorldPosition();
        Log(npc.Name() + " 추격 시작 / "
            + (npc.againstPlayer ? std::string("고스트") : victim->Name()));
    }
    else if (choice == NpcAction::Hunt && npc.job != NpcJob::Guard)
    {
        destination = TownCenter(npc.home);
        destination.y += TownSafeRadius + 180 + 140 * ((npc.decisions + npc.identity) % 3);
        destination.x += npc.identity > LegacyPopulation ? 24 : -24;
    }
    else if (choice == NpcAction::Hunt && npc.job == NpcJob::Guard)
    {
        const WorldPoint patrol[] = {{-520, 0}, {0, -520}, {520, 0}, {0, 520}};
        const auto offset = patrol[(npc.decisions + npc.identity) % 4];
        destination = TownCenter(npc.home);
        destination.x += offset.x;
        destination.y += offset.y;
    }
    else if (choice == NpcAction::Trade && npc.job == NpcJob::Merchant && npc.identity != 4)
    {
        const int currentTown = NearbyTown(npc.WorldPosition());
        npc.destinationTown = npc.cargo > 0
                                  ? NeighborTown(currentTown >= 0 ? currentTown : npc.home,
                                                 npc.decisions + npc.identity)
                                  : npc.home;
        destination = TownCenter(npc.destinationTown);
        destination.x += npc.HomePosition().x - TownCenter(npc.home).x;
        destination.y += npc.HomePosition().y - TownCenter(npc.home).y;
    }
    else if (choice == NpcAction::Hack)
    {
        npc.destinationTown = int((npc.home + npc.decisions / 2) % TownCount);
        destination = TownCenter(npc.destinationTown);
        destination.x += npc.identity > LegacyPopulation ? 24 : -24;
        destination.y += TownSafeRadius + 140 + 140 * (npc.decisions % 2);
    }
    else if (choice == NpcAction::Study)
    {
        npc.destinationTown = int((npc.home + npc.decisions) % TownCount);
        destination = TownCenter(npc.destinationTown);
        destination.x += (npc.decisions % 2 ? 160 : -160);
    }
    if (npc.identity == 4 && choice == NpcAction::Trade)
    {
        destination = TownCenter(0);
        destination.x += 24;
        destination.y += 24;
    }
    SetDestination(npc, destination);
    npc.think = 1;
    TryStartPlayerCombat(npc, context);
}

void Society::Respawn(NpcActor& npc, SceneGraph& scene)
{
    ++npc.combatLife;
    // Reuse the persistent actor: identity, job, accumulated insight and remaining wealth survive.
    npc.raidTarget = 0;
    npc.raidRoute.clear();
    npc.raidRouteStep = 0;
    npc.raidScan = .03f * (npc.identity % 10);
    npc.raidRouteRetry = 0;
    npc.health = npc.MaxHealth();
    npc.recovery = 0;
    npc.notoriety = 0;
    npc.flash = 0;
    npc.attackCooldown = 1;
    npc.target = 0;
    npc.againstPlayer = false;
    npc.pursuit = {};
    npc.action = NpcAction::Rest;
    npc.destinationTown = npc.home;
    npc.SetWorldPosition(npc.HomePosition());
    SetDestination(npc, npc.HomePosition());
    npc.think = .1f * (npc.identity % 20);
    npc.goalAssigned = false;
    npc.playerScan = .5f;
    // End the old encounter instead of dragging enemies to the revived resident's home.
    for (auto& other : scene.Actors<NpcActor>())
    {
        if (other.target == npc.Id())
        {
            other.target = 0;
            if (!other.againstPlayer)
            {
                other.action = NpcAction::Rest;
                other.destinationTown = other.home;
                SetDestination(other, other.HomePosition());
            }
        }
    }
    for (auto& enemy : scene.Actors<EnemyActor>())
    {
        if (enemy.npcThreat == npc.Id())
        {
            enemy.npcThreat = 0;
        }
    }
    Log(npc.Name() + " / 거점에서 즉시 부활 · 체력 회복");
}

void Society::NpcDefeated(NpcActor& npc, ActorUpdateContext& context)
{
    Defeat(npc, nullptr, context);
}

void Society::Defeat(NpcActor& victim,
                     NpcActor* attacker,
                     ActorUpdateContext& context,
                     bool playerKill,
                     bool selfDefense)
{
    if (victim.health > 0)
    {
        return;
    }
    const int stolen = victim.credits / 2;
    const int goods = victim.cargo;
    victim.credits -= stolen;
    victim.cargo = 0;
    if (attacker)
    {
        attacker->credits = std::min(1000000, attacker->credits + stolen);
        attacker->cargo = std::min(10000, attacker->cargo + goods);
        attacker->insight = std::min(1000000, attacker->insight + 2);
        attacker->think = 0;
        ++raids;
        Log(attacker->Name() + " → " + victim.Name() + " / 약탈 " + std::to_string(stolen));
    }
    else if (playerKill)
    {
        credits = std::min(1000000, credits + stolen);
        cargo = std::min(10000, cargo + goods);
        ++raids;
        context.events.Say(std::string(selfDefense ? "반격 / " : "PK / ") + victim.Name()
                           + "에게서 " + std::to_string(stolen) + " 크레딧 약탈");
        Log("고스트가 " + victim.Name()
            + (selfDefense ? "을 제압 / 정당방위" : "을 제압 / 마을 경비가 수색합니다"));
        context.events.NpcDefeatedByPlayer(victim.WorldPosition());
    }
    else
    {
        Log(victim.Name() + " / 드론에게 제압당함");
    }
    Respawn(victim, context.scene);
}

void Society::Strike(NpcActor& attacker, NpcActor& victim, ActorUpdateContext& context)
{
    if (attacker.attackCooldown > 0 || victim.health <= 0)
    {
        return;
    }
    const float damage = 11 + std::min(20.f, attacker.insight * .15f);
    victim.health = std::max(0.f, victim.health - damage);
    victim.flash = .2f;
    attacker.attackCooldown = 1;
    if (attacker.job != NpcJob::Guard)
    {
        attacker.notoriety = std::min(100.f, attacker.notoriety + 6);
    }
    victim.target = attacker.Id();
    victim.againstPlayer = false;
    victim.pursuit = {};
    victim.action = NpcAction::Raid;
    victim.think = 0;
    if (victim.health <= 0)
    {
        Defeat(victim, &attacker, context);
    }
}

void Society::StrikePlayer(NpcActor& attacker, ActorUpdateContext& context)
{
    if (attacker.attackCooldown > 0)
    {
        return;
    }
    const auto position = attacker.WorldPosition();
    auto& shot = context.scene.SpawnAt<ProjectileActor>(
        context.events.GameplayRoot(),
        position,
        GameMath::Direction(position, context.player.WorldPosition()),
        0,
        10.f,
        220.f,
        true);
    shot.sourceNpc = attacker.Id();
    shot.sourceNpcLife = attacker.combatLife;
    attacker.attackCooldown = 1;
}

void Society::HitPlayerByNpc(NpcActor& attacker, float damage, ActorUpdateContext& context)
{
    const float previousHealth = context.player.stats.Health();
    context.events.Hurt(damage, context.player.WorldPosition());
    if (attacker.job != NpcJob::Guard)
    {
        attacker.notoriety = std::min(100.f, attacker.notoriety + 6);
    }
    const int loss = context.player.stats.Health() < previousHealth ? std::min(credits, 3) : 0;
    credits -= loss;
    attacker.credits = std::min(1000000, attacker.credits + loss);
}

void Society::AttackMonster(NpcActor& npc, ActorUpdateContext& context)
{
    if (npc.attackCooldown > 0 || npc.monsterScan > 0)
    {
        return;
    }
    npc.monsterScan = .25f + float(npc.identity % 5) * .02f;
    EnemyActor* closest = nullptr;
    double nearest = 180;
    for (auto& enemy : context.scene.Actors<EnemyActor>())
    {
        const double distance = Distance(npc.WorldPosition(), enemy.WorldPosition());
        if ((npc.job == NpcJob::Merchant && enemy.raidTown < 0) || enemy.kind == EnemyKind::Boss
            || enemy.health <= 0 || enemy.spawnGrace > 0 || !context.scene.IsActive(enemy.Id())
            || distance > nearest
            || !context.navigation.ClearPath(context.world,
                                             npc.WorldPosition(),
                                             enemy.WorldPosition()))
        {
            continue;
        }
        closest = &enemy;
        nearest = distance;
    }
    if (!closest)
    {
        return;
    }
    auto& shot = context.scene.SpawnAt<ProjectileActor>(
        context.events.GameplayRoot(),
        npc.WorldPosition(),
        GameMath::Direction(npc.WorldPosition(), closest->WorldPosition()),
        closest->persistentId,
        18 + std::min(20.f, npc.insight * .1f),
        240.f,
        false);
    shot.sourceNpc = npc.Id();
    shot.sourceNpcLife = npc.combatLife;
    npc.attackCooldown = 1;
}

void Society::HitMonsterByNpc(NpcActor& npc,
                              EnemyActor& enemy,
                              float rawDamage,
                              ActorUpdateContext& context)
{
    const float damage = enemy.DamageTaken(rawDamage);
    enemy.health -= damage;
    enemy.hitFlash = .15f;
    enemy.npcThreat = npc.Id();
    context.scene.SpawnAt<CombatNumberActor>(context.events.GameplayRoot(),
                                             enemy.WorldPosition(),
                                             int(damage));
    if (enemy.health <= 0)
    {
        enemy.Destroy();
        npc.cargo = std::min(10000, npc.cargo + 3);
        npc.insight = std::min(1000000, npc.insight + 2);
        ++hunts;
        Log(npc.Name() + " 드론 사냥 성공 / 부품 +3");
    }
}

bool Society::DefendTown(NpcActor& npc, float dt, ActorUpdateContext& context)
{
    if (npc.againstPlayer || npc.pursuit.active)
    {
        npc.raidTarget = 0;
        return false;
    }
    npc.raidScan -= dt;
    npc.raidRouteRetry = std::max(0.f, npc.raidRouteRetry - dt);
    auto* threat = dynamic_cast<EnemyActor*>(context.scene.Find(npc.raidTarget));
    if (!threat || threat->health <= 0 || threat->raidTown < 0
        || !context.scene.IsActive(threat->Id())
        || Distance(npc.WorldPosition(), threat->WorldPosition()) > 1100)
    {
        threat = nullptr;
        npc.raidTarget = 0;
    }
    if (!threat && npc.raidScan <= 0)
    {
        npc.raidScan = .5f + .03f * (npc.identity % 7);
        double closest = 900;
        for (auto& enemy : context.scene.Actors<EnemyActor>())
        {
            const double distance = Distance(npc.WorldPosition(), enemy.WorldPosition());
            if (enemy.raidTown >= 0 && enemy.health > 0 && enemy.spawnGrace <= 0
                && context.scene.IsActive(enemy.Id()) && distance < closest)
            {
                threat = &enemy;
                closest = distance;
            }
        }
        if (threat)
        {
            npc.raidTarget = threat->Id();
            npc.raidRoute.clear();
            npc.raidRouteStep = 0;
            npc.raidRouteRetry = 0;
        }
    }
    if (!threat)
    {
        npc.raidRoute.clear();
        return false;
    }
    const auto target = threat->WorldPosition();
    auto position = npc.WorldPosition();
    if (Distance(position, target) > 145
        || !context.navigation.ClearPath(context.world, position, target))
    {
        if (npc.raidRouteRetry <= 0)
        {
            if (context.navigation.ClearPath(context.world, position, target))
            {
                npc.raidRoute = {target};
                npc.raidRouteStep = 0;
                npc.raidRouteRetry = .8f;
            }
            else if (context.navigation.RouteSearchAvailable())
            {
                npc.raidRoute = context.navigation.FindRoute(position, target, context.world);
                npc.raidRouteStep = 0;
                npc.raidRouteRetry = .8f + .03f * (npc.identity % 10);
            }
            else
            {
                npc.raidRouteRetry = .08f + .01f * (npc.identity % 7);
            }
        }
        while (npc.raidRouteStep < npc.raidRoute.size()
               && Distance(position, npc.raidRoute[npc.raidRouteStep]) < 8)
        {
            ++npc.raidRouteStep;
        }
        if (npc.raidRouteStep < npc.raidRoute.size())
        {
            context.navigation.MoveActor(position,
                                         npc.raidRoute[npc.raidRouteStep],
                                         100 * dt,
                                         context.world);
            npc.SetWorldPosition(position);
        }
    }
    return true;
}

void Society::UpdateNpc(NpcActor& npc, float dt, ActorUpdateContext& context)
{
    npc.attackCooldown = std::max(0.f, npc.attackCooldown - dt);
    npc.flash = std::max(0.f, npc.flash - dt);
    npc.notoriety = std::max(0.f, npc.notoriety - dt * .2f);
    npc.think -= dt;
    npc.monsterScan = std::max(0.f, npc.monsterScan - dt);
    if (npc.health <= 0)
    {
        if (npc.recovery > 0 || npc.action == NpcAction::Recover)
        {
            // Legacy corpses already paid their death penalty.
            Respawn(npc, context.scene);
        }
        else
        {
            Defeat(npc, nullptr, context);
        }
        return;
    }
    // Defend against nearby monsters regardless of work, travel or PK action.
    AttackMonster(npc, context);
    if (DefendTown(npc, dt, context))
    {
        return;
    }
    npc.playerScan -= dt;
    npc.migrationCooldown = std::max(0.f, npc.migrationCooldown - dt);
    npc.communicationTimer -= dt;
    if (npc.communicationTimer <= 0)
    {
        npc.communicationTimer = 5;
        Communicate(npc, context);
    }
    if (npc.playerScan <= 0)
    {
        npc.playerScan = .5f;
        TryStartPlayerCombat(npc, context);
    }
    if (npc.pursuit.active)
    {
        UpdateWantedPursuit(npc, dt, context);
        return;
    }
    if (npc.action == NpcAction::Raid)
    {
        auto victim = dynamic_cast<NpcActor*>(context.scene.Find(npc.target));
        const bool hasVictim = npc.againstPlayer ? !context.player.stats.Dead()
                                                 : victim && victim->health > 0
                                                       && context.scene.IsActive(victim->Id());
        if (!hasVictim || npc.health < npc.MaxHealth() * .25f
            || (npc.againstPlayer
                && Distance(npc.WorldPosition(), context.player.WorldPosition()) > 1400))
        {
            npc.againstPlayer = false;
            npc.target = 0;
            npc.action = NpcAction::Rest;
            npc.destinationTown = npc.home;
            SetDestination(npc, npc.HomePosition());
            return;
        }
        const auto target =
            npc.againstPlayer ? context.player.WorldPosition() : victim->WorldPosition();
        const bool loaded = context.world.Chunks().count(context.world.KeyAt(target)) != 0;
        const bool canStrike =
            Distance(npc.WorldPosition(), target) < (npc.againstPlayer ? PlayerPkAttackRange : 65.f)
            && (!loaded
                || context.navigation.ClearPath(context.world, npc.WorldPosition(), target));
        if (canStrike)
        {
            if (npc.againstPlayer)
            {
                StrikePlayer(npc, context);
            }
            else
            {
                Strike(npc, *victim, context);
            }
        }
        else
        {
            if (npc.think <= 0
                && (npc.routeStep >= int(npc.route.size())
                    || Distance(npc.destination, target) > 100))
            {
                SetDestination(npc, target);
                npc.think = 1.5f;
            }
            Travel(npc, dt, context);
        }
        return;
    }
    if (npc.action == NpcAction::Relocate)
    {
        if (Travel(npc, dt, context))
        {
            CompleteRelocation(npc, context);
        }
        return;
    }
    if (npc.migrationCooldown <= 0)
    {
        npc.migrationCooldown = 30.f + npc.identity % 20;
        if (TryRelocate(npc, context))
        {
            return;
        }
    }
    if (!npc.goalAssigned && npc.think <= 0)
    {
        Decide(npc, context);
    }
    if (!Travel(npc, dt, context))
    {
        return;
    }
    npc.work += dt;
    const float workDuration = npc.action == NpcAction::Rest || npc.identity == 4 ? 6.f : 3.f;
    if (npc.work < workDuration)
    {
        return;
    }
    npc.work = 0;
    auto town = Town(context.scene, npc.destinationTown);
    if (!town)
    {
        return;
    }
    switch (npc.action)
    {
        case NpcAction::Rest:
            if (npc.health < npc.MaxHealth() && npc.credits >= 4 && town->stock > 0
                && town->treasury <= 999996)
            {
                npc.credits -= 4;
                town->treasury += 4;
                --town->stock;
                npc.health = std::min(npc.MaxHealth(), npc.health + 28);
            }
            else
            {
                npc.health = std::min(npc.MaxHealth(), npc.health + 8);
            }
            break;
        case NpcAction::Hunt:
            if (npc.job == NpcJob::Guard)
            {
                npc.insight = std::min(1000000, npc.insight + 1);
                break;
            }
            // Repeatable wilderness salvage is also simulated beyond streamed chunks.
            npc.cargo = std::min(10000, npc.cargo + 1);
            npc.insight = std::min(1000000, npc.insight + 1);
            npc.health = std::max(1.f, npc.health - 3);
            break;
        case NpcAction::Trade:
            if (npc.cargo > 0)
            {
                const int count =
                    std::min({npc.cargo,
                              4,
                              town->treasury / SellPrice(npc.destinationTown),
                              10000 - town->stock,
                              (1000000 - npc.credits) / SellPrice(npc.destinationTown)});
                if (count > 0)
                {
                    const int amount = count * SellPrice(npc.destinationTown);
                    npc.cargo -= count;
                    npc.credits += amount;
                    town->treasury -= amount;
                    town->stock += count;
                    ++trades;
                    Log(npc.Name() + " / " + TownName(npc.destinationTown) + " 부품 판매 "
                        + std::to_string(amount));
                }
            }
            else if (npc.job == NpcJob::Merchant && npc.identity != 4)
            {
                const int count =
                    std::min({4,
                              town->stock,
                              npc.credits / BuyPrice(npc.destinationTown),
                              (1000000 - town->treasury) / BuyPrice(npc.destinationTown)});
                if (count > 0)
                {
                    const int amount = count * BuyPrice(npc.destinationTown);
                    npc.credits -= amount;
                    npc.cargo += count;
                    town->treasury += amount;
                    town->stock -= count;
                    ++trades;
                }
            }
            break;
        case NpcAction::Hack:
            if (town->treasury >= 8 && npc.credits <= 999992)
            {
                town->treasury -= 8;
                npc.credits += 8;
                npc.insight = std::min(1000000, npc.insight + 2);
                const auto key = context.world.KeyAt(npc.destination);
                if (!(key == ChunkKey{0, 0}) || story >= 4)
                {
                    context.world.Change(key).cameraOff = true;
                }
                Log(npc.Name() + " / 루멘 감시망 교란 의뢰 수행");
            }
            break;
        case NpcAction::Study:
            if (npc.credits >= 2 && town->treasury <= 999998)
            {
                npc.credits -= 2;
                town->treasury += 2;
                npc.insight = std::min(1000000, npc.insight + 3);
            }
            else
            {
                npc.insight = std::min(1000000, npc.insight + 1);
            }
            break;
        default:
            break;
    }
    // A staggered work cycle selects goals from health, wealth, insight and raid weights.
    Decide(npc, context);
}
