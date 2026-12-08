#pragma once
#include "Renderer.h"
#include "World.h"
#include "LevelOne.h"
#include "WorldActors.h"
#include <array>
#include "ProfileMetrics.h"
#include "WorldMonitor.h"
#include "AssetLibrary.h"
#include "ModelActor.h"

class Prototype
{
  public:

    Prototype(Renderer& renderer, const std::filesystem::path& savePath);
    void Update(float dt);
    void Draw();
    void Key(unsigned char key, bool down);
    void ReleaseKeys();
    void SelectNpcAt(Point screen);
    void ClearNpcTarget();
    bool DismissTownPicker();
    bool Save();
    GameProfileState ProfileState() const;

  private:

    Point Project(double x, double y, float height = 0) const;
    void Ground(const GroundActor& actor);
    void GroundMesh(const Chunk& chunk);
    void DrawBuilding(const Building& building, const ChunkKey& key);
    void DrawBuildingMesh(const Building& building, bool illuminated);
    void DrawDevice(const Device& device);
    void DrawPlayer(const PlayerActor& actor);
    void Hud();
    void BindActorRenderers();
    void EnsurePresentationActors();
    void PrepareDepthBuildings();
    double ActorDepth(const Actor& actor) const;
    bool ActorInView(const Actor& actor) const;
    void DrawMarkers();
    void DrawTraffic(const TrafficActor& actor);
    void DrawSmartphone(const SmartphoneActor& actor);
    void DrawPulse(const PulseActor& pulse);
    void DrawLevelGround();
    void DrawEnemyActor(const EnemyActor& enemy);
    void DrawLootActor(const LootActor& item);
    void DrawProjectileActor(const ProjectileActor& shot);
    void DrawCombatNumber(const CombatNumberActor& number);
    void DrawLevelHud();
    void DrawOpenWorldHud();
    void DrawTownPicker();
    void DrawNpc(const NpcActor& npc);
    void UpdateModelVisuals(float dt);
    bool DrawActorModel(const Actor& actor,
                        const ModelAppearance* appearance,
                        float scale,
                        bool flash = false);
    bool DrawBuildingModel(const Building& building, bool illuminated);
    void DrawModelActor(const ModelActor& actor);
    void DrawTown(const TownActor& town);
    void DrawHouse(const HouseActor& house);
    void WorldRing(WorldPoint center,
                   float radius,
                   Color color,
                   float width = 1,
                   const ChunkKey* clip = nullptr);
    float DeviceCooldown(const Device& device) const;
    std::string DevicePrompt(const Device& device) const;
    void Hack(const Device& target);
    void Notify(const std::string& message);
    int StreamRadius() const;
    Renderer& r_;
    World world_;
    LevelOne level_;
    WorldMonitor monitor_;
    AssetLibrary assets_;

    struct ModelVisual
    {
        WorldPoint position;
        uint64_t lastSeen = 0;
        float yaw = 0, clock = 0, speed = 0;
        std::string clip = "Idle";
    };

    std::map<ActorId, ModelVisual> modelVisuals_;
    uint64_t modelVisualFrame_ = 0;
    std::filesystem::path savePath_;
    WorldPoint camera_{82, 245};
    ActorRenderContext actorRenderer_;

    struct DepthBuilding
    {
        Building geometry;
        double depth;
    };

    std::map<ChunkKey, std::vector<DepthBuilding>> depthBuildings_;

    struct HudHitRegion
    {
        float x, y, width, height;
    };

    std::vector<HudHitRegion> hudHitRegions_;
    std::vector<HudHitRegion> townHitRegions_;
    bool townPickerOpen_ = false;
    std::array<bool, 256> keys_{};
    Device target_, hacking_;
    float time_ = 0, zoom_ = 1.8f, hackProgress_ = 0, trace_ = 0, lockdown_ = 0;
    float toastTime_ = 8, saveTime_ = 0;
    bool scan_ = true, paused_ = false, moving_ = false, saveAllowed_ = true;
    std::string toast_ = "정전 감지 / 중계기를 복구하세요";
};
