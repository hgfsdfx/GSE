#include "stdafx.h"
#include "LevelOne.h"
#include <algorithm>

void LevelOne::Hurt(float damage, WorldPoint position)
{
    auto& stats = Player().stats;
    if (stats.invulnerability_ > 0 || stats.Dead())
    {
        return;
    }
    stats.health_ = std::max(0.f, stats.health_ - damage);
    stats.invulnerability_ = .8f;
    scene_.SpawnAt<CombatNumberActor>(gameplayRoot_, position, int(damage));
    if (stats.Dead())
    {
        Say("신호 끊김 / R 키로 새로 시작");
    }
}

void LevelOne::EnemyDefeated(EnemyActor& enemy)
{
    if (enemy.PendingDestroy())
    {
        return;
    }
    if (enemy.kind != EnemyKind::Boss)
    {
        normalMonsterKills_ = std::min(1000000, normalMonsterKills_ + 1);
    }
    DropLoot(enemy);
    enemy.Destroy();
    if (enemy.kind == EnemyKind::Boss && !enemy.fieldBoss)
    {
        Player().stats.invulnerability_ = std::max(Player().stats.invulnerability_, 3.f);
        for (auto& other : scene_.Actors<EnemyActor>())
        {
            if (other.raidTown < 0)
            {
                other.Destroy();
            }
        }
        for (auto& shot : scene_.Actors<ProjectileActor>())
        {
            shot.Destroy();
        }
        for (auto& pulse : scene_.Actors<PulseActor>())
        {
            pulse.Destroy();
        }
        spawnTimer_ = 0;
    }
}

void LevelOne::NpcDefeatedByPlayer(WorldPoint position)
{
    // NPC rewards use the ordinary scout table, at the defeat location before revival.
    DropRegularLoot(position, 8);
}

void LevelOne::AddLoot(LootKind kind, WorldPoint point, int amount)
{
    if (Loot().size() >= 512)
    {
        for (auto& item : scene_.Actors<LootActor>())
        {
            if (item.kind == kind)
            {
                item.amount = std::min(1000000, item.amount + amount);
                return;
            }
        }
    }
    scene_.SpawnAt<LootActor>(gameplayRoot_, point, kind, amount);
}

void LevelOne::GainExperience(int amount)
{
    if (Player().stats.GainExperience(amount))
    {
        Say("레벨 상승 / 공격력·공격 속도·체력·자석 범위 증가");
    }
}

void LevelOne::DropLoot(const EnemyActor& enemy)
{
    if (enemy.kind == EnemyKind::Boss)
    {
        if (!enemy.fieldBoss)
        {
            cleared_ = true;
        }
        AddLoot(LootKind::Semiconductor, enemy.WorldPosition(), 150);
        AddLoot(LootKind::Upgrade, enemy.WorldPosition(), 2);
        AddLoot(LootKind::Medkit, enemy.WorldPosition(), 100);
        Say(enemy.fieldBoss ? "야전 감시자 격파 / 다음 일반 몬스터 50마리 처치 시 재등장"
                            : "레벨 1 완료 / 감시자-01 무력화");
        return;
    }
    DropRegularLoot(enemy.WorldPosition(), enemy.kind == EnemyKind::Armored ? 14 : 8);
}

void LevelOne::DropRegularLoot(WorldPoint position, int semiconductors)
{
    Player().stats.kills_ = std::min(1000000, Player().stats.kills_ + 1);
    society_.credits = std::min(1000000, society_.credits + 6);
    society_.cargo = std::min(10000, society_.cargo + 1);
    AddLoot(LootKind::Semiconductor, position, semiconductors);
    if (Player().stats.kills_ == 3 || Player().stats.kills_ % 5 == 0)
    {
        AddLoot(LootKind::Upgrade, position, 1);
    }
    if (Player().stats.kills_ == 5 || Player().stats.kills_ % 7 == 0 || Random() % 12 == 0)
    {
        AddLoot(LootKind::Medkit, position, 32);
    }
}
