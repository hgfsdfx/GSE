#include "stdafx.h"
#include "LevelOne.h"
#include "GameMath.h"
#include "ProfileMetrics.h"
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>
using GameMath::Distance;

LevelOne::LevelOne()
{
    gameplayRoot_ = scene_.Spawn<GroupActor>(0).Id();
    auto& player = scene_.Spawn<PlayerActor>(gameplayRoot_);
    playerId_ = player.Id();
    scene_.Spawn<SmartphoneActor>(playerId_);
}

SceneGraph& LevelOne::Scene()
{
    return scene_;
}

const SceneGraph& LevelOne::Scene() const
{
    return scene_;
}

PlayerActor& LevelOne::Player()
{
    auto player = dynamic_cast<PlayerActor*>(scene_.Find(playerId_));
    if (!player)
    {
        throw std::logic_error("The level player actor no longer exists");
    }
    return *player;
}

const PlayerActor& LevelOne::Player() const
{
    auto player = dynamic_cast<const PlayerActor*>(scene_.Find(playerId_));
    if (!player)
    {
        throw std::logic_error("The level player actor no longer exists");
    }
    return *player;
}

ActorId LevelOne::GameplayRoot() const
{
    return gameplayRoot_;
}

void LevelOne::Start(World& world)
{
    world.BindScene(nullptr);
    *this = LevelOne();
    seed_ =
        World::Hash(uint64_t(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    randomState_ = seed_;
    world.ConfigureLevelOne(seed_);
    Player().SetWorldPosition(Society::TownCenter(0));
    society_.Initialize(scene_, gameplayRoot_);
    world.BindScene(&scene_);
    world.Stream(Player().WorldPosition(), 3);
    navigation_.BuildFlow(world, Player().WorldPosition());
    PopulateEnemies(world, Player().WorldPosition());
    Say("녹스 / G 패치의 의뢰 · L 회복 · I 부품 구매 · Y 판매 · U 강화");
}

uint64_t LevelOne::Random()
{
    randomState_ += 0x9e3779b97f4a7c15ULL;
    return World::Hash(randomState_);
}

bool LevelOne::SaveBlocked() const
{
    return saveBlocked_;
}

bool LevelOne::Cleared() const
{
    return cleared_;
}

bool LevelOne::BossSpawned() const
{
    return bossSpawned_;
}

uint64_t LevelOne::Seed() const
{
    return seed_;
}

WorldPoint LevelOne::BossArena() const
{
    return {960, 960};
}

bool LevelOne::InDistrict(WorldPoint point) const
{
    return point.x >= 0 && point.y >= 0 && point.x < DistrictSize && point.y < DistrictSize;
}

void LevelOne::Say(const std::string& message)
{
    message_ = message;
}

std::string LevelOne::TakeMessage()
{
    std::string result;
    result.swap(message_);
    return result;
}

bool LevelOne::Dead() const
{
    return Player().stats.Dead();
}

int LevelOne::Level() const
{
    return Player().stats.Level();
}

int LevelOne::Experience() const
{
    return Player().stats.Experience();
}

int LevelOne::NextExperience() const
{
    return Player().stats.NextExperience();
}

int LevelOne::WeaponRank() const
{
    return Player().stats.WeaponRank();
}

int LevelOne::Kills() const
{
    return Player().stats.Kills();
}

int LevelOne::ChipsCollected() const
{
    return Player().stats.ChipsCollected();
}

float LevelOne::Health() const
{
    return Player().stats.Health();
}

float LevelOne::MaxHealth() const
{
    return Player().stats.MaxHealth();
}

float LevelOne::Damage() const
{
    return Player().stats.Damage();
}

float LevelOne::FireInterval() const
{
    return Player().stats.FireInterval();
}

float LevelOne::Range() const
{
    return Player().stats.Range();
}

float LevelOne::MagnetRadius() const
{
    return Player().stats.MagnetRadius();
}

float LevelOne::MovementSpeed() const
{
    return Player().stats.MovementSpeed();
}

float LevelOne::Invulnerability() const
{
    return Player().stats.Invulnerability();
}

float LevelOne::ShotCooldown() const
{
    return Player().stats.ShotCooldown();
}

ActorView<const EnemyActor> LevelOne::Enemies() const
{
    return scene_.Actors<EnemyActor>();
}

ActorView<const ProjectileActor> LevelOne::Projectiles() const
{
    return scene_.Actors<ProjectileActor>();
}

ActorView<const LootActor> LevelOne::Loot() const
{
    return scene_.Actors<LootActor>();
}

ActorView<const PulseActor> LevelOne::Pulses() const
{
    return scene_.Actors<PulseActor>();
}

ActorView<const CombatNumberActor> LevelOne::Numbers() const
{
    return scene_.Actors<CombatNumberActor>();
}

const EnemyActor* LevelOne::Boss() const
{
    for (const auto& enemy : Enemies())
    {
        if (enemy.kind == EnemyKind::Boss && enemy.health > 0 && scene_.IsActive(enemy.Id()))
        {
            return &enemy;
        }
    }
    return nullptr;
}

bool LevelOne::JamBoss()
{
    const auto* current = Boss();
    if (Dead() || !current || current->jammerCooldown > 0)
    {
        return false;
    }
    auto& boss = *static_cast<EnemyActor*>(scene_.Find(current->Id()));
    boss.jammerRemaining = EnemyActor::BossJamDuration;
    boss.jammerCooldown = EnemyActor::BossJamCooldown;
    return true;
}

bool LevelOne::ActivateCombatRelay(WorldPoint center)
{
    if (Dead() || combatRelayCooldown_ > 0)
    {
        return false;
    }
    bool affected = false;
    for (auto& enemy : scene_.Actors<EnemyActor>())
    {
        if (enemy.kind == EnemyKind::Boss || enemy.health <= 0 || !scene_.IsActive(enemy.Id())
            || Distance(center, enemy.WorldPosition()) > CombatRelayRadius)
        {
            continue;
        }
        enemy.droneHackRemaining = enemy.kind == EnemyKind::Scout ? EnemyActor::ScoutDisableDuration
                                                                  : EnemyActor::ArmorBreachDuration;
        affected = true;
    }
    if (affected)
    {
        combatRelayCooldown_ = CombatRelayReuse;
    }
    return affected;
}

float LevelOne::CombatRelayCooldown() const
{
    return combatRelayCooldown_;
}

void LevelOne::Update(float dt, World& world, int streamRadius)
{
    eventWarning_ = std::max(0.f, eventWarning_ - dt);
    navigation_.BeginFrame();
    ActorUpdateContext context{scene_, world, navigation_, *this, Player(), society_};
    scene_.Update(UpdatePhase::Effect, dt, context);
    scene_.FlushDestroyed();
    if (Dead())
    {
        UpdateTownRaid(dt, world);
        scene_.Update(UpdatePhase::Enemy, dt, context);
        const CpuProfileScope profile(CpuMetric::NpcSimulation);
        society_.Tick(dt, context);
        scene_.Update(UpdatePhase::Npc, dt, context);
        // NPC hunting continues after player death; advance and retire its shots too.
        scene_.Update(UpdatePhase::Projectile, dt, context);
        scene_.FlushDestroyed();
        return;
    }
    world.RefreshColliders();
    combatRelayCooldown_ = std::max(0.f, combatRelayCooldown_ - dt);
    scene_.Update(UpdatePhase::Player, dt, context);
    const auto player = Player().WorldPosition();
    world.Stream(player, streamRadius);
    scene_.FlushDestroyed();
    flowTimer_ -= dt;
    if (flowTimer_ <= 0)
    {
        navigation_.BuildFlow(world, player);
        flowTimer_ = .4f;
    }
    const double retireRadius = EnemySpawnRadius(player) + 80;
    for (auto& enemy : scene_.Actors<EnemyActor>())
    {
        if (enemy.kind != EnemyKind::Boss && enemy.raidTown < 0
            && Distance(enemy.WorldPosition(), player) > retireRadius)
        {
            enemy.Destroy();
        }
    }
    spawnTimer_ -= dt;
    if (spawnTimer_ <= 0)
    {
        PopulateEnemies(world, player);
        spawnTimer_ = EnemyRespawnInterval;
    }
    UpdateTownRaid(dt, world);
    if (!bossSpawned_ && !Boss() && raidTown_ < 0 && InDistrict(player)
        && normalMonsterKills_ >= BossKillsRequired && Level() >= BossLevelRequired
        && navigation_.Reachable(navigation_.CellAt(BossArena())))
    {
        SpawnBoss();
    }
    fieldBossRetry_ = std::max(0.f, fieldBossRetry_ - dt);
    if (!Boss() && raidTown_ < 0 && fieldBossRetry_ <= 0
        && normalMonsterKills_ / FieldBossKillsRequired > fieldBossesSummoned_)
    {
        SpawnFieldBoss(world);
        fieldBossRetry_ = 2;
    }
    scene_.Update(UpdatePhase::Weapon, dt, context);
    scene_.Update(UpdatePhase::Enemy, dt, context);
    scene_.Update(UpdatePhase::Pulse, dt, context);
    if (!Dead())
    {
        scene_.Update(UpdatePhase::Projectile, dt, context);
    }
    if (!Dead())
    {
        scene_.Update(UpdatePhase::Loot, dt, context);
    }
    scene_.Update(UpdatePhase::Decoration, dt, context);
    {
        const CpuProfileScope profile(CpuMetric::NpcSimulation);
        society_.Tick(dt, context);
        scene_.Update(UpdatePhase::Npc, dt, context);
    }
    scene_.FlushDestroyed();
}

Society& LevelOne::Citizens()
{
    return society_;
}

const Society& LevelOne::Citizens() const
{
    return society_;
}

bool LevelOne::TeleportToTown(int town, World& world, int streamRadius)
{
    if (town < 0 || town >= Society::TownCount || Dead())
    {
        return false;
    }
    const auto previous = Player().WorldPosition();
    auto destination = Society::TownCenter(town);
    world.Stream(destination, streamRadius);
    scene_.FlushDestroyed();
    if (!world.FindWalkableNear(destination))
    {
        world.Stream(previous, streamRadius);
        scene_.FlushDestroyed();
        return false;
    }
    auto& player = Player();
    player.SetWorldPosition(destination);
    player.input = {};
    player.running = false;
    player.npcAttackRequested = false;
    player.npcAttackTarget = 0;
    player.npcAttackTargetLife = 0;
    for (auto& shot : scene_.Actors<ProjectileActor>())
    {
        shot.Destroy();
    }
    for (auto& pulse : scene_.Actors<PulseActor>())
    {
        pulse.Destroy();
    }
    scene_.FlushDestroyed();
    navigation_.BuildFlow(world, destination);
    flowTimer_ = .4f;
    spawnTimer_ = 0;
    return true;
}

void LevelOne::SocietyCommand(unsigned char key, World& world)
{
    ActorUpdateContext context{scene_, world, navigation_, *this, Player(), society_};
    society_.Command(key, context);
}

void LevelOne::SocietyHack(const Device& device, World& world)
{
    ActorUpdateContext context{scene_, world, navigation_, *this, Player(), society_};
    society_.OnHack(device, context);
}
