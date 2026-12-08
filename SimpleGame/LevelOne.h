#pragma once
#include "World.h"
#include "SceneGraph.h"
#include "GameplayActors.h"
#include "NavigationGrid.h"
#include "Society.h"
#include <string>

// Coordinates one encounter; actors, navigation and progression own their reusable behavior.
class LevelOne : public GameplayEvents
{
  public:

    static constexpr int GridSide = 48;
    static constexpr double CellSize = 40;
    static constexpr double DistrictSize = GridSide * CellSize;
    static constexpr int BossKillsRequired = 20;
    static constexpr int BossLevelRequired = 4;
    static constexpr float EnemyRespawnInterval = 1.f;
    static constexpr size_t EnemyLimit = 18;
    static constexpr size_t BossEnemyLimit = 9;
    static constexpr int FieldBossKillsRequired = 50;
    static constexpr int RaidEnemyLimit = 8;
    static constexpr float EventWarningDuration = 2.4f;

    float EventWarningRemaining() const
    {
        return eventWarning_;
    }

    int NormalMonsterKills() const
    {
        return normalMonsterKills_;
    }

    bool FieldBossPending() const
    {
        return normalMonsterKills_ / FieldBossKillsRequired > fieldBossesSummoned_;
    }

    int RaidTown() const
    {
        return raidTown_;
    }

    float RaidTimeRemaining() const
    {
        return raidRemaining_;
    }

    size_t MonsterLimit() const
    {
        return (Boss() ? BossEnemyLimit : EnemyLimit) + (raidTown_ >= 0 ? RaidEnemyLimit : 0);
    }

    LevelOne();
    void Start(World& world);
    void Update(float dt, World& world, int streamRadius);
    bool Save(const std::filesystem::path& path, const World& world) const;
    bool Load(const std::filesystem::path& path, World& world);
    bool SaveBlocked() const;
    bool Dead() const;
    bool Cleared() const;
    bool BossSpawned() const;
    bool InDistrict(WorldPoint point) const;
    int Level() const;
    int Experience() const;
    int NextExperience() const;
    int WeaponRank() const;
    int Kills() const;
    int ChipsCollected() const;
    float Health() const;
    float MaxHealth() const;
    float Damage() const;
    float FireInterval() const;
    float Range() const;
    float MagnetRadius() const;
    float MovementSpeed() const;
    float Invulnerability() const;
    float ShotCooldown() const;
    uint64_t Seed() const;
    WorldPoint BossArena() const;
    const EnemyActor* Boss() const;
    bool JamBoss();
    bool ActivateCombatRelay(WorldPoint center);
    float CombatRelayCooldown() const;
    static constexpr float CombatRelayRadius = 220;
    static constexpr float CombatRelayReuse = 20;
    ActorView<const EnemyActor> Enemies() const;
    ActorView<const ProjectileActor> Projectiles() const;
    ActorView<const LootActor> Loot() const;
    ActorView<const PulseActor> Pulses() const;
    ActorView<const CombatNumberActor> Numbers() const;
    std::string TakeMessage();
    SceneGraph& Scene();
    const SceneGraph& Scene() const;
    PlayerActor& Player();
    const PlayerActor& Player() const;
    ActorId GameplayRoot() const override;
    void EnemyDefeated(EnemyActor& enemy) override;
    void NpcDefeatedByPlayer(WorldPoint position) override;
    void Hurt(float damage, WorldPoint position) override;
    void GainExperience(int amount) override;
    void Say(const std::string& message) override;
    Society& Citizens();
    const Society& Citizens() const;
    void SocietyCommand(unsigned char key, World& world);
    bool TeleportToTown(int town, World& world, int streamRadius);
    void SocietyHack(const Device& device, World& world);

  private:

    uint64_t Random();
    void PopulateEnemies(const World& world, WorldPoint player);
    double EnemySpawnRadius(WorldPoint player) const;
    void SpawnBoss();
    bool SpawnFieldBoss(const World& world);
    void UpdateTownRaid(float dt, const World& world);
    int SpawnRaidWave(const World& world, int count);
    void DropLoot(const EnemyActor& enemy);
    void DropRegularLoot(WorldPoint position, int semiconductors);
    void AddLoot(LootKind kind, WorldPoint point, int amount);
    SceneGraph scene_;
    NavigationGrid navigation_;
    Society society_;
    ActorId playerId_ = 0;
    ActorId gameplayRoot_ = 0;
    uint64_t seed_ = 1;
    uint64_t randomState_ = 1;
    uint64_t nextId_ = 1;
    float spawnTimer_ = EnemyRespawnInterval;
    float flowTimer_ = 0;
    float combatRelayCooldown_ = 0;
    float fieldBossRetry_ = 0;
    float eventWarning_ = 0;
    bool bossSpawned_ = false;
    bool cleared_ = false;
    bool saveBlocked_ = false;
    int normalMonsterKills_ = 0, fieldBossesSummoned_ = 0;
    int raidTown_ = -1, raidSpawned_ = 0;
    float raidRemaining_ = 0, raidWaveTimer_ = 0, raidCooldown_ = 45;
    std::string message_;
};
