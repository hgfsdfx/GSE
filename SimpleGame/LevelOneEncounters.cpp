#include "stdafx.h"
#include "LevelOne.h"
#include "GameMath.h"
#include <algorithm>
#include <cmath>
using GameMath::Distance;

double LevelOne::EnemySpawnRadius(WorldPoint player) const
{
    // Town centers are farther from wilderness than the normal encounter radius.
    return Society::InTownSafeZone(player) ? Society::TownSafeRadius + 470.0 : 470.0;
}

void LevelOne::PopulateEnemies(const World& world, WorldPoint player)
{
    if (Dead())
    {
        return;
    }
    const bool hasBoss = Boss() != nullptr;
    const size_t minimum = hasBoss ? 3 : 6;
    const size_t limit = hasBoss ? BossEnemyLimit : EnemyLimit;
    const double spawnRadius = EnemySpawnRadius(player);
    std::vector<WorldPoint> occupied;
    size_t nearbyCount = 0;
    size_t regularCount = 0;
    for (auto& enemy : scene_.Actors<EnemyActor>())
    {
        if (enemy.raidTown >= 0)
        {
            continue;
        }
        const double distance = Distance(enemy.WorldPosition(), player);
        // Distant survivors must not consume the slots needed along the player's new route.
        if (enemy.kind != EnemyKind::Boss
            && (distance > spawnRadius || Society::InTownSafeZone(enemy.WorldPosition(), 24)
                || regularCount >= limit - (hasBoss ? 1 : 0)))
        {
            enemy.Destroy();
            continue;
        }
        occupied.push_back(enemy.WorldPosition());
        if (enemy.kind != EnemyKind::Boss)
        {
            ++regularCount;
        }
        if (enemy.kind != EnemyKind::Boss && distance <= 300)
        {
            ++nearbyCount;
        }
    }
    if (occupied.size() >= limit)
    {
        return;
    }
    std::vector<int> candidates;
    std::vector<int> nearbyCells;
    // Gather once per replenishment, not once per spawned enemy. Expensive collision
    // checks are only done for sampled cells; no per-cell line-of-sight raycasts.
    for (int cell = 0; cell < GridSide * GridSide; ++cell)
    {
        const auto position = navigation_.CellCenter(cell);
        const double distance = Distance(position, player);
        if (Society::InTownSafeZone(position, 24) || !navigation_.Reachable(cell) || distance < 140
            || distance > spawnRadius)
        {
            continue;
        }
        if (distance <= 300)
        {
            nearbyCells.push_back(cell);
        }
        else
        {
            candidates.push_back(cell);
        }
    }
    int spawned = 0;
    for (int attempt = 0; attempt < 64 && spawned < 2 && occupied.size() < limit; ++attempt)
    {
        auto& cells = !nearbyCells.empty() && (nearbyCount < minimum || candidates.empty())
                          ? nearbyCells
                          : candidates;
        if (cells.empty())
        {
            break;
        }
        const size_t index = Random() % cells.size();
        const auto position = navigation_.CellCenter(cells[index]);
        cells[index] = cells.back();
        cells.pop_back();
        bool blocked = false;
        for (const auto& other : occupied)
        {
            if (Distance(position, other) < 45)
            {
                blocked = true;
                break;
            }
        }
        if (blocked || !world.CanWalk(position))
        {
            continue;
        }
        auto& enemy = scene_.Spawn<EnemyActor>(gameplayRoot_);
        enemy.persistentId = nextId_++;
        enemy.SetWorldPosition(position);
        enemy.kind = Kills() >= 5 && Random() % 4 == 0 ? EnemyKind::Armored : EnemyKind::Scout;
        enemy.health = enemy.maxHealth = enemy.kind == EnemyKind::Armored ? 60.f : 28.f;
        enemy.spawnGrace = .5f;
        occupied.push_back(position);
        if (Distance(position, player) <= 300)
        {
            ++nearbyCount;
        }
        ++spawned;
    }
}

void LevelOne::SpawnBoss()
{
    size_t regularCount = 0;
    for (auto& enemy : scene_.Actors<EnemyActor>())
    {
        if (enemy.kind != EnemyKind::Boss && enemy.raidTown < 0 && ++regularCount >= BossEnemyLimit)
        {
            enemy.Destroy();
        }
    }
    auto& boss = scene_.Spawn<EnemyActor>(gameplayRoot_);
    boss.persistentId = nextId_++;
    boss.kind = EnemyKind::Boss;
    boss.arenaMinimum = {755, 755};
    boss.arenaMaximum = {1170, 1170};
    boss.SetWorldPosition(BossArena());
    boss.health = boss.maxHealth = 800;
    boss.spawnGrace = 3;
    boss.attackTimer = 3;

    bossSpawned_ = true;
    eventWarning_ = EventWarningDuration;
    Say("보스 출현 / 중앙 광장의 감시자-01");
}

bool LevelOne::SpawnFieldBoss(const World& world)
{
    const auto player = Player().WorldPosition();
    if (Society::InTownSafeZone(player) || Boss())
    {
        return false;
    }
    for (int attempt = 0; attempt < 64; ++attempt)
    {
        const int cell = int(Random() % (GridSide * GridSide));
        const auto point = navigation_.CellCenter(cell);
        if (Distance(player, point) < 320 || Distance(player, point) > 600
            || Society::InTownSafeZone(point, 48) || !navigation_.Reachable(cell)
            || !world.CanWalk(point))
        {
            continue;
        }
        size_t regular = 0;
        for (auto& enemy : scene_.Actors<EnemyActor>())
        {
            if (enemy.kind != EnemyKind::Boss && enemy.raidTown < 0 && ++regular >= BossEnemyLimit)
            {
                enemy.Destroy();
            }
        }
        auto& boss = scene_.SpawnAt<EnemyActor>(gameplayRoot_, point);
        boss.persistentId = nextId_++;
        boss.kind = EnemyKind::Boss;
        boss.fieldBoss = true;
        boss.health = boss.maxHealth = 800;
        boss.spawnGrace = 3;
        boss.attackTimer = 3;
        boss.arenaMinimum = {player.x - 700, player.y - 700};
        boss.arenaMaximum = {player.x + 700, player.y + 700};
        ++fieldBossesSummoned_;
        eventWarning_ = EventWarningDuration;
        society_.Log("일반 몬스터 50마리 처치 / 야전 감시자 출현");
        Say("야전 보스 출현 / 일반 몬스터 50마리 처치 보상 전투");
        return true;
    }
    return false;
}

int LevelOne::SpawnRaidWave(const World& world, int count)
{
    const auto center = Society::TownCenter(raidTown_);
    int spawned = 0;
    for (int attempt = 0; attempt < 64 && spawned < count && raidSpawned_ < RaidEnemyLimit;
         ++attempt)
    {
        const double angle = double(Random() % 62832) / 10000;
        const double radius = 650 + double(Random() % 60);
        const WorldPoint point{center.x + std::cos(angle) * radius,
                               center.y + std::sin(angle) * radius};
        if (!world.CanWalk(point))
        {
            continue;
        }
        bool occupied = false;
        for (const auto& enemy : scene_.Actors<EnemyActor>())
        {
            if (Distance(point, enemy.WorldPosition()) < 40)
            {
                occupied = true;
                break;
            }
        }
        if (occupied)
        {
            continue;
        }
        auto& enemy = scene_.SpawnAt<EnemyActor>(gameplayRoot_, point);
        enemy.persistentId = nextId_++;
        enemy.raidTown = raidTown_;
        enemy.kind = raidSpawned_ % 4 == 3 ? EnemyKind::Armored : EnemyKind::Scout;
        enemy.health = enemy.maxHealth = enemy.kind == EnemyKind::Armored ? 60.f : 28.f;
        enemy.spawnGrace = 1.5f;
        ++raidSpawned_;
        ++spawned;
    }
    return spawned;
}

void LevelOne::UpdateTownRaid(float dt, const World& world)
{
    if (raidTown_ < 0)
    {
        if (Dead())
        {
            return;
        }
        raidCooldown_ = std::max(0.f, raidCooldown_ - dt);
        if (raidCooldown_ > 0 || Boss())
        {
            return;
        }
        const int town = society_.NearbyTown(Player().WorldPosition(), 900);
        if (town < 0)
        {
            raidCooldown_ = 2;
            return;
        }
        raidTown_ = town;
        raidRemaining_ = 75;
        raidSpawned_ = 0;
        raidWaveTimer_ = 4;
        if (!SpawnRaidWave(world, 4))
        {
            raidTown_ = -1;
            raidRemaining_ = 0;
            raidCooldown_ = 10;
            return;
        }
        const std::string message =
            std::string(Society::TownName(town)) + " 몬스터 습격 / 주민 방어 시작";
        society_.Log(message);
        Say(message);
        eventWarning_ = EventWarningDuration;
        return;
    }
    raidRemaining_ = std::max(0.f, raidRemaining_ - dt);
    raidWaveTimer_ = std::max(0.f, raidWaveTimer_ - dt);
    if (raidWaveTimer_ <= 0 && raidSpawned_ < RaidEnemyLimit)
    {
        SpawnRaidWave(world, 2);
        raidWaveTimer_ = 4;
    }
    int alive = 0;
    for (const auto& enemy : scene_.Actors<EnemyActor>())
    {
        alive += enemy.raidTown == raidTown_ && enemy.health > 0 ? 1 : 0;
    }
    const bool cleared = alive == 0 && raidSpawned_ >= RaidEnemyLimit;
    if (cleared || raidRemaining_ <= 0)
    {
        for (auto& enemy : scene_.Actors<EnemyActor>())
        {
            if (enemy.raidTown == raidTown_)
            {
                enemy.Destroy();
            }
        }
        const std::string message =
            std::string(Society::TownName(raidTown_))
            + (cleared ? " / 습격 몬스터 소탕 완료" : " / 습격 종료 · 잔존 몬스터 후퇴");
        society_.Log(message);
        Say(message);
        raidTown_ = -1;
        raidRemaining_ = 0;
        raidSpawned_ = 0;
        raidCooldown_ = 120;
    }
}
