// Overdrive's changed behaviour layouts (SLES_515.54, registration at 0x1c7b80).
// HD stores the same fields in this order. Use PS2 offsets as the common labels.
// Unchanged layouts use the original table in class_tables.cpp.
#include "pita/overdrive.h"
#include "pita/match_numbers.h"

#include <algorithm>
#include <bit>
#include <cstring>

#include "io/text.h"

namespace rerun::pita {
namespace {

// clang-format off
constexpr BehaviourField k_dp_CarCrusher[] = {  // 0x32fe00
    {"boxPid", BehaviourKind::PackName, 2, true, 0x34},
    {"smokePid", BehaviourKind::PackName, 9, true, 0x3c},
    {"robotPid", BehaviourKind::PackName, 10, true, 0x44},
    {"isRobotMaker", BehaviourKind::Bool, 11, true, 0x4c},
    {"m_l1_soundGrab", BehaviourKind::Sound, 3, true, 0x50},
    {"m_l1_soundCrunch", BehaviourKind::Sound, 4, true, 0x58},
};
constexpr BehaviourField k_dp_CustomCar[] = {  // 0x3301d0
    {"m1_CarChunkBatch", BehaviourKind::Messages, 1, true, 0x34},
    {"m1_CarChipBatch", BehaviourKind::Messages, 10, true, 0x3c},
    {"m1_CarExplodePid", BehaviourKind::PackName, 7, true, 0x44},
    {"m1_CarExplodeSound", BehaviourKind::Sound, 8, true, 0x4c},
    {"smokeTrailPid", BehaviourKind::PackName, 13, true, 0x54},
    {"smokePid0", BehaviourKind::PackName, 16, true, 0x5c},
    {"smokePid1", BehaviourKind::PackName, 17, true, 0x64},
    {"m1_CarCinder", BehaviourKind::PackName, 3, true, 0x6c},
    {"m1_IconTexture", BehaviourKind::Texture, 5, true, 0x74},
    {"m1_SpecialWeapon", BehaviourKind::PackName, 6, true, 0x7c},
    {"m1_ToonRunner", BehaviourKind::PackName, 12, true, 0x84},
    {"m1_CarColour", BehaviourKind::Vec3, 11, true, 0x8c},
    {"m1_FrontShoulderWidth", BehaviourKind::Float, 14, true, 0x98},
    {"isBoss", BehaviourKind::Bool, 15, true, 0x9c},
    {"m1_teamFlagA", BehaviourKind::PackName, 18, true, 0xa0},
    {"m1_teamFlagB", BehaviourKind::PackName, 20, true, 0xa8},
};
constexpr BehaviourField k_dp_IceCube[] = {  // 0x3305f0
    {"m1_shatterDamage", BehaviourKind::Float, 12, true, 0x34},
    {"m1_shatterScoreId", BehaviourKind::Int, 13, true, 0x38},
    {"m1_frozenTime", BehaviourKind::Float, 11, true, 0x3c},
    {"m1_canShatter", BehaviourKind::Bool, 10, true, 0x40},
    {"m1_impactForceThreshold", BehaviourKind::Float, 9, true, 0x44},
    {"m1_shatterSound", BehaviourKind::Sound, 1, true, 0x48},
    {"m1_collidingSound", BehaviourKind::Sound, 2, true, 0x50},
    {"m1_iceShard1", BehaviourKind::PackName, 3, true, 0x58},
    {"m1_iceShard2", BehaviourKind::PackName, 4, true, 0x60},
    {"m1_iceShard3", BehaviourKind::PackName, 5, true, 0x68},
    {"m1_iceShard4", BehaviourKind::PackName, 6, true, 0x70},
    {"m1_iceShard5", BehaviourKind::PackName, 7, true, 0x78},
};
constexpr BehaviourField k_dp_cinder[] = {  // 0x32ffb0
    {"m1_damageMode", BehaviourKind::Bool, 27, true, 0x34},
    {"m1_damage", BehaviourKind::Float, 28, true, 0x38},
    {"m1_AshParticle", BehaviourKind::PackName, 1, true, 0x3c},
    {"m1_BurnSpeed", BehaviourKind::Float, 11, true, 0x44},
    {"m1_CinderBurnTexture", BehaviourKind::Texture, 8, true, 0x48},
    {"m1_CinderAshTexture", BehaviourKind::Texture, 12, true, 0x50},
    {"m1_AshSpeed", BehaviourKind::Float, 14, true, 0x58},
    {"m1_startBurnMsgs", BehaviourKind::Messages, 15, true, 0x5c},
    {"m1_stopBurnMsgs", BehaviourKind::Messages, 16, true, 0x64},
    {"m1_startAshMsgs", BehaviourKind::Messages, 17, true, 0x6c},
    {"m1_stopAshMsgs", BehaviourKind::Messages, 18, true, 0x74},
};
constexpr BehaviourField k_dp_portableHole[] = {  // 0x330ad0
    {"m1_restSpeed", BehaviourKind::Float, 1, true, 0x34},
    {"m1_pullTime", BehaviourKind::Float, 5, true, 0x38},
    {"m1_startMsgs", BehaviourKind::Messages, 14, true, 0x3c},
    {"m1_stopMsgs", BehaviourKind::Messages, 16, true, 0x44},
    {"m1_bounceMsgs", BehaviourKind::Messages, 6, true, 0x4c},
    {"m1_landMsgs", BehaviourKind::Messages, 8, true, 0x54},
    {"m1_pullCarMsgs", BehaviourKind::Messages, 10, true, 0x5c},
    {"m1_killCarMsgs", BehaviourKind::Messages, 12, true, 0x64},
};
constexpr BehaviourField k_dp_torpedo[] = {  // 0x331ba0
    {"m1_damage", BehaviourKind::Float, 29, true, 0x34},
    {"soundHitWorld", BehaviourKind::Sound, 26, true, 0x38},
    {"soundHitCar", BehaviourKind::Sound, 28, true, 0x40},
    {"m1_SlicedPack", BehaviourKind::PackName, 25, true, 0x48},
    {"m1_TunnelPiece0", BehaviourKind::PackName, 19, true, 0x50},
    {"m1_smokeEmmisions", BehaviourKind::PackName, 20, true, 0x58},
    {"isSaw", BehaviourKind::Bool, 27, true, 0x60},
};
constexpr BehaviourField k_dp_weaponBoxingGloves[] = {  // 0x331f90
    {"m1_startAmmo", BehaviourKind::Int, 1, true, 0x60},
    {"m1_impulse", BehaviourKind::Float, 3, true, 0x64},
    {"m1_maxAltHits", BehaviourKind::Int, 9, true, 0x68},
    {"m1_altHitDecayTime", BehaviourKind::Float, 10, true, 0x6c},
    {"m1_smackFx", BehaviourKind::PackName, 4, true, 0x70},
    {"m1_soundHitSwing", BehaviourKind::Sound, 5, true, 0x78},
    {"m1_soundHitCar", BehaviourKind::Sound, 6, true, 0x80},
    {"m1_soundHitWorld", BehaviourKind::Sound, 7, true, 0x88},
    {"m1_soundMissed", BehaviourKind::Sound, 8, true, 0x90},
};
constexpr BehaviourField k_dp_weaponVacuum[] = {  // 0x332e10
    {"isWoodChipper", BehaviourKind::Bool, 29, true, 0x60},
    {"m1_rearTube", BehaviourKind::PackName, 27, true, 0x64},
    {"defaultChips", BehaviourKind::PackName, 28, true, 0x6c},
    {"m1_shrinkTime", BehaviourKind::Float, 26, true, 0x74},
    {"m1_startingChipTime", BehaviourKind::Float, 1, true, 0x78},
    {"m1_minChipTime", BehaviourKind::Float, 2, true, 0x7c},
    {"m1_pullTime", BehaviourKind::Float, 3, true, 0x80},
    {"m1_pullCarMsgs", BehaviourKind::Messages, 14, true, 0x84},
    {"m1_spitCarMsgs", BehaviourKind::Messages, 15, true, 0x8c},
    {"m1_startChipMsgs", BehaviourKind::Messages, 18, true, 0x94},
    {"m1_stopChipMsgs", BehaviourKind::Messages, 19, true, 0x9c},
};
constexpr BehaviourField k_dwDetachable[] = {  // 0x333860
    {"m_l1_detachSound", BehaviourKind::Sound, 2, true, 0x34},
    {"m_l1_detachLifeTime", BehaviourKind::Float, 3, true, 0x3c},
    {"m_l1_speedThreshold", BehaviourKind::Float, 5, true, 0x40},
    {"m_l1_detachedMsgBatch", BehaviourKind::Messages, 6, true, 0x44},
    {"m_l0_detachedMsgBatch", BehaviourKind::Messages, 7, false, 0x14},
};
constexpr BehaviourField k_dwFireBallHack[] = {  // 0x333920
    {"scale", BehaviourKind::Float, 16, true, 0x4c},
    {"width", BehaviourKind::Float, 17, true, 0x50},
};
constexpr BehaviourField k_dwFlagActuator[] = {  // 0x333a70
    {"WarpSpringKs", BehaviourKind::Float, 1, true, 0x34},
    {"WarpDrag", BehaviourKind::Float, 2, true, 0x38},
    {"WarpAngD", BehaviourKind::Float, 15, true, 0x3c},
    {"WarpAngK", BehaviourKind::Float, 14, true, 0x40},
    {"warpGravityScale", BehaviourKind::Float, 6, true, 0x44},
    {"accScale", BehaviourKind::Float, 7, true, 0x48},
    {"rangeMin", BehaviourKind::Vec3, 8, true, 0x4c},
    {"rangeMax", BehaviourKind::Vec3, 9, true, 0x58},
    {"secondFreq", BehaviourKind::Float, 11, true, 0x64},
    {"secondDamp", BehaviourKind::Float, 12, true, 0x68},
    {"rootDof", BehaviourKind::Int, 13, true, 0x6c},
};
constexpr BehaviourField k_dwSmokeExplode[] = {  // 0x333c80
    {"scale", BehaviourKind::Float, 1, true, 0x34},
    {"hasStalk", BehaviourKind::Bool, 2, true, 0x38},
    {"smokeId", BehaviourKind::Byte, 5, true, 0x39},
};
constexpr BehaviourField k_dwSmokeTrail[] = {  // 0x333cc0
    {"smokeId", BehaviourKind::Byte, 7, true, 0x34},
    {"scale", BehaviourKind::Float, 5, true, 0x38},
};
constexpr BehaviourField k_dwStateAttack[] = {  // 0x333e00
    {"radius", BehaviourKind::Float, 1, true, 0x4c},
    {"mode", BehaviourKind::Int, 2, true, 0x50},
};
constexpr BehaviourField k_dwStateDragMe[] = {  // 0x333f60
    {"target", BehaviourKind::Vec3, 1, false, 0x1c},
    {"targetDir", BehaviourKind::Vec3, 6, false, 0x28},
    {"targetPack", BehaviourKind::Reference, 3, false, 0x34},
    {"enterTarget", BehaviourKind::Messages, 4, false, 0x3c},
    {"leaveTarget", BehaviourKind::Messages, 5, false, 0x44},
    {"targetTeam", BehaviourKind::Byte, 7, true, 0x4c},
    {"sourceTeam", BehaviourKind::Byte, 8, true, 0x4d},
    {"targetIsMe", BehaviourKind::Bool, 9, true, 0x4e},
    {"nukeTarget", BehaviourKind::Bool, 10, true, 0x4f},
    {"getSource", BehaviourKind::Messages, 11, true, 0x50},
    {"dropSource", BehaviourKind::Messages, 12, true, 0x58},
};
constexpr BehaviourField k_dwStateWander[] = {  // 0x3342e0
    {"m1_toRandomScale", BehaviourKind::Float, 1, true, 0x4c},
    {"m1_toPlayerScale", BehaviourKind::Bool, 2, true, 0x50},
    {"m1_toTeamScale", BehaviourKind::Float, 3, true, 0x54},
    {"m1_toTeamAlignmentScale", BehaviourKind::Float, 4, true, 0x58},
    {"m1_decrowdTeamScale", BehaviourKind::Float, 5, true, 0x5c},
    {"m1_maxRandom", BehaviourKind::Float, 6, true, 0x60},
    {"m1_teamRanges", BehaviourKind::FloatPair, 7, true, 0x64},
    {"m0_wanderC", BehaviourKind::Vec3, 8, false, 0x1c},
    {"m0_wanderR", BehaviourKind::Float, 9, false, 0x28},
};
constexpr BehaviourField k_dw_weaponBat[] = {  // 0x333530
    {"m1_MaxUses", BehaviourKind::Int, 1, true, 0x60},
    {"m1_Impulse", BehaviourKind::Float, 10, true, 0x64},
    {"isBat", BehaviourKind::Bool, 11, true, 0x68},
    {"isHandHeld", BehaviourKind::Bool, 13, true, 0x69},
    {"sliceCar", BehaviourKind::PackName, 12, true, 0x6c},
    {"m1_SoundSwing", BehaviourKind::Sound, 3, true, 0x74},
    {"m1_SoundHitWorld", BehaviourKind::Sound, 4, true, 0x7c},
    {"m1_SoundHitCar", BehaviourKind::Sound, 5, true, 0x84},
    {"m1_HitFx", BehaviourKind::PackName, 7, true, 0x8c},
};
constexpr BehaviourField k_jh_Attachment[] = {  // 0x335210
    {"m1_attachmentPid", BehaviourKind::PackName, 1, true, 0x34},
    {"m1_autoAttach", BehaviourKind::Bool, 2, true, 0x3c},
};
constexpr BehaviourField k_jh_BroadsideController[] = {  // 0x33edc0
    {"m1_cannonPid", BehaviourKind::PackName, 1, true, 0x60},
    {"m1_startAmmo", BehaviourKind::Int, 2, true, 0x68},
    {"m1_reloadTime", BehaviourKind::Float, 3, true, 0x6c},
    {"m1_chainFireDelay", BehaviourKind::Float, 13, true, 0x70},
    {"m1_chainFireAmmoCost", BehaviourKind::Float, 14, true, 0x74},
    {"m1_buzzerDelay", BehaviourKind::Float, 4, true, 0x78},
    {"m1_buzzerSound", BehaviourKind::Sound, 5, true, 0x7c},
    {"m1_cannonSeparation", BehaviourKind::Float, 6, true, 0x84},
    {"m1_cannonFireTimeOffset", BehaviourKind::Float, 7, true, 0x88},
    {"m1_aimSignalId", BehaviourKind::Int, 9, true, 0x8c},
    {"m1_targetCylinderRadius", BehaviourKind::Float, 10, true, 0x90},
    {"m1_maxAimAngle", BehaviourKind::Float, 11, true, 0x94},
    {"m1_fireRumble", BehaviourKind::Vec3, 12, true, 0x98},
    {"m1_fireMsgs", BehaviourKind::Messages, 8, true, 0xa4},
};
constexpr BehaviourField k_jh_Bullet[] = {  // 0x33d200
    {"m1_damage", BehaviourKind::Float, 22, true, 0x34},
    {"m1_scoreId", BehaviourKind::Int, 23, true, 0x38},
    {"m1_dieOnImpact", BehaviourKind::Bool, 18, true, 0x3c},
    {"m1_angularNoise", BehaviourKind::Float, 19, true, 0x40},
    {"m1_bulletHole", BehaviourKind::PackName, 20, true, 0x44},
    {"m1_bulletHoleCar", BehaviourKind::PackName, 26, true, 0x4c},
    {"m1_bulletHoleChance", BehaviourKind::Float, 24, true, 0x54},
    {"m1_bulletHoleLife", BehaviourKind::Float, 21, true, 0x58},
    {"m1_ricochetChance", BehaviourKind::Float, 4, true, 0x5c},
    {"m1_ricochetSound00", BehaviourKind::Sound, 5, true, 0x60},
    {"m1_ricochetSound01", BehaviourKind::Sound, 6, true, 0x68},
    {"m1_ricochetSound02", BehaviourKind::Sound, 7, true, 0x70},
    {"m1_hitCarSound00", BehaviourKind::Sound, 11, true, 0x78},
    {"m1_hitCarSound01", BehaviourKind::Sound, 8, true, 0x80},
    {"m1_hitCarSound02", BehaviourKind::Sound, 9, true, 0x88},
    {"m1_hitCarSound03", BehaviourKind::Sound, 10, true, 0x90},
    {"m1_hitMsgs", BehaviourKind::Messages, 12, true, 0x98},
    {"m1_destroyCarMsgs", BehaviourKind::Messages, 14, true, 0xa0},
};
constexpr BehaviourField k_jh_Catapult[] = {  // 0x349670
    {"m1_onlyCars", BehaviourKind::Bool, 1, true, 0x34},
    {"m1_cancelCollisions", BehaviourKind::Bool, 2, true, 0x35},
    {"m1_autoReload", BehaviourKind::Bool, 19, true, 0x36},
    {"m1_launchSensorId", BehaviourKind::Int, 3, true, 0x38},
    {"m1_launchDofSignalId", BehaviourKind::Int, 4, true, 0x3c},
    {"m1_readyAngle", BehaviourKind::Float, 5, true, 0x40},
    {"m1_firedAngle", BehaviourKind::Float, 6, true, 0x44},
    {"m1_firingTime", BehaviourKind::Float, 7, true, 0x48},
    {"m1_stayFiredTime", BehaviourKind::Float, 8, true, 0x4c},
    {"m1_readyingTime", BehaviourKind::Float, 9, true, 0x50},
    {"m1_bendFactor", BehaviourKind::Float, 10, true, 0x54},
    {"m1_thresholdDistance", BehaviourKind::Float, 11, true, 0x58},
    {"m1_launchRumble", BehaviourKind::Vec3, 18, true, 0x5c},
    {"m1_startFiringMsgs", BehaviourKind::Messages, 12, true, 0x68},
    {"m1_startFiredMsgs", BehaviourKind::Messages, 13, true, 0x70},
    {"m1_startReadyingMsgs", BehaviourKind::Messages, 14, true, 0x78},
    {"m1_startReadyMsgs", BehaviourKind::Messages, 15, true, 0x80},
    {"m0_target", BehaviourKind::Vec3, 16, false, 0x14},
    {"m0_horizontalLaunchSpeed", BehaviourKind::Float, 17, false, 0x20},
};
constexpr BehaviourField k_jh_CloakingDevice[] = {  // 0x33f150
    {"m1_cloakerPid", BehaviourKind::PackName, 11, true, 0x60},
    {"m1_startAmmo", BehaviourKind::Int, 1, true, 0x68},
    {"m1_cloakTime", BehaviourKind::Float, 2, true, 0x6c},
    {"m1_fullCloakTime", BehaviourKind::Float, 3, true, 0x70},
    {"m1_cloakAlpha", BehaviourKind::Float, 4, true, 0x74},
    {"m1_fullCloakAlpha", BehaviourKind::Float, 5, true, 0x78},
    {"m1_cloakOnMsgs", BehaviourKind::Messages, 6, true, 0x7c},
    {"m1_cloakOffMsgs", BehaviourKind::Messages, 7, true, 0x84},
    {"m1_fullCloakOnMsgs", BehaviourKind::Messages, 8, true, 0x8c},
    {"m1_fullCloakOffMsgs", BehaviourKind::Messages, 9, true, 0x94},
};
constexpr BehaviourField k_jh_Crossbow[] = {  // 0x33fb20
    {"m1_projectilePid", BehaviourKind::PackName, 1, true, 0x60},
    {"m1_projectileFuncId", BehaviourKind::Int, 2, true, 0x68},
    {"m1_startAmmo", BehaviourKind::Int, 3, true, 0x6c},
    {"m1_reloadDelay", BehaviourKind::Float, 4, true, 0x70},
    {"m1_alternateReloadDelay", BehaviourKind::Float, 14, true, 0x74},
    {"m1_loadLc", BehaviourKind::Vec3, 5, true, 0x78},
    {"m1_launchVelocity", BehaviourKind::Float, 6, true, 0x84},
    {"m1_aimVelocity", BehaviourKind::Float, 7, true, 0x88},
    {"m1_centerVelocity", BehaviourKind::Float, 8, true, 0x8c},
    {"m1_recoilThrust", BehaviourKind::Float, 9, true, 0x90},
    {"m1_inflateTime", BehaviourKind::Float, 10, true, 0x94},
    {"m1_loadInflateTime", BehaviourKind::Float, 11, true, 0x98},
    {"m1_loadMsgs", BehaviourKind::Messages, 12, true, 0x9c},
    {"m1_fireMsgs", BehaviourKind::Messages, 13, true, 0xa4},
};
constexpr BehaviourField k_jh_DamageMessenger[] = {  // 0x34bce0
    {"m1_threshold", BehaviourKind::Float, 1, true, 0x34},
    {"m1_damageMsgs", BehaviourKind::Messages, 2, true, 0x38},
    {"m1_healMsgs", BehaviourKind::Messages, 3, true, 0x40},
};
constexpr BehaviourField k_jh_DamageNode[] = {  // 0x34c000
    {"m1_isRoot", BehaviourKind::Bool, 8, true, 0x34},
    {"m1_weight", BehaviourKind::Int, 1, true, 0x38},
    {"m1_breakPids", BehaviourKind::Messages, 2, true, 0x3c},
    {"m1_broken", BehaviourKind::Bool, 3, true, 0x44},
    {"m1_detachable", BehaviourKind::Bool, 4, true, 0x45},
    {"m1_lockParentFrame", BehaviourKind::Bool, 9, true, 0x46},
    {"m1_postDetachLife", BehaviourKind::Float, 5, true, 0x48},
    {"m1_tossVLin", BehaviourKind::FloatPair, 6, true, 0x4c},
    {"m1_tossVAng", BehaviourKind::FloatPair, 7, true, 0x54},
};
constexpr BehaviourField k_jh_ElectricShock[] = {  // 0x33da40
    {"m1_damage", BehaviourKind::Float, 9, true, 0x34},
    {"m1_scoreId", BehaviourKind::Int, 11, true, 0x38},
    {"m1_scoreRate", BehaviourKind::Float, 14, true, 0x3c},
    {"m1_lifeTime", BehaviourKind::Float, 1, true, 0x40},
    {"m1_speedScale", BehaviourKind::Float, 2, true, 0x44},
    {"m1_boltTexture", BehaviourKind::Texture, 3, true, 0x48},
    {"m1_maxJitter", BehaviourKind::Float, 4, true, 0x50},
    {"m1_maxScaleOffset", BehaviourKind::Float, 13, true, 0x54},
    {"m1_boltCount", BehaviourKind::Int, 5, true, 0x58},
    {"m1_boltWidth", BehaviourKind::Float, 6, true, 0x5c},
    {"m1_boltTesselation", BehaviourKind::Int, 7, true, 0x60},
    {"m1_boltScatterR", BehaviourKind::Vec3, 8, true, 0x64},
    {"m1_cinderFxPid", BehaviourKind::PackName, 12, true, 0x70},
};
constexpr BehaviourField k_jh_Exploder[] = {  // 0x336d70
    {"m1_explosionPid", BehaviourKind::PackName, 1, true, 0x34},
    {"m1_sleepTime", BehaviourKind::Float, 6, true, 0x3c},
    {"m1_destroyPack", BehaviourKind::Bool, 7, true, 0x40},
    {"m1_damageRootCar", BehaviourKind::Bool, 8, true, 0x41},
    {"m1_doRayTrace", BehaviourKind::Bool, 10, true, 0x42},
    {"m1_fragile", BehaviourKind::Bool, 11, true, 0x43},
    {"m1_maxImpactSpeed", BehaviourKind::Float, 12, true, 0x44},
    {"m1_maxImpactMass", BehaviourKind::Float, 13, true, 0x48},
    {"m1_canChainReact", BehaviourKind::Bool, 15, true, 0x4c},
};
constexpr BehaviourField k_jh_Explosion[] = {  // 0x337140
    {"m1_damage", BehaviourKind::Float, 16, true, 0x34},
    {"m1_explosionSound", BehaviourKind::Sound, 1, true, 0x38},
    {"m1_force", BehaviourKind::Float, 3, true, 0x40},
    {"m1_radius", BehaviourKind::Float, 5, true, 0x44},
    {"m1_damageRadius", BehaviourKind::Float, 6, true, 0x48},
    {"m1_reorient", BehaviourKind::Bool, 7, true, 0x4c},
    {"m1_growTime", BehaviourKind::Float, 8, true, 0x50},
    {"m1_forceScoreId", BehaviourKind::Int, 12, true, 0x54},
    {"m1_damageScoreId", BehaviourKind::Int, 4, true, 0x58},
    {"m1_damageRumble", BehaviourKind::Vec3, 14, true, 0x5c},
    {"m1_forceRumble", BehaviourKind::Vec3, 15, true, 0x68},
    {"m1_doRayTrace", BehaviourKind::Bool, 9, true, 0x74},
    {"m1_ownerImmuneToForce", BehaviourKind::Bool, 13, true, 0x75},
    {"m1_ownerImmuneToDamage", BehaviourKind::Bool, 11, true, 0x76},
    {"m1_hitGroundMsgs", BehaviourKind::Messages, 10, true, 0x78},
};
constexpr BehaviourField k_jh_FlightController[] = {  // 0x33fd90
    {"m1_startAmmo", BehaviourKind::Float, 1, true, 0x60},
    {"m1_thrustInSignalId", BehaviourKind::Int, 15, true, 0x64},
    {"m1_ammoBurnRates", BehaviourKind::Vec3, 18, true, 0x68},
    {"m1_triggerMsgs", BehaviourKind::Messages, 14, true, 0x74},
};
constexpr BehaviourField k_jh_GatlingGun[] = {  // 0x3405a0
    {"m1_startAmmo", BehaviourKind::Int, 1, true, 0x60},
    {"m1_fireSound", BehaviourKind::Sound, 15, true, 0x64},
    {"m1_fireDelay", BehaviourKind::Float, 23, true, 0x6c},
    {"m1_alternateFireDelay", BehaviourKind::Float, 37, true, 0x70},
    {"m1_scatter", BehaviourKind::Float, 38, true, 0x74},
    {"m1_alternateScatter", BehaviourKind::Float, 39, true, 0x78},
    {"m1_pickupDelay", BehaviourKind::Float, 26, true, 0x7c},
    {"m1_shrinkTime", BehaviourKind::Float, 22, true, 0x80},
    {"m1_spinUpTime", BehaviourKind::Float, 24, true, 0x84},
    {"m1_maxSpinRate", BehaviourKind::Float, 2, true, 0x88},
    {"m1_orientSpeed", BehaviourKind::Float, 29, true, 0x8c},
    {"m1_orientLocal", BehaviourKind::Bool, 32, true, 0x90},
    {"m1_bulletPid", BehaviourKind::PackName, 11, true, 0x94},
    {"m1_bulletSpawnPosition", BehaviourKind::Vec3, 12, true, 0x9c},
    {"m1_bulletSpeed", BehaviourKind::Float, 16, true, 0xa8},
    {"m1_bulletSpeedOffset", BehaviourKind::Float, 17, true, 0xac},
    {"m1_shellCasingPid", BehaviourKind::PackName, 3, true, 0xb0},
    {"m1_shellSpitPosition", BehaviourKind::Vec3, 4, true, 0xb8},
    {"m1_shellSpitLinSpeed", BehaviourKind::Vec3, 5, true, 0xc4},
    {"m1_shellSpitLinSpeedOffset", BehaviourKind::Vec3, 6, true, 0xd0},
    {"m1_shellSpitAngSpeed", BehaviourKind::Vec3, 7, true, 0xdc},
    {"m1_shellSpitAngSpeedOffset", BehaviourKind::Vec3, 8, true, 0xe8},
    {"m1_flashPid", BehaviourKind::PackName, 13, true, 0xf4},
    {"m1_flashAttachPosition", BehaviourKind::Vec3, 14, true, 0xfc},
    {"m1_flashBaseRotateSignalId", BehaviourKind::Int, 30, true, 0x108},
    {"m1_flashPlumeRotateSignalId", BehaviourKind::Int, 31, true, 0x10c},
    {"m1_fireRumble", BehaviourKind::FloatPair, 33, true, 0x110},
    {"m1_dynamicTargetSelection", BehaviourKind::Bool, 34, true, 0x118},
    {"m1_trackTargetOutOfCone", BehaviourKind::Bool, 35, true, 0x119},
    {"m1_staticAutoTarget", BehaviourKind::Bool, 36, true, 0x11a},
    {"m1_startFiringMsgs", BehaviourKind::Messages, 27, true, 0x11c},
    {"m1_stopFiringMsgs", BehaviourKind::Messages, 28, true, 0x124},
};
constexpr BehaviourField k_jh_Helicopter[] = {  // 0x341570
    {"m1_startAmmo", BehaviourKind::Float, 1, true, 0x60},
    {"m1_maxForwardThrust", BehaviourKind::Float, 2, true, 0x64},
    {"m1_minUpThrust", BehaviourKind::Float, 3, true, 0x68},
    {"m1_medUpThrust", BehaviourKind::Float, 4, true, 0x6c},
    {"m1_maxUpThrust", BehaviourKind::Float, 5, true, 0x70},
    {"m1_pitchRate", BehaviourKind::Float, 6, true, 0x74},
    {"m1_yawRate", BehaviourKind::Float, 7, true, 0x78},
    {"m1_rollRate", BehaviourKind::Float, 8, true, 0x7c},
    {"m1_invertPitch", BehaviourKind::Bool, 9, true, 0x80},
    {"m1_maxPitch", BehaviourKind::Float, 10, true, 0x84},
    {"m1_stabilizeSpeed", BehaviourKind::Float, 11, true, 0x88},
    {"m1_linDamping", BehaviourKind::Vec3, 12, true, 0x8c},
    {"m1_angDamping", BehaviourKind::Vec3, 13, true, 0x98},
    {"m1_sliceDamage", BehaviourKind::Float, 30, true, 0xa4},
    {"m1_invertedSliceDamage", BehaviourKind::Float, 31, true, 0xa8},
    {"m1_sliceCrepId", BehaviourKind::Int, 14, true, 0xac},
    {"m1_slicePid", BehaviourKind::PackName, 15, true, 0xb0},
    {"m1_sliceVLin", BehaviourKind::Float, 27, true, 0xb8},
    {"m1_sliceVAng", BehaviourKind::Float, 28, true, 0xbc},
    {"m1_planeDScalar", BehaviourKind::Float, 16, true, 0xc0},
    {"m1_killScoreId", BehaviourKind::Int, 17, true, 0xc4},
    {"m1_bladeStartupTime", BehaviourKind::Float, 18, true, 0xc8},
    {"m1_bladeRotateSignalId", BehaviourKind::Int, 19, true, 0xcc},
    {"m1_bladeRotateSpeed", BehaviourKind::Float, 20, true, 0xd0},
    {"m1_bladeBendSignalId", BehaviourKind::Int, 21, true, 0xd4},
    {"m1_bladeBendMax", BehaviourKind::Float, 22, true, 0xd8},
    {"m1_bobThrust", BehaviourKind::Float, 23, true, 0xdc},
    {"m1_bobPeriod", BehaviourKind::Float, 24, true, 0xe0},
    {"m1_sizeTime", BehaviourKind::Float, 25, true, 0xe4},
    {"m1_flightRumble", BehaviourKind::FloatPair, 29, true, 0xe8},
    {"m1_sliceMsgs", BehaviourKind::Messages, 26, true, 0xf0},
    {"m1_fuelWarningSound", BehaviourKind::Sound, 32, true, 0xf8},
};
constexpr BehaviourField k_jh_LaserCannon[] = {  // 0x341a50
    {"m1_laserBoltPid", BehaviourKind::PackName, 1, true, 0x60},
    {"m1_startAmmo", BehaviourKind::Int, 2, true, 0x68},
    {"m1_laserSpeed", BehaviourKind::Float, 3, true, 0x6c},
    {"m1_shotOffset", BehaviourKind::Float, 4, true, 0x70},
    {"m1_fireMsgs", BehaviourKind::Messages, 5, true, 0x74},
    {"m1_laserMuzzleFxPid", BehaviourKind::PackName, 6, true, 0x7c},
    {"m1_restActuateFrequency", BehaviourKind::Float, 9, true, 0x84},
    {"m1_restActuateDamping", BehaviourKind::Float, 10, true, 0x88},
    {"m1_firingActuateFrequency", BehaviourKind::Float, 11, true, 0x8c},
    {"m1_firingActuateDamping", BehaviourKind::Float, 12, true, 0x90},
    {"m1_leftRecoilMotionId", BehaviourKind::Int, 7, true, 0x94},
    {"m1_rightRecoilMotionId", BehaviourKind::Int, 8, true, 0x98},
};
constexpr BehaviourField k_jh_LightningGun[] = {  // 0x342100
    {"m1_startAmmo", BehaviourKind::Float, 1, true, 0x60},
    {"m1_minOnTime", BehaviourKind::Float, 2, true, 0x64},
    {"m1_minLethalOnTime", BehaviourKind::Float, 3, true, 0x68},
    {"m1_shotCostScale", BehaviourKind::Float, 4, true, 0x6c},
    {"m1_lethalShotCostScale", BehaviourKind::Float, 5, true, 0x70},
    {"m1_boltTexture", BehaviourKind::Texture, 7, true, 0x74},
    {"m1_lethalBoltTexture", BehaviourKind::Texture, 8, true, 0x7c},
    {"m1_shockFxPid", BehaviourKind::PackName, 21, true, 0x84},
    {"m1_lethalShockFxPid", BehaviourKind::PackName, 28, true, 0x8c},
    {"m1_cinderFxPid", BehaviourKind::PackName, 9, true, 0x94},
    {"m1_onMsgs", BehaviourKind::Messages, 10, true, 0x9c},
    {"m1_offMsgs", BehaviourKind::Messages, 11, true, 0xa4},
    {"m1_lethalOnMsgs", BehaviourKind::Messages, 12, true, 0xac},
    {"m1_lethalOffMsgs", BehaviourKind::Messages, 13, true, 0xb4},
    {"m1_boltLength", BehaviourKind::Float, 26, true, 0xbc},
    {"m1_boltTesselation", BehaviourKind::Int, 14, true, 0xc0},
    {"m1_boltScatterR", BehaviourKind::Vec3, 15, true, 0xc4},
    {"m1_maxFingers", BehaviourKind::Int, 16, true, 0xd0},
    {"m1_boltWidth", BehaviourKind::Float, 17, true, 0xd4},
    {"m1_lethalBoltWidth", BehaviourKind::Float, 18, true, 0xd8},
    {"m1_sparkWidth", BehaviourKind::Float, 19, true, 0xdc},
    {"m1_sparkScatterR", BehaviourKind::Vec3, 20, true, 0xe0},
    {"m1_victimPush", BehaviourKind::Float, 25, true, 0xec},
    {"m1_victimPopup", BehaviourKind::Float, 22, true, 0xf0},
    {"m1_victimMaxPopup", BehaviourKind::Float, 24, true, 0xf4},
    {"m1_victimTilt", BehaviourKind::Float, 23, true, 0xf8},
    {"m1_victimLethalForceScale", BehaviourKind::Float, 27, true, 0xfc},
};
constexpr BehaviourField k_jh_Liquid[] = {  // 0x337c80
    {"m1_kDLin", BehaviourKind::Float, 28, true, 0x34},
    {"m1_kDAng", BehaviourKind::Float, 29, true, 0x38},
    {"m1_bouyancyForce", BehaviourKind::Float, 3, true, 0x3c},
    {"m1_depthGain", BehaviourKind::Float, 26, true, 0x40},
    {"m1_pushDistance", BehaviourKind::Float, 4, true, 0x44},
    {"m1_controlCar", BehaviourKind::Bool, 27, true, 0x48},
    {"m1_carThrust", BehaviourKind::Float, 12, true, 0x4c},
    {"m1_carTurn", BehaviourKind::Float, 13, true, 0x50},
    {"m1_allowSubmergedCamera", BehaviourKind::Bool, 17, true, 0x54},
    {"m1_cameraFloatDistance", BehaviourKind::Float, 18, true, 0x58},
    {"m1_allowSinking", BehaviourKind::Bool, 19, true, 0x5c},
    {"m1_sinkDepth", BehaviourKind::Float, 20, true, 0x60},
    {"m1_neverSinkFlags", BehaviourKind::Bool, 24, true, 0x64},
    {"m1_attachPid", BehaviourKind::PackName, 22, true, 0x68},
    {"m1_attachPackCheckDelay", BehaviourKind::Float, 23, true, 0x70},
    {"m1_splashFxPid", BehaviourKind::PackName, 21, true, 0x74},
    {"m1_clampFxToSurface", BehaviourKind::Bool, 25, true, 0x7c},
    {"m1_bubbleTexture", BehaviourKind::Texture, 35, true, 0x80},
    {"m1_bubbleGvMins", BehaviourKind::FloatPair, 31, true, 0x88},
    {"m1_bubbleGain", BehaviourKind::Float, 32, true, 0x90},
    {"m1_maxBubbles", BehaviourKind::Int, 33, true, 0x94},
    {"m1_maxBubblesPerFrame", BehaviourKind::Int, 34, true, 0x98},
    {"m1_enterMsgs", BehaviourKind::Messages, 8, true, 0x9c},
    {"m1_exitMsgs", BehaviourKind::Messages, 9, true, 0xa4},
    {"m1_immersedMsgFreq", BehaviourKind::Float, 16, true, 0xac},
    {"m1_immersedMsgs", BehaviourKind::Messages, 14, true, 0xb0},
    {"m0_enterMsgs", BehaviourKind::Messages, 10, false, 0x14},
    {"m0_exitMsgs", BehaviourKind::Messages, 11, false, 0x1c},
    {"m0_immersedMsgs", BehaviourKind::Messages, 15, false, 0x24},
    {"m1_shadeMap", BehaviourKind::Texture, 36, true, 0xb8},
};
constexpr BehaviourField k_jh_MetadataFlagger[] = {  // 0x3387a0
    {"m1_canFly", BehaviourKind::Bool, 1, true, 0x34},
    {"m1_canJump", BehaviourKind::Bool, 2, true, 0x35},
    {"m1_canSwim", BehaviourKind::Bool, 11, true, 0x36},
    {"m1_canSink", BehaviourKind::Bool, 3, true, 0x37},
    {"m1_canBurn", BehaviourKind::Bool, 10, true, 0x38},
    {"m1_canTunnel", BehaviourKind::Bool, 4, true, 0x39},
    {"m1_shatterShouldIgnore", BehaviourKind::Bool, 9, true, 0x3a},
};
constexpr BehaviourField k_jh_Mortar[] = {  // 0x342b00
    {"m1_shellPid", BehaviourKind::PackName, 1, true, 0x60},
    {"m1_pitchSignalId", BehaviourKind::Int, 14, true, 0x68},
    {"m1_yawSignalId", BehaviourKind::Int, 15, true, 0x6c},
    {"m1_yawRange", BehaviourKind::FloatPair, 17, true, 0x70},
    {"m1_pitchRange", BehaviourKind::FloatPair, 18, true, 0x78},
    {"m1_defaultTargetLc", BehaviourKind::Vec3, 2, true, 0x80},
    {"m1_flightTime", BehaviourKind::Float, 13, true, 0x8c},
    {"m1_fireDelay", BehaviourKind::Float, 12, true, 0x90},
    {"m1_reloadTime", BehaviourKind::Float, 3, true, 0x94},
    {"m1_startAmmo", BehaviourKind::Int, 4, true, 0x98},
    {"m1_shrinkTime", BehaviourKind::Float, 5, true, 0x9c},
    {"m1_abortBuzzerDelay", BehaviourKind::Float, 6, true, 0xa0},
    {"m1_fireRumble", BehaviourKind::Vec3, 16, true, 0xa4},
    {"m1_loadSound", BehaviourKind::Sound, 7, true, 0xb0},
    {"m1_fireSound", BehaviourKind::Sound, 8, true, 0xb8},
    {"m1_playerFireSound", BehaviourKind::Sound, 20, true, 0xc0},
    {"m1_abortSound", BehaviourKind::Sound, 9, true, 0xc8},
    {"m1_chainFireDelay", BehaviourKind::Float, 21, true, 0xd0},
    {"m1_chainFireOffset", BehaviourKind::Float, 22, true, 0xd4},
    {"m1_fireMsgs", BehaviourKind::Messages, 10, true, 0xd8},
    {"m1_atTargetMsgs", BehaviourKind::Messages, 19, true, 0xe0},
};
constexpr BehaviourField k_jh_NuclearMine[] = {  // 0x33de50
    {"m1_armTime", BehaviourKind::Float, 10, true, 0x34},
    {"m1_fuseTime", BehaviourKind::Float, 1, true, 0x38},
    {"m1_fuseSparkPid", BehaviourKind::PackName, 6, true, 0x3c},
    {"m1_fuseSparkCount", BehaviourKind::Int, 11, true, 0x44},
    {"m1_sparkSpeedBase", BehaviourKind::Vec3, 7, true, 0x48},
    {"m1_sparkSpeedOffset", BehaviourKind::Vec3, 8, true, 0x54},
    {"m1_stabilizeSpeed", BehaviourKind::Float, 12, true, 0x60},
    {"m1_stickLinKd", BehaviourKind::Vec3, 13, true, 0x64},
    {"m1_stickAngKd", BehaviourKind::Vec3, 16, true, 0x70},
    {"m1_rollSignalId", BehaviourKind::Int, 14, true, 0x7c},
    {"m1_activateMessages", BehaviourKind::Messages, 2, true, 0x80},
    {"m1_detonateMessages", BehaviourKind::Messages, 3, true, 0x88},
};
constexpr BehaviourField k_jh_NuclearMineLayer[] = {  // 0x342da0
    {"m1_minePid", BehaviourKind::PackName, 1, true, 0x60},
    {"m1_mineFuncId", BehaviourKind::Int, 2, true, 0x68},
    {"m1_loadLc", BehaviourKind::Vec3, 3, true, 0x6c},
    {"m1_loadZYX", BehaviourKind::Vec3, 4, true, 0x78},
    {"m1_launchV", BehaviourKind::Float, 5, true, 0x84},
    {"m1_rotateSignalId", BehaviourKind::Int, 7, true, 0x88},
};
constexpr BehaviourField k_jh_PineappleGrenade[] = {  // 0x33e160
    {"m1_fuseTime", BehaviourKind::Float, 1, true, 0x34},
    {"m1_fuseTimeOffset", BehaviourKind::Float, 9, true, 0x38},
    {"m1_handlePid", BehaviourKind::PackName, 2, true, 0x3c},
    {"m1_handleAttachPos", BehaviourKind::Vec3, 3, true, 0x44},
    {"m1_handleLaunchTime", BehaviourKind::Float, 4, true, 0x50},
    {"m1_handleLinLaunch", BehaviourKind::Vec3, 5, true, 0x54},
    {"m1_handleAngLaunch", BehaviourKind::Vec3, 6, true, 0x60},
    {"m1_bounceThreshold", BehaviourKind::Float, 7, true, 0x6c},
    {"m1_bounceSound", BehaviourKind::Sound, 8, true, 0x70},
};
constexpr BehaviourField k_jh_RibbonTrail[] = {  // 0x344250
    {"m1_numPoints", BehaviourKind::Int, 1, true, 0x34},
    {"m1_pointRate", BehaviourKind::Float, 8, true, 0x38},
    {"m1_color", BehaviourKind::Vec3, 2, true, 0x3c},
    {"m1_alpha", BehaviourKind::Float, 3, true, 0x48},
    {"m1_width", BehaviourKind::Float, 4, true, 0x4c},
    {"m1_frontPinch", BehaviourKind::Float, 9, true, 0x50},
    {"m1_frontPinchSegments", BehaviourKind::Int, 10, true, 0x54},
    {"m1_rearPinch", BehaviourKind::Float, 11, true, 0x58},
    {"m1_rearPinchSegments", BehaviourKind::Int, 12, true, 0x5c},
    {"m1_texture", BehaviourKind::Texture, 5, true, 0x60},
    {"m1_textureScale", BehaviourKind::Float, 7, true, 0x68},
    {"m1_textureSpeed", BehaviourKind::Float, 6, true, 0x6c},
};
constexpr BehaviourField k_jh_SeekingMissile[] = {  // 0x33e540
    {"m1_thrust", BehaviourKind::Float, 1, true, 0x34},
    {"m1_torque", BehaviourKind::Float, 2, true, 0x38},
    {"m1_rubberBandLength", BehaviourKind::Float, 18, true, 0x3c},
    {"m1_rubberBandScaleRange", BehaviourKind::FloatPair, 19, true, 0x40},
    {"m1_explodeDistance", BehaviourKind::Float, 6, true, 0x48},
    {"m1_glancingCollisionAngle", BehaviourKind::Float, 14, true, 0x4c},
    {"m1_launchSound", BehaviourKind::Sound, 9, true, 0x50},
    {"m1_trackSound", BehaviourKind::Sound, 10, true, 0x58},
    {"m1_fireMessages", BehaviourKind::Messages, 11, true, 0x60},
    {"m1_targetHelperPid", BehaviourKind::PackName, 12, true, 0x68},
    {"m1_miniMissilePid", BehaviourKind::PackName, 15, true, 0x70},
    {"m1_miniMissileMsgs", BehaviourKind::Messages, 17, true, 0x78},
};
constexpr BehaviourField k_jh_SmokeTrail[] = {  // 0x34c0e0
    {"m1_maxSmoke", BehaviourKind::Int, 17, true, 0x34},
    {"m1_spawnCount", BehaviourKind::Int, 18, true, 0x38},
    {"m1_smokePid", BehaviourKind::PackName, 1, true, 0x3c},
    {"m1_sC", BehaviourKind::Float, 2, true, 0x44},
    {"m1_CO", BehaviourKind::Vec3, 20, true, 0x48},
    {"m1_sCO", BehaviourKind::Float, 19, true, 0x54},
    {"m1_lV", BehaviourKind::Vec3, 3, true, 0x58},
    {"m1_aV", BehaviourKind::Vec3, 4, true, 0x64},
    {"m1_sV", BehaviourKind::Float, 5, true, 0x70},
    {"m1_lVO", BehaviourKind::Vec3, 6, true, 0x74},
    {"m1_aVO", BehaviourKind::Vec3, 7, true, 0x80},
    {"m1_sV0", BehaviourKind::Float, 8, true, 0x8c},
    {"m1_lA", BehaviourKind::Vec3, 9, true, 0x90},
    {"m1_aA", BehaviourKind::Vec3, 10, true, 0x9c},
    {"m1_sA", BehaviourKind::Float, 11, true, 0xa8},
    {"m1_lAO", BehaviourKind::Vec3, 12, true, 0xac},
    {"m1_aAO", BehaviourKind::Vec3, 13, true, 0xb8},
    {"m1_sAO", BehaviourKind::Float, 14, true, 0xc4},
    {"m1_inheritGsv", BehaviourKind::Bool, 15, true, 0xc8},
    {"m1_initialVLocal", BehaviourKind::Bool, 16, true, 0xc9},
};
constexpr BehaviourField k_jh_Spring[] = {  // 0x34c380
    {"m1_jumpVelocity", BehaviourKind::Float, 2, true, 0x60},
    {"m1_jumpAngle", BehaviourKind::Float, 3, true, 0x64},
    {"m1_jumpDelay", BehaviourKind::Float, 5, true, 0x68},
    {"m1_jumpMsgs", BehaviourKind::Messages, 11, true, 0x6c},
    {"m1_landMsgs", BehaviourKind::Messages, 12, true, 0x74},
    {"m1_flattenMsgs", BehaviourKind::Messages, 13, true, 0x7c},
    {"m1_allowPounce", BehaviourKind::Bool, 19, true, 0x84},
    {"m1_pounceAccel", BehaviourKind::Float, 14, true, 0x88},
    {"m1_pounceOffset", BehaviourKind::Vec3, 17, true, 0x8c},
};
constexpr BehaviourField k_rh_flagHud[] = {  // 0x3285e0
    {"l1_killedSprite", BehaviourKind::Texture, 1, true, 0x34},
    {"l1_stunnedSprite", BehaviourKind::Texture, 9, true, 0x3c},
    {"l1_flagSprite", BehaviourKind::Texture, 2, true, 0x44},
    {"l1_carArrowSprite", BehaviourKind::Texture, 3, true, 0x4c},
    {"l1_flagSprite1", BehaviourKind::Texture, 4, true, 0x54},
    {"l1_flagSprite2", BehaviourKind::Texture, 5, true, 0x5c},
    {"l1_flagSprite3", BehaviourKind::Texture, 6, true, 0x64},
    {"l1_flagSprite4", BehaviourKind::Texture, 7, true, 0x6c},
    {"l1_starSprite", BehaviourKind::Texture, 8, true, 0x74},
    {"l1_teamSprite0", BehaviourKind::Texture, 10, true, 0x7c},
    {"l1_teamSprite1", BehaviourKind::Texture, 11, true, 0x84},
    {"healthBarSprite", BehaviourKind::Texture, 12, true, 0x8c},
    {"pickupArrowSprite", BehaviourKind::Texture, 13, true, 0x94},
};
constexpr BehaviourField k_rh_flagRunner[] = {  // 0x3287f0
    {"l1_pickedUpSound", BehaviourKind::Sound, 1, true, 0x34},
    {"l1_thrownSound", BehaviourKind::Sound, 2, true, 0x3c},
    {"l1_coinValue", BehaviourKind::Int, 3, true, 0x44},
};
constexpr BehaviourField k_rh_flagSpawnController[] = {  // 0x328f70
    {"l1_flagPid", BehaviourKind::PackName, 1, true, 0x34},
    {"l1_warningSound", BehaviourKind::Sound, 3, true, 0x3c},
    {"l1_lost4thFlagSound", BehaviourKind::Sound, 4, true, 0x44},
    {"l1_pidPenny", BehaviourKind::PackName, 5, true, 0x4c},
    {"l1_pidNickle", BehaviourKind::PackName, 6, true, 0x54},
    {"l1_pidDime", BehaviourKind::PackName, 7, true, 0x5c},
    {"l0_totalFlags", BehaviourKind::Int, 2, false, 0x14},
};
constexpr BehaviourField k_rh_flagSpawnPoint[] = {  // 0x3291d0
    {"l1_acceptFlags", BehaviourKind::Bool, 3, true, 0x34},
    {"l1_accept1s", BehaviourKind::Bool, 4, true, 0x35},
    {"l1_accept5s", BehaviourKind::Bool, 5, true, 0x36},
    {"l1_accept10s", BehaviourKind::Bool, 6, true, 0x37},
    {"l0_availabilityValue", BehaviourKind::Int, 1, false, 0x14},
    {"l0_forceStartingSpawn", BehaviourKind::Bool, 2, false, 0x18},
};
constexpr BehaviourField k_rh_raceHud[] = {  // 0x32a200
    {"l1_standingX", BehaviourKind::Float, 2, true, 0x34},
    {"l1_standingY", BehaviourKind::Float, 3, true, 0x38},
    {"arrowSprite", BehaviourKind::Texture, 4, true, 0x3c},
    {"raceSprite", BehaviourKind::Texture, 5, true, 0x44},
    {"smackSprite", BehaviourKind::Texture, 6, true, 0x4c},
    {"winnerSprite", BehaviourKind::Texture, 8, true, 0x54},
    {"numberSprite", BehaviourKind::Texture, 9, true, 0x5c},
    {"flagStatusSprite", BehaviourKind::Texture, 10, true, 0x64},
    {"discSprite", BehaviourKind::Texture, 11, true, 0x6c},
    {"lineSprite", BehaviourKind::Texture, 17, true, 0x74},
    {"emptyViewSprite", BehaviourKind::Texture, 18, true, 0x7c},
    {"slashSprite", BehaviourKind::Texture, 19, true, 0x84},
    {"teamSmackSprite", BehaviourKind::Texture, 20, true, 0x8c},
    {"smackPoints0Sound", BehaviourKind::Sound, 7, true, 0x94},
    {"smackPoints1Sound", BehaviourKind::Sound, 12, true, 0x9c},
    {"smackPoints2Sound", BehaviourKind::Sound, 13, true, 0xa4},
    {"smackRankSound", BehaviourKind::Sound, 14, true, 0xac},
    {"raceGateSound", BehaviourKind::Sound, 15, true, 0xb4},
    {"raceRankSound", BehaviourKind::Sound, 16, true, 0xbc},
};
constexpr BehaviourField k_rh_unlockedWeaponSpawn[] = {  // 0x32adb0
    {"l1_00_MortarPid", BehaviourKind::PackName, 2, true, 0x34},
    {"l1_01_SwordPid", BehaviourKind::PackName, 3, true, 0x3c},
    {"l1_02_AxePid", BehaviourKind::PackName, 4, true, 0x44},
    {"l1_03_BaseballBatPid", BehaviourKind::PackName, 5, true, 0x4c},
    {"l1_04_GrenadePid", BehaviourKind::PackName, 6, true, 0x54},
    {"l1_05_BoxingGlovesPid", BehaviourKind::PackName, 7, true, 0x5c},
    {"l1_06_BroadsidePid", BehaviourKind::PackName, 8, true, 0x64},
    {"l1_07_ChainGunPid", BehaviourKind::PackName, 9, true, 0x6c},
    {"l1_08_ChainSawPid", BehaviourKind::PackName, 10, true, 0x74},
    {"l1_09_ClusterBombsPid", BehaviourKind::PackName, 11, true, 0x7c},
    {"l1_10_CrossbowWithDynamitePid", BehaviourKind::PackName, 12, true, 0x84},
    {"l1_11_WoodchipperPid", BehaviourKind::PackName, 13, true, 0x8c},
    {"l1_12_FlagVacuumPid", BehaviourKind::PackName, 14, true, 0x94},
    {"l1_13_JavelinPid", BehaviourKind::PackName, 15, true, 0x9c},
    {"l1_14_FreezeRayPid", BehaviourKind::PackName, 16, true, 0xa4},
    {"l1_15_HammerPid", BehaviourKind::PackName, 17, true, 0xac},
    {"l1_16_HarpoonPid", BehaviourKind::PackName, 18, true, 0xb4},
    {"l1_17_HelicopterBladesPid", BehaviourKind::PackName, 19, true, 0xbc},
    {"l1_18_SheepGunPid", BehaviourKind::PackName, 20, true, 0xc4},
    {"l1_19_ButcherBladesPid", BehaviourKind::PackName, 21, true, 0xcc},
    {"l1_20_CloakingDevicePid", BehaviourKind::PackName, 22, true, 0xd4},
    {"l1_21_BuzzSawPid", BehaviourKind::PackName, 23, true, 0xdc},
    {"l1_22_NuclearMinePid", BehaviourKind::PackName, 24, true, 0xe4},
    {"l1_23_PersonalWeaponPid", BehaviourKind::PackName, 25, true, 0xec},
    {"l1_24_PortableHolePid", BehaviourKind::PackName, 26, true, 0xf4},
    {"l1_25_RocketBoosterPid", BehaviourKind::PackName, 27, true, 0xfc},
    {"l1_26_SeekingMissilePid", BehaviourKind::PackName, 28, true, 0x104},
    {"l1_27_ShrinkRayPid", BehaviourKind::PackName, 29, true, 0x10c},
    {"l1_28_TommyGunPid", BehaviourKind::PackName, 30, true, 0x114},
    {"l1_29_SpringPid", BehaviourKind::PackName, 31, true, 0x11c},
    {"l1_30_LightningGunPid", BehaviourKind::PackName, 32, true, 0x124},
    {"l1_31_LaserPid", BehaviourKind::PackName, 33, true, 0x12c},
    {"m1_drawTexture", BehaviourKind::Bool, 35, true, 0x134},
    {"healthPoints", BehaviourKind::Int, 36, true, 0x138},
    {"isPersonal", BehaviourKind::Bool, 34, false, 0x14},
    {"forceWeapon", BehaviourKind::Byte, 37, false, 0x15},
};
constexpr BehaviourField k_smoosh_handler[] = {  // 0x334ab0
    {"stars_and_birds", BehaviourKind::Messages, 46, true, 0x3c},
    {"chaChingSound", BehaviourKind::Sound, 14, true, 0x44},
    {"reflate_sound", BehaviourKind::Sound, 15, true, 0x4c},
    {"mid_reflate_sound", BehaviourKind::Sound, 16, true, 0x54},
    {"car_hit_car_0", BehaviourKind::Sound, 20, true, 0x5c},
    {"car_hit_car_1", BehaviourKind::Sound, 23, true, 0x64},
    {"car_hit_car_2", BehaviourKind::Sound, 24, true, 0x6c},
    {"car_hit_world_0", BehaviourKind::Sound, 21, true, 0x74},
    {"car_hit_world_1", BehaviourKind::Sound, 25, true, 0x7c},
    {"car_hit_world_2", BehaviourKind::Sound, 26, true, 0x84},
    {"car_hit_world_3", BehaviourKind::Sound, 27, true, 0x8c},
    {"punchCar", BehaviourKind::Sound, 22, true, 0x94},
    {"punchWorld", BehaviourKind::Sound, 28, true, 0x9c},
    {"punchTba", BehaviourKind::Sound, 29, true, 0xa4},
    {"ball_hit_car", BehaviourKind::Sound, 30, true, 0xac},
    {"pidExplosion", BehaviourKind::PackName, 36, true, 0xb4},
    {"pidSmokeGrey", BehaviourKind::PackName, 45, true, 0xbc},
    {"pidSmokeBrown", BehaviourKind::PackName, 37, true, 0xc4},
    {"pidSmokeWhite", BehaviourKind::PackName, 38, true, 0xcc},
    {"pidStar", BehaviourKind::PackName, 39, true, 0xd4},
    {"pidSpark", BehaviourKind::PackName, 55, true, 0xdc},
    {"pidFlame", BehaviourKind::PackName, 57, true, 0xe4},
    {"pidFire", BehaviourKind::PackName, 35, true, 0xec},
    {"pidStun0", BehaviourKind::PackName, 40, true, 0xf4},
    {"pidStun1", BehaviourKind::PackName, 41, true, 0xfc},
    {"pidStun2", BehaviourKind::PackName, 42, true, 0x104},
    {"pidStun3", BehaviourKind::PackName, 43, true, 0x10c},
    {"pidDebris", BehaviourKind::PackName, 44, true, 0x114},
    {"pid_orangeRock0", BehaviourKind::PackName, 47, true, 0x11c},
    {"pid_greyRock0", BehaviourKind::PackName, 48, true, 0x124},
    {"pid_wood0", BehaviourKind::PackName, 49, true, 0x12c},
    {"pid_explode0", BehaviourKind::PackName, 50, true, 0x134},
    {"pid_brownRock0", BehaviourKind::PackName, 56, true, 0x13c},
    {"pid_explode1", BehaviourKind::PackName, 58, true, 0x144},
    {"pid_pebble", BehaviourKind::PackName, 60, true, 0x14c},
    {"pid_ghostFx", BehaviourKind::PackName, 61, true, 0x154},
    {"DestroySoundSmoke", BehaviourKind::Sound, 51, true, 0x15c},
    {"DestroySoundRock", BehaviourKind::Sound, 52, true, 0x164},
    {"DestroySoundWood", BehaviourKind::Sound, 53, true, 0x16c},
    {"DestroySoundSteel", BehaviourKind::Sound, 54, true, 0x174},
    {"DestroySoundGraveStone", BehaviourKind::Sound, 59, true, 0x17c},
    {"soundMisfire", BehaviourKind::Sound, 62, true, 0x184},
    {"soundEventStart", BehaviourKind::Sound, 63, true, 0x18c},
};

constexpr BehaviourClass kChanged[] = {
    {"dp_CarCrusher", 0x33, 0x34, k_dp_CarCrusher},
    {"dp_CustomCar", 0x33, 0x34, k_dp_CustomCar},
    {"dp_IceCube", 0x33, 0x34, k_dp_IceCube},
    {"dp_cinder", 0x33, 0x34, k_dp_cinder},
    {"dp_portableHole", 0x33, 0x34, k_dp_portableHole},
    {"dp_torpedo", 0x33, 0x34, k_dp_torpedo},
    {"dp_weaponBoxingGloves", 0x2d, 0x2e, k_dp_weaponBoxingGloves},
    {"dp_weaponVacuum", 0x2d, 0x2e, k_dp_weaponVacuum},
    {"dwDetachable", 0x33, 0x34, k_dwDetachable},
    {"dwFireBallHack", 0x1e, 0x1f, k_dwFireBallHack},
    {"dwFlagActuator", 0x33, 0x34, k_dwFlagActuator},
    {"dwSmokeExplode", 0x33, 0x34, k_dwSmokeExplode},
    {"dwSmokeTrail", 0x33, 0x34, k_dwSmokeTrail},
    {"dwStateAttack", 0x3f, 0x40, k_dwStateAttack},
    {"dwStateDragMe", 0x3f, 0x40, k_dwStateDragMe},
    {"dwStateFlee", 0x3f, 0x40, {}},
    {"dwStateWander", 0x3f, 0x40, k_dwStateWander},
    {"dw_weaponBat", 0x2d, 0x2e, k_dw_weaponBat},
    {"jh_AlternateFireController", 0x2d, 0x2e, {}},
    {"jh_Attachment", 0x33, 0x34, k_jh_Attachment},
    {"jh_BroadsideController", 0x2d, 0x2e, k_jh_BroadsideController},
    {"jh_Bullet", 0x33, 0x34, k_jh_Bullet},
    {"jh_Catapult", 0x33, 0x34, k_jh_Catapult},
    {"jh_CloakingDevice", 0x2d, 0x2e, k_jh_CloakingDevice},
    {"jh_Crossbow", 0x2d, 0x2e, k_jh_Crossbow},
    {"jh_DamageMessenger", 0x33, 0x34, k_jh_DamageMessenger},
    {"jh_DamageNode", 0x33, 0x34, k_jh_DamageNode},
    {"jh_ElectricShock", 0x33, 0x34, k_jh_ElectricShock},
    {"jh_Exploder", 0x33, 0x34, k_jh_Exploder},
    {"jh_Explosion", 0x33, 0x34, k_jh_Explosion},
    {"jh_FlightController", 0x2d, 0x2e, k_jh_FlightController},
    {"jh_GatlingGun", 0x2d, 0x2e, k_jh_GatlingGun},
    {"jh_Helicopter", 0x2d, 0x2e, k_jh_Helicopter},
    {"jh_LaserCannon", 0x2d, 0x2e, k_jh_LaserCannon},
    {"jh_LightningGun", 0x2d, 0x2e, k_jh_LightningGun},
    {"jh_Liquid", 0x33, 0x34, k_jh_Liquid},
    {"jh_MetadataFlagger", 0x33, 0x34, k_jh_MetadataFlagger},
    {"jh_Mortar", 0x2d, 0x2e, k_jh_Mortar},
    {"jh_NuclearMine", 0x33, 0x34, k_jh_NuclearMine},
    {"jh_NuclearMineLayer", 0x2d, 0x2e, k_jh_NuclearMineLayer},
    {"jh_PineappleGrenade", 0x33, 0x34, k_jh_PineappleGrenade},
    {"jh_RibbonTrail", 0x33, 0x34, k_jh_RibbonTrail},
    {"jh_SeekingMissile", 0x33, 0x34, k_jh_SeekingMissile},
    {"jh_SmokeTrail", 0x33, 0x34, k_jh_SmokeTrail},
    {"jh_Spring", 0x2d, 0x2e, k_jh_Spring},
    {"rh_flagHud", 0x33, 0x34, k_rh_flagHud},
    {"rh_flagRunner", 0x33, 0x34, k_rh_flagRunner},
    {"rh_flagSpawnController", 0x33, 0x34, k_rh_flagSpawnController},
    {"rh_flagSpawnPoint", 0x33, 0x34, k_rh_flagSpawnPoint},
    {"rh_raceHud", 0x33, 0x34, k_rh_raceHud},
    {"rh_unlockedWeaponSpawn", 0x33, 0x34, k_rh_unlockedWeaponSpawn},
    {"smoosh_handler", 0x1c, 0x1d, k_smoosh_handler},
};
// clang-format on

}  // namespace

const BehaviourClass* overdriveBehaviour(std::string_view name) {
    for (const auto& b : kChanged)
        if (b.name == name) return &b;
    return findBehaviour(name);
}

// GCLE69 0x8025b7fc and on. Of 186 field tables 177 are the Xbox's, 5 are of things that are gone, one is a debug display. These three are the PS2's already
const BehaviourClass* gameCubeBehaviour(std::string_view name) {
    return name == "dw_weaponBat" || name == "dwFlagActuator" || name == "jh_BroadsideController" ? overdriveBehaviour(name) : findBehaviour(name);
}

namespace {

uint32_t fieldSignature(std::span<const uint8_t> bytes) {
    uint32_t before = 2166136261u;
    for (auto byte : bytes) before = (before ^ byte) * 16777619u;
    return before;
}

void writeWord(uint8_t* data, uint32_t bits) {
    for (size_t i = 0; i < 4; ++i) data[i] = static_cast<uint8_t>(bits >> (8 * i));
}

// The transform is also the anchor of the attached body. Individual
// wheels on the same car can have identical names but different poses.
void matchAttachment(std::vector<Value>& fields, std::string_view pack) {
    struct Anchor {
        std::string_view name;
        uint32_t before;
        std::array<int8_t, 7> offset;
    };
    static constexpr Anchor anchors[] = {
        {"jhbrain", 0x0d6ad0b4, {0, 0, 0, 0, -1, -2, -2}},
        {"jhbrain", 0x2894951d, {-1, 0, -2, 0, -1, -2, 0}},
        {"jhbrain", 0x2a2d2667, {0, 0, 0, 0, -1, -2, -2}},
        {"jhbrain", 0x3158017b, {0, 0, 0, 0, 0, 0, -2}},
        {"jhbrain", 0x519be2a1, {0, -2, -1, -1, -1, -2, -1}},
        {"jhbrain", 0x717c8d10, {0, 0, 0, 0, 0, 0, -2}},
        {"jhbrain", 0x72cd6837, {0, 0, 0, -1, -1, -1, -1}},
        {"jhbrain", 0x81b208a5, {0, 0, 0, 0, 0, 0, -2}},
        {"jhbrain", 0xaa763347, {0, 0, 0, 0, -1, -2, -2}},
        {"jhbrain", 0xb92d3790, {0, 0, 0, -1, -1, -1, -1}},
        {"jhbrain", 0xce2caad3, {0, 0, 0, -1, -1, -1, -1}},
        {"jhbrain", 0xced1898e, {0, 0, 0, 0, 0, 0, -2}},
        {"jhcountearl", 0x935f19f6, {0, 0, -1, 0, 0, 0, 0}},
        {"jhdominique", 0x0a9769d7, {-6, 0, -1, 0, -2, 0, 0}},
        {"jhdominique", 0x3ffe995e, {-17, 0, -1, 1, 0, -2, 0}},
        {"jhflemming", 0x677e0ed7, {0, 0, 0, -1, 1, 0, 0}},
        {"jhflemming", 0x80d4eba3, {0, -1, 0, -1, 1, 1, 1}},
        {"jhflemming", 0x9715aae7, {0, 1, 0, -1, 0, 0, 0}},
        {"jhfowlmouth", 0x26f9f1c9, {-1, 0, 6, 0, 0, -1, 0}},
        {"jhfowlmouth", 0x6591e810, {0, 0, 4, 0, -1, 0, -1}},
        {"jhfowlmouth", 0x6d186bcc, {0, 0, 0, 0, -1, 0, 0}},
        {"jhfowlmouth", 0x980b6f53, {1, 0, 0, 0, -1, 0, 0}},
        {"jhfowlmouth", 0xb0e5a238, {0, 0, 0, 0, 0, 0, -1}},
        {"jhfowlmouth", 0xb7eb028c, {0, 0, 0, 0, 0, 0, -1}},
        {"jhfowlmouth", 0xec8891fb, {0, 0, 0, 0, 0, -1, 0}},
        {"jhsinder", 0x0ae77a43, {0, 0, 0, -1, 0, 0, -1}},
        {"jhsinder", 0x18f3547a, {0, 0, 0, 0, 0, 0, 1}},
        {"jhtwrecks", 0x026fd190, {0, 0, 0, -1, 0, -1, 1}},
        {"jhwhackangus", 0x45445976, {-1, -1, 0, 0, 0, -1, -1}},
        {"jhwhackangus", 0x99bb042c, {-2, -1, 0, 0, 0, 0, -3}},
    };
    for (auto& field : fields) {
        if (!field.name.empty() || field.offset != 0x0c) continue;
        auto& data = std::get<std::vector<uint8_t>>(field.data);
        if (data.size() < 28) throw FormatError("invalid attachment pose");
        const auto before = fieldSignature({data.data(), 28});
        for (const auto& a : anchors) {
            if (before != a.before || !sameText(pack, a.name)) continue;
            for (size_t i = 0; i < a.offset.size(); ++i) {
                auto* word = data.data() + 4 * i;
                writeWord(word, le32(word) + static_cast<uint32_t>(a.offset[i]));
            }
            return;
        }
    }
}

// PS2 stores slightly different aim cones. The four fields starting at
// +3c are maximum range, horizontal and vertical scales and tolerance.
// Use the original float words to recognise the cone before changing it.
void matchAim(std::vector<Value>& fields, std::string_view pack) {
    struct Cone {
        std::string_view name;
        uint32_t before;
        int x, y, limit;
    };
    static constexpr Cone cones[] = {
        {"dpweaponboxingglovesnew", 0x652b668b,  0,  0, -1},
        {"dwchainsaw0", 0xc6eac3e4, -1, -1, -1},
        {"dwclusterbombcanister", 0x228f19b6, -1, -1, -2},
        {"dwcrossbow", 0xaf9d00cf,  1,  1,  1},
        {"dwgatlinggun", 0xae9cff3c,  1,  1,  1},
        {"dwgrenadelauncher", 0x496bb29b,  2,  2,  3},
        {"dwhelicopter1", 0xdaccf9c3,  1, -1,  1},
        {"dwjavl", 0x305d7014,  0,  0,  0},
        {"dwlasercannon", 0x7eb84aa3, -1, -1, -2},
        {"dwmisslelauncher", 0xddcba764,  1,  0,  0},
        {"dwmortaranim0", 0x3ccc41fb,  1,  1,  4},
        {"dwnuclearminelayer", 0x4cdf1ab8, -1, -1, -2},
        {"dwrocketbooster", 0x72f11bd8,  2,  2,  3},
        {"dwspring", 0xfe2f5900, -1, -1, -1},
        {"dwsword", 0xc6eac3e4, -1, -1, -1},
        {"dwweaponbat", 0x09db7e17, -1, -1, -1},
        {"dwweaponhammer", 0x9bff0213,  0,  0, -2},
        {"dwwoodchipper", 0xb4e36ade,  0,  0,  1},
        {"jhbrain", 0x68de31ba, -1, -1, -2},
        {"jhbtbruno", 0x68de31ba, -1, -1, -2},
        {"jhcountearl", 0x68de31ba, -1, -1, -2},
        {"jhdominique", 0x68de31ba, -1, -1, -2},
        {"jhflemming", 0x68de31ba, -1, -1, -2},
        {"jhfowlmouth", 0x68de31ba, -1, -1, -2},
        {"jhsinder", 0x68de31ba, -1, -1, -2},
        {"jhtwrecks", 0x68de31ba, -1, -1, -2},
        {"jhwhackangus", 0x68de31ba, -1, -1, -2},
    };
    for (auto& field : fields) {
        if (!field.name.empty() || field.offset != 0x34) continue;
        auto& block = std::get<std::vector<uint8_t>>(field.data);
        if (block.size() != 32) throw FormatError("invalid weapon settings");
        auto* data = block.data() + 8;
        const auto before = fieldSignature({data, 16});
        for (const auto& c : cones) {
            if (before != c.before || !sameText(pack, c.name)) continue;
            if (c.name == "dwjavl") {
                // The Javelin has a shorter range and a different cone on HD.
                writeWord(data + 0, std::bit_cast<uint32_t>(32.0f));
                writeWord(data + 4, std::bit_cast<uint32_t>(4.010781f));
                writeWord(data + 8, std::bit_cast<uint32_t>(4.010781f));
                writeWord(data + 12, std::bit_cast<uint32_t>(64.34545f));
            } else {
                writeWord(data + 4, le32(data + 4) + static_cast<uint32_t>(c.x));
                writeWord(data + 8, le32(data + 8) + static_cast<uint32_t>(c.y));
                writeWord(data + 12, le32(data + 12) + static_cast<uint32_t>(c.limit));
            }
            return;
        }
    }
}

// The later car block keeps the drive parameters but omits the Xbox soft-body tuning.
// Only restore the values read by Car::Shared. References still point into the source pack.
void matchCar(std::vector<Value>& fields, std::string_view pack, bool overdriveRules, Layout layout) {
    const bool xbox = layout == Layout::Xbox;
    std::vector<uint8_t>* drive = nullptr;
    std::vector<uint8_t>* control = nullptr;
    for (Value& v : fields) {
        if (!v.name.empty()) continue;
        if (v.offset == 0x34) control = std::get_if<std::vector<uint8_t>>(&v.data);
        if (v.offset == (xbox ? 0x40 : 0x44)) {
            drive = std::get_if<std::vector<uint8_t>>(&v.data);
            v.offset = 0x40;
        }
        if (!xbox && v.offset >= 0x6c && v.offset <= 0x88) v.offset += 0x74;
    }
    if (!drive || drive->size() != (xbox ? 96u : 40u) || !control || control->size() != (xbox ? 8u : 12u))
        throw FormatError("invalid car fields in " + std::string(pack));
    // How much its body leans in the later versions stands at +64 there. It goes to +68, which nothing reads of the Xbox's.
    // rhSkully is Violet's; the GameCube's packs are read under the Xbox's names, too
    const auto car = lowerText(pack);
    float leans = car == "rhwackula" ? 0.5f : car == "rhdominique" ? 0.75f : car == "rhskully" ? 0.875f : 1;
    if (!xbox) {
        std::memcpy(&leans, drive->data() + 32, sizeof leans);
        drive->resize(32);
        drive->resize(160);
    }
    const auto set = [&](size_t offset, float x) {
        auto& bytes = offset < 0x40 ? *control : *drive;
        const size_t at = offset - (offset < 0x40 ? 0x34 : 0x40);
        const auto bits = std::bit_cast<uint32_t>(x);
        for (size_t i = 0; i < 4; ++i) bytes[at + i] = static_cast<uint8_t>(bits >> (8 * i));
    };
    if (overdriveRules || !xbox) set(0x68, leans);
    // The Xbox and Overdrive names for these drivers are paired in LevelData::character.
    struct Setting {
        std::string_view original, later;
        size_t offset;
        float xboxValue, hdValue;
    };
    static constexpr Setting settings[] = {
        {"rhbt", "jhbtbruno", 0x34, 39, 40},
        {"rhbt", "jhbtbruno", 0x38, 40, 35},
        {"rhbt", "jhbtbruno", 0x40, 14, 12},
        {"rhbt", "jhbtbruno", 0x48, 15, 8},
        {"rhdominique", "jhdominique", 0x38, 35, 30},
        {"rhdominique", "jhdominique", 0x40, 16, 14},
        {"rhdominique", "jhdominique", 0x48, 2.85f, 2.5f},
        {"rhshtumpy", "jhsinder", 0x38, 45, 50},
        {"rhshtumpy", "jhsinder", 0x48, 20, 4},
        {"rhkungpow", "jhflemming", 0x34, 50, 55},
        {"rhkungpow", "jhflemming", 0x38, 40, 60},
        {"rhkungpow", "jhflemming", 0x40, 24, 16},
        {"rhkungpow", "jhflemming", 0x48, 2.25f, 2.5f},
        {"rhwackula", "jhcountearl", 0x34, 54, 65},
        {"rhwackula", "jhcountearl", 0x38, 32, 40},
        {"rhchuck", "jhwhackangus", 0x48, 3, 2.5f},
    };
    if (xbox || !overdriveRules)
        for (const auto& s : settings)
            if (car == (xbox ? s.original : s.later)) set(s.offset, overdriveRules ? s.hdValue : s.xboxValue);
    if (layout == Layout::Overdrive && car == "jhcountearl") set(0x48, 2.95f);
    if (xbox) return;

    const auto bend = [&](float rate, float damping, float nod, float air, float accelerate, float brake, float turn) {
        set(0x60, rate), set(0x64, damping), set(0x74, nod), set(0x80, air);
        set(0x98, accelerate), set(0xb0, brake), set(0xc8, turn);
    };
    if (car == "jhbtbruno") {
        bend(4.5f, 0.32f, 0.15f, 0.25f, 0.32f, 0.32f, 0.2f);
        set(0xa4, -0.25f);
    } else if (car == "jhwhackangus") {
        bend(4.5f, 0.32f, 0.1f, 0.25f, 0.2f, 0.16f, 0.1f);
        set(0xa4, -0.125f);
    } else if (car == "jhtwrecks") {
        bend(4, 0.4f, 0.1f, 0.2f, 0.125f, 0.125f, 0.125f);
        set(0xa0, 0.25f), set(0xa4, 0.25f);
    } else if (car == "jhbrain") {
        bend(4, 0.4f, 0.05f, 0.25f, 0.05f, 0, 0.0625f);
    } else if (car == "jhcountearl") {
        bend(3, 0.88f, 0.1f, 0.25f, 0.1f, 0.325f, 0.125f);
    } else if (car == "jhsinder") {
        bend(4, 0.4f, 0.2f, 0.25f, 0, 0.2f, 0.125f);
        set(0x8c, 0.5f), set(0x90, 0.5f), set(0xa0, 0.5f), set(0xa4, 0.8f), set(0xb8, -0.0f);
    } else if (car == "jhviolet" || car == "jhdominique" || car == "jhfowlmouth" || car == "jhflemming") {
        bend(4, 0.4f, 0.1f, 0.25f, 0.1f, 0.1f, 0.125f);
        set(0xa0, 0.5f), set(0xa4, 0.5f);
    } else throw FormatError("no matching car settings for " + std::string(pack));
}

const std::vector<Value>& matchLayout(const BehaviourClass* behaviour, const std::vector<Value>& input,
                                      std::vector<Value>& scratch, bool overdriveRules, std::string_view packName,
                                      uint8_t classId, Layout layout) {
    const bool xbox = layout == Layout::Xbox;
    const auto laterClass = xbox ? 0 : classId;
    // The second SP1 jump aims twenty units higher on the later discs.
    if (xbox == overdriveRules && behaviour && behaviour->name == "jh_TargetedLauncher" && packName.empty()) {
        scratch = std::vector<Value>(input);
        for (auto& field : scratch) {
            if (field.name != "m0_targetPosition") continue;
            auto& at = std::get<Vec3>(field.data);
            if (at == Vec3{-226.0471954f, -144.3771973f, xbox ? -20.f : 0.f}) at[2] = overdriveRules ? 0 : -20;
        }
        return scratch;
    }
    if (xbox == overdriveRules && behaviour && behaviour->name == "jh_TeleportPod" &&
        (sameText(packName, xbox ? "cfSP1TeleporterShort" : "srSP1TeleporterShort") || sameText(packName, "cfSP1Teleporter"))) {
        scratch = std::vector<Value>(input);
        for (auto& field : scratch)
            if (field.name == "m1_forceExitDir") field.data = overdriveRules;
        return scratch;
    }
    // The booster steadies its spin during lift. The later damper leaves translation to the rocket.
    if (xbox && overdriveRules && behaviour && behaviour->name == "jh_ActiveDamper" && sameText(packName, "jhRocketBooster")) {
        scratch = std::vector<Value>(input);
        for (auto& field : scratch) {
            if (field.name == "m1_linearDamping" && std::get<Vec3>(field.data) == Vec3{10, 10, 10}) field.data = Vec3{};
            if (field.name == "m1_angularDamping" && std::get<Vec3>(field.data) == Vec3{5, 5, 5}) field.data = Vec3{30, 30, 30};
        }
        return scratch;
    }
    // What hangs and swings is held by its angle in the later versions. The numbers are those of their discs
    if (xbox && overdriveRules && behaviour && behaviour->name == "dwFlagActuator") {
        const std::string pack = lowerText(packName);
        const bool mounted = pack.starts_with("rhmounted"), skully = pack == "dwskullyanim0", mine = pack == "jhnuclearmine";
        scratch = std::vector<Value>(input);
        float straighten = 0;
        for (const auto& field : scratch)
            if (field.name == "WarpKsAng") straighten = std::get<float>(field.data);
        const bool pole = mounted && straighten == 48;
        for (auto& field : scratch) {
            if (field.name == "WarpKd") field.name = "WarpAngD", field.data = 0.325f;
            else if (field.name == "WarpKsAng")
                field.name = "WarpAngK", field.data = !pole ? 0.125f : pack == "rhmounted01flag" ? 0.35f : pack == "rhmounted04flag" ? 0.25f : 0.325f;
            else if (field.name == "WarpSpringKs" && (pole || skully)) field.data = pole ? 256.0f : 700.0f;
            else if (field.name == "warpGravityScale" && mine) field.data = 0.25f;
        }
        return scratch;
    }
    if (laterClass == kSharedKeyFrame) {
        // PS2 0x1cc450 and 0x1ca6c0. The spring and six control-point
        // floats precede the switches. +5f and +62 are sequence controls
        // absent on Xbox. Leave them in the two unused bytes after signal.
        scratch = std::vector<Value>(input);
        for (auto& value : scratch) {
            if (!value.name.empty() || value.offset != 0x34) continue;
            auto& bytes = std::get<std::vector<uint8_t>>(value.data);
            if (bytes.size() != 48) throw FormatError("invalid later key frame");
            std::rotate(bytes.begin() + 8, bytes.begin() + 40, bytes.end());
            std::rotate(bytes.begin() + 11, bytes.begin() + 12, bytes.begin() + 14);
        }
        return scratch;
    }
    if (classId == 0x37 && (!xbox || overdriveRules)) {
        scratch = std::vector<Value>(input);
        matchCar(scratch, packName, overdriveRules, layout);
        return scratch;
    }
    // l1_rtf_rod (PS2 0x1d6010): two numbers for turns, which none of their rods uses, at +3c and +40, then length +44, colour +48,
    // width +4c and switches +50, against +3c, +44, +48 and +40
    if (laterClass == 0x16) {
        scratch = std::vector<Value>(input);
        for (auto& value : scratch) {
            if (!value.name.empty() || value.offset != 0x34) continue;
            auto& bytes = std::get<std::vector<uint8_t>>(value.data);
            if (bytes.size() != 36) throw FormatError("invalid later rod");
            const std::vector<uint8_t> later(bytes);
            constexpr size_t order[] = {0, 1, 4, 7, 5, 6};
            for (size_t i = 0; i < std::size(order); i++) std::copy_n(later.begin() + static_cast<std::ptrdiff_t>(4 * order[i]), 4, bytes.begin() + static_cast<std::ptrdiff_t>(4 * i));
        }
        return scratch;
    }
    if (laterClass == 0x26) {  // l1_rtf_ai: the planner before skill grew by a word
        scratch = std::vector<Value>(input);
        for (auto& value : scratch)
            if (value.name.empty() && value.offset == 0x34) {
                auto& words = std::get<std::vector<uint8_t>>(value.data);
                if (words.size() != 44) throw FormatError("invalid later planner");
                // PS2 0x1d2450 adds a team factor at +54. The two
                // words of switches follow at +58 and +5c.
                words.erase(words.begin() + 0x20, words.begin() + 0x24);
            } else if (value.name.empty() && value.offset == 0x60) value.offset = 0x5c;
        return scratch;
    }
    if (laterClass == 0x27) {  // rtf_ai: the later instance omits these event lists
        scratch = std::vector<Value>(input);
        for (uint16_t offset = 0x94; offset <= 0xac; offset += 4) scratch.push_back({{}, offset, References{}});
        return scratch;
    }
    const bool aim = laterClass == 0x2d && layout == Layout::Overdrive && overdriveRules;
    if (!behaviour || behaviour == findBehaviour(behaviour->name)) {
        if (!aim) return input;
        scratch = std::vector<Value>(input);
        matchAim(scratch, packName);
        return scratch;
    }
    // Empty destination: belongs to a different mode or display. All other names still
    // reach Fields::unused, so a new field cannot disappear without an explicit decision.
    struct Patch {
        std::string_view type, from, to;
        bool extraWeapon = false;
    };
    static constexpr Patch patches[] = {
        {"rh_flagSpawnController", "l1_pidPenny", {}},
        {"rh_flagSpawnController", "l1_pidNickle", {}},
        {"rh_flagSpawnController", "l1_pidDime", {}},
        {"rh_flagSpawnPoint", "l1_acceptFlags", {}},
        {"rh_flagSpawnPoint", "l1_accept1s", {}},
        {"rh_flagSpawnPoint", "l1_accept5s", {}},
        {"rh_flagSpawnPoint", "l1_accept10s", {}},
        {"rh_flagHud", "l1_teamSprite0", {}},
        {"rh_flagHud", "l1_teamSprite1", {}},
        {"rh_flagHud", "healthBarSprite", {}},
        {"rh_flagHud", "pickupArrowSprite", {}},
        {"rh_raceHud", "teamSmackSprite", {}},
        {"rh_unlockedWeaponSpawn", "m1_drawTexture", {}},
        {"rh_unlockedWeaponSpawn", "l1_01_SwordPid", "l1_01_UnusedPid", true},
        {"rh_unlockedWeaponSpawn", "l1_13_JavelinPid", "l1_13_UnusedPid", true},
        {"rh_unlockedWeaponSpawn", "l1_18_SheepGunPid", "l1_18_UnusedPid", true},
        {"rh_unlockedWeaponSpawn", "l1_20_CloakingDevicePid", "l1_20_UnusedPid", true},
        {"rh_unlockedWeaponSpawn", "l1_30_LightningGunPid", "l1_30_UnusedPid", true},
        {"dwDetachable", "m_l1_detachSound", "detachSound"},
        {"dwDetachable", "m_l1_detachLifeTime", "detachLifeTime"},
        {"dwDetachable", "m_l1_speedThreshold", "speedThreshold"},
        {"dwDetachable", "m_l1_detachedMsgBatch", {}},
        {"dwDetachable", "m_l0_detachedMsgBatch", {}},
        {"dp_CustomCar", "m1_teamFlagA", {}},
        {"dp_CustomCar", "m1_teamFlagB", {}},
        {"dp_CarCrusher", "robotPid", {}},
        {"dp_CarCrusher", "isRobotMaker", {}},
        {"jh_Exploder", "m1_damageRootCar", "m1_destroyRootCar"},
        {"jh_Liquid", "m1_kDLin", {}},
        {"jh_Liquid", "m1_kDAng", {}},
        {"jh_Liquid", "m1_splashFxPid", "pidSplash"},
        {"jh_Liquid", "m1_controlCar", {}},
        {"jh_Liquid", "m1_depthGain", {}},
        {"jh_Liquid", "m1_bubbleTexture", {}},
        {"jh_Liquid", "m1_bubbleGvMins", {}},
        {"jh_Liquid", "m1_bubbleGain", {}},
        {"jh_Liquid", "m1_maxBubbles", {}},
        {"jh_Liquid", "m1_maxBubblesPerFrame", {}},
        {"jh_Liquid", "m1_shadeMap", {}},
        {"dp_IceCube", "m1_canShatter", {}},
        {"dp_IceCube", "m1_frozenTime", {}},
        {"dp_IceCube", "m1_shatterDamage", {}},
        {"dp_IceCube", "m1_shatterScoreId", {}},
        {"dp_IceCube", "m1_shatterSound", "m1_ShatterSound"},
        {"dp_IceCube", "m1_collidingSound", "m1_CollidingSound"},
        {"dp_IceCube", "m1_iceShard1", "m1_IceShard1"},
        {"dp_IceCube", "m1_iceShard2", "m1_IceShard2"},
        {"dp_IceCube", "m1_iceShard3", "m1_IceShard3"},
        {"dp_IceCube", "m1_iceShard4", "m1_IceShard4"},
        {"dp_IceCube", "m1_iceShard5", "m1_IceShard5"},
        {"dp_cinder", "m1_damage", {}},
        {"dp_cinder", "m1_damageMode", {}},
        {"dp_torpedo", "m1_damage", {}},
        {"dp_weaponBoxingGloves", "m1_altHitDecayTime", {}},
        {"dp_weaponBoxingGloves", "m1_maxAltHits", {}},
        {"dp_weaponBoxingGloves", "m1_startAmmo", "m1MaxUses"},
        {"dp_weaponBoxingGloves", "m1_impulse", "m1Impulse"},
        {"dp_weaponBoxingGloves", "m1_smackFx", "m1_SmackFx"},
        {"dp_weaponBoxingGloves", "m1_soundHitCar", "m1_SoundHitCar"},
        {"dp_weaponBoxingGloves", "m1_soundHitSwing", "m1_SoundHitSwing"},
        {"dp_weaponBoxingGloves", "m1_soundHitWorld", "m1_SoundHitWorld"},
        {"dp_weaponBoxingGloves", "m1_soundMissed", "m1_SoundMissed"},
        {"dp_weaponVacuum", "defaultChips", {}},
        {"dp_weaponVacuum", "isWoodChipper", {}},
        {"dw_weaponBat", "isHandHeld", {}},
        {"jh_BroadsideController", "m1_chainFireAmmoCost", {}},
        {"jh_BroadsideController", "m1_chainFireDelay", {}},
        {"jh_Explosion", "m1_damage", {}},
        {"jh_Explosion", "m1_damageRadius", "m1_killRadius"},
        {"jh_Explosion", "m1_damageRumble", "m1_killRumble"},
        {"jh_Explosion", "m1_damageScoreId", "m1_killScoreId"},
        {"jh_Explosion", "m1_ownerImmuneToDamage", "m1_ownerImmuneToKill"},
        {"jh_GatlingGun", "m1_alternateFireDelay", {}},
        {"jh_GatlingGun", "m1_alternateScatter", {}},
        {"jh_GatlingGun", "m1_scatter", {}},
        {"jh_Helicopter", "m1_fuelWarningSound", {}},
        {"jh_Helicopter", "m1_invertedSliceDamage", {}},
        {"jh_Helicopter", "m1_sliceDamage", {}},
        {"jh_Mortar", "m1_chainFireDelay", {}},
        {"jh_Mortar", "m1_chainFireOffset", {}},
        {"jh_NuclearMine", "m1_rollSignalId", {}},
        {"jh_NuclearMine", "m1_stabilizeSpeed", {}},
        {"jh_NuclearMine", "m1_stickAngKd", {}},
        {"jh_NuclearMine", "m1_stickLinKd", {}},
        {"jh_PineappleGrenade", "m1_fuseTimeOffset", {}},
        {"jh_Bullet", "m1_scoreId", "m1_hitScoreId"},
        {"jh_Bullet", "m1_hitMsgs", "m1_hitCarMessages"},
        {"jh_Bullet", "m1_destroyCarMsgs", "m1_destroyCarMessages"},
        {"jh_FlightController", "m1_thrustInSignalId", "m1_thrustOutSignalId"},
        {"jh_SeekingMissile", "m1_thrust", "m1_forwardSpeed"},
        {"jh_SeekingMissile", "m1_torque", "m1_turnSpeed"},
        {"jh_SeekingMissile", "m1_miniMissileMsgs", {}},
        {"jh_SeekingMissile", "m1_miniMissilePid", {}},
        {"jh_SeekingMissile", "m1_rubberBandLength", {}},
        {"jh_SeekingMissile", "m1_rubberBandScaleRange", {}},
        {"dwSmokeTrail", "smokeId", {}},
        {"dwSmokeExplode", "smokeId", {}},
        {"smoosh_handler", "punchCar", {}},
        {"smoosh_handler", "punchWorld", {}},
        {"smoosh_handler", "punchTba", {}},
        {"smoosh_handler", "pidExplosion", {}},
        {"smoosh_handler", "pidSmokeBrown", {}},
        {"smoosh_handler", "pidSmokeWhite", {}},
        {"smoosh_handler", "pidFlame", {}},
        {"smoosh_handler", "pidFire", {}},
        {"smoosh_handler", "pidStun0", {}},
        {"smoosh_handler", "pidStun1", {}},
        {"smoosh_handler", "pidStun2", {}},
        {"smoosh_handler", "pidStun3", {}},
        {"smoosh_handler", "pidDebris", {}},
        {"smoosh_handler", "pidSmokeGrey", {}},
        {"smoosh_handler", "pidSpark", "pid_spark0"},
        {"smoosh_handler", "pidStar", "pid_stars"},
        {"dwFlagActuator", "WarpAngD", "WarpKd"},
        {"dwFlagActuator", "WarpAngK", "WarpKsAng"},
    };
    scratch.clear();
    for (const Value& value : input) {
        if (!overdriveRules && behaviour->name == "rh_unlockedWeaponSpawn" && value.name == "forceWeapon") continue;
        const Patch* patch = nullptr;
        if (!value.name.empty())
            for (const auto& p : patches)
                if (p.type == behaviour->name && p.from == value.name) {
                    patch = &p;
                    break;
                }
        // Only the later versions have the team flags: theirs swing by the later terms under all rules
        if (patch && patch->type == "dwFlagActuator" && (overdriveRules || lowerText(packName).starts_with("rhteamflag"))) patch = nullptr;
        if (!patch) scratch.push_back(value);
        else if (!patch->to.empty()) {
            Value& copy = scratch.emplace_back(value);
            copy.name = patch->to;
            if (patch->extraWeapon && !overdriveRules) std::get<std::string>(copy.data).clear();
        }
    }
    if (aim) matchAim(scratch, packName);
    if (layout == Layout::Overdrive && overdriveRules && !packName.empty() && behaviour->name == "jh_Attachment") matchAttachment(scratch, packName);
    if (packName.empty()) {
        // Later bullet and hole batches only store the shared event lists.
        // The Xbox instance lists are present but empty in the matching batches.
        if (behaviour->name == "jh_Bullet" || behaviour->name == "dp_portableHole") {
            for (const auto& field : findBehaviour(behaviour->name)->fields)
                if (!field.shared && field.kind == BehaviourKind::Messages)
                    scratch.push_back({field.name, field.offset, References{}});
        }
        return scratch;
    }
    const auto pack = [&](std::string_view name) { return sameText(name, packName); };
    const auto set = [&](std::string_view name, auto data) {
        for (auto& field : scratch)
            if (field.name == name) {
                field.data = data;
                return;
            }
        const auto* target = findBehaviour(behaviour->name);
        if (target)
            for (const auto& field : target->fields)
                if (field.name == name && field.shared) {
                    scratch.push_back({field.name, field.offset, data});
                    return;
                }
        throw FormatError("unknown field patch " + std::string(name));
    };
    const auto type = behaviour->name;
    if (type == "dp_IceCube") {
        set("m1_Puddles", std::string{});
    } else if (type == "dp_torpedo") {
        set("m1_MaxUses", int32_t{pack("jhBuzzSaw") ? 2 : 0});
    } else if (type == "jh_Explosion") {
        set("m1_killedCarMsgs", References{});
        if (!overdriveRules) {
            const auto blast = [&](float force, float radius, float kill) {
                set("m1_force", force);
                set("m1_radius", radius);
                set("m1_killRadius", kill);
            };
            if (pack("dwExplosionCrossbow")) blast(125000, 10, 8);
            else if (pack("dwExplosionGrenade")) blast(150000, 15, 5);
            else if (pack("dwExplosionMissile")) blast(175000, 20, 15);
            else if (pack("dwExplosionMortar")) blast(100000, 20, 15);
            else if (pack("dwExplosionNuclear")) {
                blast(500000, 75, 60);
                set("m1_reorient", true);
                set("m1_doRayTrace", true);
            } else if (pack("dwExplosionRocketBooster")) {
                blast(250000, 55, 45);
                set("m1_ownerImmuneToForce", false);
            }
        }
    } else if (!overdriveRules && type == "dw_weaponBat") {
        if (pack("dwChainSaw0")) {
            set("m1_Impulse", 16.0f);
            set("m1_MaxUses", int32_t{6});
        } else if (pack("dwweaponBat")) set("m1_Impulse", 48.0f);
    } else if (!overdriveRules && type == "dp_weaponVacuum") {
        set("m1_startingChipTime", 3.0f);
    } else if (!overdriveRules && type == "jh_GatlingGun") {
        if (pack("dwGatlingGun")) {
            set("m1_fireDelay", 0.1f);
            set("m1_bulletSpawnPosition", Vec3{6.5f, 0, 0.175f});
        } else set("m1_fireDelay", 1.0f / 15.0f);
    } else if (!overdriveRules && type == "jh_Helicopter") {
        set("m1_bobPeriod", 2.0f);
        set("m1_bobThrust", 20.0f);
        set("m1_maxForwardThrust", 250.0f);
        set("m1_maxPitch", 35.0f);
        set("m1_maxUpThrust", 60.0f);
        set("m1_medUpThrust", 10.0f);
        set("m1_minUpThrust", -100.0f);
        set("m1_pitchRate", 20.0f);
    } else if (!overdriveRules && type == "jh_Mortar") {
        set("m1_fireDelay", 0.2f);
    } else if (!overdriveRules && type == "jh_NuclearMine") {
        set("m1_fuseSparkCount", int32_t{2});
        set("m1_sparkSpeedBase", Vec3{0, 0, 2});
        set("m1_sparkSpeedOffset", Vec3{2, 2, 0.5f});
    } else if (!overdriveRules && type == "jh_PineappleGrenade") {
        set("m1_fuseTime", 2.0f);
    } else if (type == "jh_Bullet") {
        const bool broadside = pack("jhBroadsideCannonShell"), ship = pack("jhGunshipBullet"), tommy = pack("jhTommyGunBullet");
        if (!broadside && !ship && !tommy && !pack("jhGatlingGunBullet"))
            throw FormatError("no matching bullet settings for " + std::string(packName));
        // The later batch supplies one hit effect for either surface.
        for (const auto& field : input)
            if (field.name == "m1_hitMsgs") set("m1_hitGroundMessages", std::get<References>(field.data));
        set("m1_maxHits", int32_t{broadside ? 1 : ship ? 5 : 4});
        set("m1_hitDecayRate", tommy ? 2.0f : ship ? 5.0f : 4.0f);
        set("m1_disableCarTime", 0.1f);
        set("m1_killScoreId", int32_t{broadside ? 7 : ship ? 22 : tommy ? 33 : 9});
        if (!overdriveRules) {
            if (broadside) set("m1_hitScoreId", int32_t{0});
            set("m1_damage", broadside ? 2.0f : 0.325f);
        }
    } else if (type == "jh_FlightController") {
        const bool glider = pack("jhGlider");
        if (!glider && !pack("dwRocketBooster")) throw FormatError("no matching flight settings for " + std::string(packName));
        set("m1_thrusts", glider ? Vec3{15, 80, 150} : Vec3{0, 0, 400});
        set("m1_yawRates", glider ? Vec3{30, 60, 60} : Vec3{90, 90, 90});
        set("m1_pitchRates", glider ? Vec3{30, 60, 60} : Vec3{60, 60, 60});
        set("m1_rollRates", glider ? Vec3{60, 120, 120} : Vec3{150, 150, 150});
        set("m1_maxRoll", glider ? 391.0f : 90.0f);
        set("m1_stabilizeRates", glider ? Vec3{160, 160, 160} : Vec3{200, 200, 200});
        set("m1_linKds", glider ? Vec3{1, 2.25f, 2.25f} : Vec3{0, 0, 7});
        set("m1_angKds", Vec3{30, 30, 30});
        set("m1_invertPitch", true);
        set("m1_ignoreRoll", true);
        set("m1_trim", Vec3{});
        const Vec3 rumble{0, glider ? 0.2f : 0.0f, 0.7f};
        set("m1_flightRumblesLeft", rumble);
        set("m1_flightRumblesRight", rumble);
        set("m1_sizeTime", 0.25f);
    } else if (type == "jh_SeekingMissile") {
        for (const auto& field : input) {
            if (field.name == "m1_rubberBandScaleRange") {
                const auto range = std::get<std::array<float, 2>>(field.data);
                set("m1_minDistanceFactor", range[0]);
                set("m1_maxDistanceFactor", overdriveRules ? range[1] : 2.0f);
            } else if (field.name == "m1_rubberBandLength") {
                const float length = std::get<float>(field.data);
                if (!(length > 0)) throw FormatError("invalid missile distance");
                set("m1_linDistanceFactor", 1.0f / length);
            }
        }
        set("m1_targetOffset", Vec3{0, 0, 2.5f});
        set("m1_bendFactor", 0.001f);
    } else if (type == "dwSmokeExplode" || type == "dwSmokeTrail") {
        // PS2 29d1fc and 29d46c select the three batches installed at 2ade70.
        for (const auto& field : input)
            if (field.name == "smokeId") {
                const auto id = std::get<int32_t>(field.data);
                const bool grey = !overdriveRules && pack("dwSmokeExplode");
                set("bubblePid", std::string(grey || id == 1 ? "dwBubble0" : id == 0 ? "dwBubble2" : "dwBubble1"));
            }
        if (type == "dwSmokeTrail") {
            set("kd", 8.0f);
            set("stippleLevel", 0.65f);
            if (!overdriveRules && pack("dwSmokeTrailer")) set("scale", 1.0f);
        }
    } else if (type == "smoosh_handler") {
        // 0x4ff20 activates a timed batch (Xbox handler +0xf4). The later
        // +0xbc names a mesh for the particle renderer with no expiry.
        set("pid_greySmoke", std::string("dw_greyPuff"));
        // These settings only exist in the Xbox version of the shared damage handler.
        set("damage_to_deform_scale", 9.0f);
        set("max_deform_dist", 4.0f);
        set("flatten_duration", 3.0f);
        set("dent_duration", 3.0f);
        set("camera_stun_duration", 1.0f);
        set("damage_needed_to_smoosh", 8.0f);
        set("damage_needed_for_birds", 4.0f);
        set("damage_needed_to_flatten", 16.0f);
        // No matching references in the installed handler. Leave missing effects absent.
        for (const auto name : {"stunned_sound", "ball_hit_world_0", "ball_hit_world_1", "ball_hit_world_2",
                                "player_death_0", "player_death_1", "player_death_2", "player_death_3"})
            set(name, Reference{});
        for (const auto name : {"pid_dirtPuff", "pid_steel0", "pid_toonRunner", "damage_debris_3", "damage_debris_4",
                                "damage_debris_5", "damage_debris_6", "damage_debris_7", "damage_debris_8", "damage_debris_9"})
            set(name, std::string{});
    } else if (type == "jh_Liquid") {
        // In the shared arenas, ponds and fountains have zero buoyancy and no damping.
        // Jungle water has drag on all three axes. The later files store one scalar per kind.
        const auto number = [&](std::string_view name) {
            for (const auto& v : input)
                if (v.name == name) return std::get<float>(v.data);
            throw FormatError("missing water field " + std::string(name));
        };
        const bool deep = number("m1_bouyancyForce") != 0;
        const float linear = overdriveRules ? number("m1_kDLin") : (deep ? 2.0f : 0.0f);
        const float angular = overdriveRules ? number("m1_kDAng") : (deep ? 1.0f : 0.0f);
        set("m1_linearDamping", Vec3{linear, linear, linear});
        set("m1_angularDamping", Vec3{angular, angular, angular});
        set("m1_cameraLc", Vec3{deep ? -5.0f : -15.0f, 0, 5});
        set("m1_enterSound", Reference{});
        set("m1_exitSound", Reference{});
    } else if (type == "jh_MetadataFlagger") {
        set("m1_isBurning", false);
        set("m1_isFrozen", false);
        set("m1_isFlattened", false);
        set("m1_allowTunnellers", false);
    } else if (type == "dp_CarCrusher") {
        set("m_l1_soundSpit", Reference{});
    } else if (!overdriveRules && type == "jh_Exploder") {
        const bool mine = pack("dwNuclearMine"), rocket = pack("dwRocketBooster"), mortar = pack("dwMortarShell");
        set("m1_fragile", false);
        set("m1_doRayTrace", mine || rocket || mortar);
        set("m1_canChainReact", mine || rocket || pack("jhDS2TntF") || pack("cfDS2TntB") || pack("dwDS2TntShack") || pack("dwClusterBomb") || pack("dwCrossbowDynamiteBolt"));
        if (mortar) {
            set("m1_maxImpactSpeed", 50.0f);
            set("m1_maxImpactMass", 256.0f);
        }
    } else if (!overdriveRules && type == "dwDetachable") {
        if (pack("cfPart5")) set("speedThreshold", 16.0f);
    } else if (!overdriveRules && type == "dwFlagActuator") {
        if (!lowerText(packName).starts_with("rhteamflag")) set("WarpKd", 0.0f);
        if (pack("rhAiFlag")) set("WarpKsAng", 2.0f);
        else if (pack("dpPh1")) set("WarpKsAng", 64.0f);
        else if (pack("dwDominiqueAnim1")) set("WarpKsAng", 42.0f);
        else if (pack("dwSkullyAnim0")) {
            set("WarpSpringKs", 320.0f);
            set("WarpKsAng", 34.0f);
        } else if (pack("dwNuclearMine")) {
            set("WarpKsAng", 48.0f);
            set("warpGravityScale", 6.0f);
        } else if (lowerText(packName).starts_with("rhmounted")) {
            set("WarpSpringKs", 128.0f);
            set("WarpKsAng", 48.0f);
        }
    }
    return scratch;
}

}  // namespace

const std::vector<Value>& matchFields(const BehaviourClass* behaviour, const std::vector<Value>& input,
                                      std::vector<Value>& scratch, bool overdriveRules, std::string_view packName,
                                      uint8_t classId, Layout layout) {
    const auto& values = matchLayout(behaviour, input, scratch, overdriveRules, packName, classId, layout);
    if (!behaviour || packName.empty()) return values;
    auto numbers = std::vector<Value>(values);
    if (!matchNumbers(behaviour->name, numbers, overdriveRules, packName, layout)) return values;
    scratch = std::move(numbers);
    return scratch;
}

}  // namespace rerun::pita
