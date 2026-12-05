#include "BattleInstance.h"
#include "../GameTypes.h"
#include <algorithm>
#include <climits>
#include <iostream>
#include <cmath>
#include <limits>

BattleInstance::BattleInstance(PartyId partyId) : partyId_(partyId)
{

}


bool BattleInstance::Initialize(const MapData& mapData, const std::vector<PlayerId>& members)
{
    if (members.empty()) {
        std::cerr << "[BattleInstance] Initialize failed: no members (party " << partyId_ << ")\n";
        return false;
    }

    mapDataId_ = mapData.id;
    players_.clear();
    ClearUnits();
    arrows_.clear();
    towerShots_.clear();
    towers_.clear();
    vote_ = AbortVote{};
    //result_ = BattleResult{};
    result_ = BattleResultState{};
    tick_ = 0;
    remainingMs_ = kBattleTimeLimitMs;

    // 플레이어별 개인 마나
    players_.reserve(members.size());
    for (PlayerId pid : members) {
        PlayerState p;
        p.id = pid;
        p.maxMana = kMaxMana;
        p.mana = kInitialMana;
        players_.push_back(p);
    }

    // 맵 데이터 사본 복사
    towers_ = mapData.towers;
    for (Tower& t : towers_) {
        t.hp = t.maxHp;
        t.destroyed = false;
        t.cooldownMs = 0;
        t.targetUnitId = -1;
        if (t.atkPercent == 0) { t.atkPercent = 100; }
    }

    townHall_ = mapData.townHall;
    townHall_.hp = townHall_.maxHp;
    townHall_.destroyed = false;

    if (townHall_.maxHp == 0) {
        std::cerr << "[BattleInstance] Initialize failed: map " << int(mapData.id)
            << " has no valid town hall\n";
        return false;
    }
    return true;
}

Result BattleInstance::TrySpawnUnit(
    PlayerId pid, UnitType t, Position pos, const UnitUpgrades& upgrades)
{
    Result result;

    // 1. 종료된 전투에서는 소환할 수 없다.
    if (result_.finished) {
        result.error = ErrorCode::NotInBattle;
        return result;
    }

    // 2. 이 전투에 참가한 플레이어인지 확인한다.
    auto player = std::find_if(
        players_.begin(),
        players_.end(),
        [pid](const PlayerState& state) {
            return state.id == pid;
        }
    );

    if (player == players_.end()) {
        result.error = ErrorCode::NotInBattle;
        return result;
    }

    // 3. 사용할 수 있는 병종인지 확인한다.
    if (t < UnitType::Barbarian || t > UnitType::Giant) {
        result.error = ErrorCode::InvalidUnit;
        return result;
    }

    // 4. 음수 좌표를 거부한다.
    // 맵 경계와 구조물 겹침 검사는 맵 기준을 맞춘 뒤 추가한다.
    /*if (pos.x < 0 || pos.y < 0) {
        result.error = ErrorCode::InvalidPosition;
        return result;
    }*/
    if (!IsInsideSpawnArea(pos.x, pos.y)) {
        result.error = ErrorCode::InvalidPosition;
        return result;
    }

    // 5. 병종별 최대 개수와 ID 발급 한도를 확인한다.
    if (CountUnits(t) >= MAX_UNITS || nextUnitId > INT_MAX) {
        result.error = ErrorCode::UnitLimit;
        return result;
    }

    // 6. 병종의 기본 능력치에 서버가 승인한 강화 레벨을 적용한다.
    UnitStats stats = GetUnitStats(t);
    stats.atk += upgrades.attackLevel;
    stats.speed += upgrades.moveSpeedLevel;

    int manaCost = 5;

    if (t == UnitType::Giant) {
        manaCost = 10;
    }

    if (player->mana < manaCost) {
        result.error = ErrorCode::NotEnoughMana;
        return result;
    }

    // 7. 새 병력을 만든다.
    const int unitId = static_cast<int>(nextUnitId);

    BattleUnit entry{
        pid,
        Unit(unitId, t, pos.x, pos.y, stats)
    };
    entry.attackIntervalMs -= 200 * upgrades.attackSpeedLevel;

    // 기존 병종별 정렬과 같은 병종 내 소환 순서를 유지한다.
    auto position = units.begin();

    while (position != units.end() &&
        position->unit.GetType() <= t) {
        ++position;
    }

    // 목록에 등록한다. 등록 성공 후 ID와 마나를 변경한다.
    units.insert(position, entry);

    ++nextUnitId;
    player->mana -= manaCost;

    // 8. 생성 결과를 반환한다.
    result.success = true;
    result.error = ErrorCode::None;
    result.unitId = static_cast<uint32_t>(unitId);

    return result;
}

Unit* BattleInstance::FindUnit(int id)
{
    for (BattleUnit& entry : units) {
        if (entry.unit.GetId() == id) {
            return &entry.unit;
        }
    }

    return nullptr;
}

int BattleInstance::CountUnits(UnitType type) const
{
    int count = 0;

    for (const BattleUnit& entry : units) {
        if (entry.unit.GetType() == type) {
            ++count;
        }
    }

    return count;
}

void BattleInstance::ClearUnits()
{
    units.clear();
}

void BattleInstance::ClearUnits(UnitType type)
{
    units.erase(
        remove_if(units.begin(), units.end(),
            [type](const BattleUnit& entry) {
                return entry.unit.GetType() == type;
            }),
        units.end()
    );
}

void BattleInstance::RemoveDeadEntities()
{
    units.erase(
        remove_if(units.begin(), units.end(),
            [](const BattleUnit& entry) {
                return entry.unit.IsDead();
            }),
        units.end()
    );
}

std::vector<BattleUnit>& BattleInstance::GetUnits()
{
    return units;
}

const std::vector<BattleUnit>& BattleInstance::GetUnits() const
{
    return units;
}

BattleInit BattleInstance::BuildBattleInit() const
{
    BattleInit message;
    message.partyId = partyId_;
    message.mapId = mapDataId_;
    message.remainingSeconds =
        static_cast<uint16_t>(remainingMs_ / 1000);

    for (const PlayerState& player : players_) {
        message.players.push_back({
            player.id,
            player.mana,
            player.maxMana
            });
    }

    message.playerCount =
        static_cast<uint8_t>(message.players.size());

    // 마을회관을 먼저 담고 이어서 방어타워
    StructureInitInfo townHall;
    townHall.structureId = townHall_.id;
    townHall.type = static_cast<uint8_t>(StructureKind::TownHall);
    townHall.x = static_cast<uint32_t>(townHall_.pos.x);
    townHall.y = static_cast<uint32_t>(townHall_.pos.y);
    townHall.hp = townHall_.hp;
    townHall.maxHp = townHall_.maxHp;
    message.structures.push_back(townHall);

    // 타워 종류는 맵 데이터의 type 값을 그대로 사용
    for (const Tower& tower : towers_) {
        StructureInitInfo structure;
        structure.structureId = tower.id;
        structure.type = tower.type;
        structure.x = static_cast<uint32_t>(tower.pos.x);
        structure.y = static_cast<uint32_t>(tower.pos.y);
        structure.hp = tower.hp;
        structure.maxHp = tower.maxHp;
        message.structures.push_back(structure);
    }

    message.structureCount = static_cast<uint16_t>(message.structures.size());

    return message;
}

const PlayerState* BattleInstance::FindPlayer(PlayerId pid) const
{
    for (const PlayerState& state : players_) {
        if (state.id == pid) {
            return &state;
        }
    }

    return nullptr;
}

void BattleInstance::Update(uint32_t dtMs)
{
    if (dtMs == 0 || result_.finished || players_.empty()) {
        return;
    }

    if (dtMs > remainingMs_)
    {
        dtMs = remainingMs_;
    }
    const double dtSeconds = static_cast<double>(dtMs) / 1000.0;
    UpdateArrows(dtSeconds);

    // 기존 이동 로직은 200ms마다 speed만큼 이동했다.
    constexpr double oldUpdateSeconds = 0.2;

    for (BattleUnit& entry : units)
    {
        Unit& unit = entry.unit;

        if (unit.IsDead()) { continue; }

        bool foundTarget = false;

        int targetX = 0;
        int targetY = 0;
        int targetIndex = -1;
        constexpr int unitCenterOffsetX = 31 / 2;
        constexpr int unitCenterOffsetY = 22 / 2;
        constexpr int structureCenterOffset = 32;
        const double unitCenterX = entry.preciseX + unitCenterOffsetX;
        const double unitCenterY = entry.preciseY + unitCenterOffsetY;
        double targetDx = 0.0;
        double targetDy = 0.0;

        double nearestDistance =
            std::numeric_limits<double>::infinity();

        // 후보 구조물 중 가장 가까운 곳을 선택한다.
        auto considerTarget = [&](const Position& position, int index)
            {
                const double dx =
                    static_cast<double>(position.x) + structureCenterOffset - unitCenterX;

                const double dy =
                    static_cast<double>(position.y) + structureCenterOffset - unitCenterY;

                const double distance = std::hypot(dx, dy);

                if (distance < nearestDistance) {
                    nearestDistance = distance;
                    targetDx = dx;
                    targetDy = dy;

                    targetX = position.x;
                    targetY = position.y;
                    targetIndex = index;

                    foundTarget = true;
                }
            };

        // 방어타워 후보
        for (size_t i = 0; i < towers_.size(); ++i)
        {
            const Tower& tower = towers_[i];

            if (tower.destroyed || tower.hp == 0) { continue; }

            considerTarget(tower.pos, static_cast<int>(i));
        }

        // 마을회관 후보
        if (!townHall_.destroyed && townHall_.hp > 0)
        {
            considerTarget(townHall_.pos, -1);
        }

        if (!foundTarget)
        {
            unit.hasTarget = FALSE;
            continue;
        }

        unit.SetTarget(targetX, targetY, targetIndex);

        const double attackRange =
            unit.range > 0 ? static_cast<double>(unit.range) : 0.0;

        // 사거리 경계의 부동소수점 오차까지 포함해 도착을 판정한다.
        if (nearestDistance <= attackRange + 1e-6)
        {
            if (unit.GetType() != UnitType::Barbarian &&
                unit.GetType() != UnitType::Archer &&
                unit.GetType() != UnitType::Giant) {
                continue;
            }

            // 서버에서는 남은 공격 대기 시간을 밀리초로 관리한다.
            if (unit.attackCooldown > 0) {
                const uint32_t remainingMs =
                    static_cast<uint32_t>(unit.attackCooldown);

                if (dtMs < remainingMs) {
                    unit.attackCooldown -= static_cast<int>(dtMs);
                    continue;
                }
            }

            const uint32_t damage = static_cast<uint32_t>(unit.atk);

            if (unit.GetType() == UnitType::Archer) {
                arrows_.push_back({
                    unitCenterX,
                    unitCenterY,
                    static_cast<double>(targetX) + structureCenterOffset,
                    static_cast<double>(targetY) + structureCenterOffset,
                    targetIndex,
                    damage
                    });
            }
            else {
                DamageStructure(targetIndex, damage);
            }

            unit.attackCooldown = entry.attackIntervalMs;
            continue;
        }

        if (unit.speed <= 0)
        {
            continue;
        }

        // 기존 speed를 초당 이동 속도로 환산
        const double pixelsPerSecond = static_cast<double>(unit.speed) / oldUpdateSeconds;

        const double possibleMovement = pixelsPerSecond * dtSeconds;

        // 목표의 사거리 경계를 넘어가지 않도록 이동량 제한
        const double distanceToRange = nearestDistance - attackRange;

        const double movement = possibleMovement < distanceToRange ? possibleMovement : distanceToRange;

        // 방향을 정규화한 뒤 이동량을 곱한다.
        entry.preciseX += targetDx / nearestDistance * movement;
        entry.preciseY += targetDy / nearestDistance * movement;

        // 현재 Unit과 패킷은 정수 좌표를 사용한다.
        unit.x = static_cast<int>(std::lround(entry.preciseX));
        unit.y = static_cast<int>(std::lround(entry.preciseY));
    }
    UpdateTowerAttacks(dtMs);
    remainingMs_ -= dtMs;
    ++tick_;
    CheckResult();
}

BattleState BattleInstance::BuildBattleState() const
{
    BattleState message;

    message.partyId = partyId_;
    message.serverTick = tick_;

    for (const BattleUnit& entry : units) {
        const Unit& unit = entry.unit;

        if (unit.IsDead()) {
            continue;
        }

        UnitStateInfo state;
        state.unitId = static_cast<uint32_t>(unit.GetId());
        state.ownerId = entry.ownerId;
        state.unitType = static_cast<uint8_t>(unit.GetType());
        state.x = static_cast<uint32_t>(unit.x);
        state.y = static_cast<uint32_t>(unit.y);
        state.hp = static_cast<uint32_t>(unit.GetHp());
        state.maxHp = static_cast<uint32_t>(unit.GetMaxHp());

        // 현재는 이동만 구현된 단계.
        // 공격 상태 반영은 공격 처리 구현 시 연결한다.
        state.action = static_cast<uint8_t>(UnitAction::Move);

        message.units.push_back(state);
    }

    message.unitCount =
        static_cast<uint16_t>(message.units.size());

    // 마을회관 상태
    StructureStateInfo townHall;
    townHall.structureId = townHall_.id;
    townHall.hp = townHall_.hp;
    townHall.maxHp = townHall_.maxHp;
    message.structures.push_back(townHall);

    // 방어타워 상태
    for (const Tower& tower : towers_) {
        StructureStateInfo state;
        state.structureId = tower.id;
        state.hp = tower.hp;
        state.maxHp = tower.maxHp;

        message.structures.push_back(state);
    }

    message.structureCount =
        static_cast<uint16_t>(message.structures.size());

    for (const BattleArrow& arrow : arrows_) {
        ArrowStateInfo state{};
        state.x = static_cast<uint32_t>(std::lround(arrow.x));
        state.y = static_cast<uint32_t>(std::lround(arrow.y));
        message.arrows.push_back(state);
    }

    message.arrowCount = static_cast<uint16_t>(message.arrows.size());
    // 날아가는 중인 대포알과 박격포탄
    constexpr double kMortarFlightTotalMs = 2000.0;

    for (const TowerShot& shot : towerShots_) {
        double x = shot.x;
        double y = shot.y;

        if (shot.mortar) {
            double progress = 1.0 - static_cast<double>(shot.remainingMs) / kMortarFlightTotalMs;
            if (progress < 0.0) progress = 0.0;
            if (progress > 1.0) progress = 1.0;
            x = shot.x + (shot.targetX - shot.x) * progress;
            y = shot.y + (shot.targetY - shot.y) * progress;
        }

        if (x < 0.0 || y < 0.0) continue;

        TowerShotInfo info;
        info.kind = shot.mortar ? 1 : 0;
        info.x = static_cast<uint32_t>(std::lround(x));
        info.y = static_cast<uint32_t>(std::lround(y));
        info.remainingMs = static_cast<uint16_t>(shot.remainingMs > UINT16_MAX ? UINT16_MAX : shot.remainingMs);
        message.shots.push_back(info);
    }

    message.shotCount = static_cast<uint16_t>(message.shots.size());

    // 인페르노가 붙잡고 있는 병력
    for (const Tower& tower : towers_) {
        if (tower.type != static_cast<uint8_t>(StructureKind::Inferno) ||
            tower.destroyed || tower.targetUnitId < 0) {
            continue;
        }

        InfernoBeamInfo beam;
        beam.towerId = tower.id;
        beam.targetUnitId = static_cast<uint32_t>(tower.targetUnitId);
        message.beams.push_back(beam);
    }

    message.beamCount = static_cast<uint16_t>(message.beams.size());

    return message;
}

BattleProgress BattleInstance::BuildBattleProgress() const
{
    BattleProgress progress{};
    progress.partyId = partyId_;

    progress.remainingSeconds = static_cast<uint16_t>((remainingMs_ + 999u) / 1000u);

    const size_t totalTowers = towers_.size();
    size_t destroyedTowers = 0;

    for (const Tower& tower : towers_)
    {
        if (tower.destroyed)
        {
            ++destroyedTowers;
        }
    }

    // 전체 파괴율에는 마을회관도 건물 한 개로 포함한다.
    const size_t totalBuildings = totalTowers + 1;
    size_t destroyedBuildings = destroyedTowers;

    if (townHall_.destroyed)
    {
        ++destroyedBuildings;
    }

    progress.destructionPercent = static_cast<uint8_t>(destroyedBuildings * 100 / totalBuildings);

    if (townHall_.destroyed) {
        progress.stars = 3;
    }
    else if (totalTowers > 0 && destroyedTowers * 100 >= totalTowers * 60) {
        progress.stars = 2;
    }
    else if (totalTowers > 0 && destroyedTowers * 100 >= totalTowers * 30) {
        progress.stars = 1;
    }

    return progress;
}

void BattleInstance::CheckResult()
{
    if (result_.finished) {
        return;
    }

    const BattleProgress progress = BuildBattleProgress();

    if (progress.stars == 3) {
        result_.reason = 1;  // 별 3개 달성
    }
    else if (remainingMs_ == 0) {
        result_.reason = 2;  // 시간 만료
    }
    else {
        return;             // 전투 계속
    }

    result_.stars = progress.stars;
    result_.destructionPct = progress.destructionPercent;
    result_.finished = true;
}

BattleResult BattleInstance::BuildBattleResult() const
{
    BattleResult message{};
    message.partyId = partyId_;
    message.reason = result_.reason;
    message.stars = result_.stars;
    message.destructionPercent = result_.destructionPct;
    return message;
}

void BattleInstance::DamageStructure(int targetIndex, uint32_t damage)
{
    auto hit = [damage](auto& structure) {
        if (structure.destroyed) return;

        if (damage >= structure.hp) {
            structure.hp = 0;
            structure.destroyed = true;
        }
        else {
            structure.hp -= damage;
        }
        };

    if (targetIndex == -1) {
        hit(townHall_);
    }
    else if (targetIndex >= 0 &&
        static_cast<size_t>(targetIndex) < towers_.size()) {
        hit(towers_[targetIndex]);
    }
}

void BattleInstance::UpdateArrows(double dtSeconds)
{
    constexpr double arrowSpeed = 75.0;
    const double step = arrowSpeed * dtSeconds;

    auto arrow = arrows_.begin();

    while (arrow != arrows_.end()) {
        const double dx = arrow->targetX - arrow->x;
        const double dy = arrow->targetY - arrow->y;
        const double distance = std::hypot(dx, dy);

        if (distance <= step) {
            DamageStructure(arrow->targetIndex, arrow->damage);
            arrow = arrows_.erase(arrow);
            continue;
        }

        arrow->x += dx / distance * step;
        arrow->y += dy / distance * step;
        ++arrow;
    }
}

// 방어타워 공격

namespace {
    constexpr double kUnitCenterX = 31 / 2;     // 병력 중심 보정 (tileWidth / 2)
    constexpr double kUnitCenterY = 22 / 2;     // (tileHeight / 2)
    constexpr double kTowerCenter = 32.0;       // 타워 중심 보정

    constexpr double   kCannonRange = 100.0;
    constexpr uint32_t kCannonCooldownMs = 3000;    // 15틱
    constexpr double   kCannonShotSpeed = 35.0;     // 틱당 7 -> 초당 35
    constexpr uint32_t kCannonShotLifeMs = 12000;   // 60틱
    constexpr int      kCannonDamage = 50;
    constexpr double   kCannonHitDistance = 10.0;

    constexpr double   kMortarMinRange = 60.0;
    constexpr uint32_t kMortarCooldownMs = 6000;    // 30틱
    constexpr uint32_t kMortarFlightMs = 2000;      
    constexpr double   kMortarSplashRadius = 30.0;
    constexpr int      kMortarDamage = 80;

    constexpr double   kInfernoRange = 50.0;
    constexpr uint32_t kInfernoIntervalMs = 400;    // 공격 후 1틱 쉬고 다음 틱에 공격
    constexpr double   kInfernoDamageRatio = 0.1;   // 대상 최대 체력의 10%

    // 기본 피해에 타워의 공격력 배율(%)을 적용
    int ScaledDamage(int base, uint32_t atkPercent)
    {
        const int v = static_cast<int>(static_cast<long long>(base) * atkPercent / 100);
        return v < 1 ? 1 : v;
    }

    // 박격포 사거리
    double MortarRange(MapDataId mapId)
    {
        return mapId >= 3 ? 500.0 : 200.0;
    }
}

void BattleInstance::UpdateTowerAttacks(uint32_t dtMs)
{
    auto unitCenterX = [](const BattleUnit& e) { return e.preciseX + kUnitCenterX; };
    auto unitCenterY = [](const BattleUnit& e) { return e.preciseY + kUnitCenterY; };

    auto findEntry = [this](int id) -> BattleUnit* {
        for (BattleUnit& e : units) {
            if (e.unit.GetId() == id) return &e;
        }
        return nullptr;
        };

    // 날아가는 중인 포탄 갱신
    for (auto shot = towerShots_.begin(); shot != towerShots_.end();) {
        bool done = false;

        if (shot->mortar) {
            if (dtMs >= shot->remainingMs) {
                for (BattleUnit& e : units) {
                    if (e.unit.IsDead()) continue;
                    const double dx = unitCenterX(e) - shot->targetX;
                    const double dy = unitCenterY(e) - shot->targetY;
                    if (std::hypot(dx, dy) <= kMortarSplashRadius) {
                        e.unit.TakeDamage(shot->damage);
                    }
                }
                done = true;
            }
            else {
                shot->remainingMs -= dtMs;
            }
        }
        else {
            // 대포알은 대상을 따라가며, 대상이 사라지면 없어짐
            BattleUnit* target = findEntry(shot->targetUnitId);

            if (!target || target->unit.IsDead()) {
                done = true;
            }
            else {
                const double dx = unitCenterX(*target) - shot->x;
                const double dy = unitCenterY(*target) - shot->y;
                const double dist = std::hypot(dx, dy);
                const double step = kCannonShotSpeed * (static_cast<double>(dtMs) / 1000.0);

                if (dist <= kCannonHitDistance || dist <= step) {
                    target->unit.TakeDamage(shot->damage);
                    done = true;
                }
                else {
                    shot->x += dx / dist * step;
                    shot->y += dy / dist * step;

                    if (dtMs >= shot->remainingMs) {
                        target->unit.TakeDamage(shot->damage);   // 수명이 다하면 명중 처리
                        done = true;
                    }
                    else {
                        shot->remainingMs -= dtMs;
                    }
                }
            }
        }

        shot = done ? towerShots_.erase(shot) : shot + 1;
    }

    // 타워별 새 공격 처리
    for (Tower& tower : towers_) {
        if (tower.destroyed || tower.hp == 0) continue;

        const double towerX = static_cast<double>(tower.pos.x);
        const double towerY = static_cast<double>(tower.pos.y);

        if (tower.cooldownMs > 0) {
            tower.cooldownMs = dtMs >= tower.cooldownMs ? 0 : tower.cooldownMs - dtMs;
        }

        const StructureKind kind = static_cast<StructureKind>(tower.type);

        if (kind == StructureKind::Cannon) {
            if (tower.cooldownMs > 0) continue;

            // 사거리 안에서 가장 가까운 병력
            BattleUnit* best = nullptr;
            double bestDist = kCannonRange;

            for (BattleUnit& e : units) {
                if (e.unit.IsDead()) continue;
                const double dx = unitCenterX(e) - (towerX + 31);
                const double dy = unitCenterY(e) - (towerY + 31);
                const double dist = std::hypot(dx, dy);
                if (dist < bestDist) {
                    bestDist = dist;
                    best = &e;
                }
            }

            if (best) {
                TowerShot shot;
                shot.mortar = false;
                shot.x = towerX + kTowerCenter;
                shot.y = towerY + kTowerCenter;
                shot.targetUnitId = best->unit.GetId();
                shot.remainingMs = kCannonShotLifeMs;
                shot.damage = ScaledDamage(kCannonDamage, tower.atkPercent);
                towerShots_.push_back(shot);
                tower.cooldownMs = kCannonCooldownMs;
            }
        }
        else if (kind == StructureKind::Mortar) {
            if (tower.cooldownMs > 0) continue;

            // 최소 사거리 밖, 최대 사거리 안에서 가장 먼 병력
            const double range = MortarRange(mapDataId_);
            const double cx = towerX + 31 / 2.0;
            const double cy = towerY + 22 / 2.0;
            BattleUnit* best = nullptr;
            double bestDist = -1.0;

            for (BattleUnit& e : units) {
                if (e.unit.IsDead()) continue;
                const double dist = std::hypot(unitCenterX(e) - cx, unitCenterY(e) - cy);
                if (dist > kMortarMinRange && dist > bestDist && dist <= range) {
                    bestDist = dist;
                    best = &e;
                }
            }

            if (best) {
                TowerShot shot;
                shot.mortar = true;
                shot.x = cx;
                shot.y = cy;
                shot.targetX = unitCenterX(*best);
                shot.targetY = unitCenterY(*best);
                shot.remainingMs = kMortarFlightMs;
                shot.damage = ScaledDamage(kMortarDamage, tower.atkPercent);
                towerShots_.push_back(shot);
                tower.cooldownMs = kMortarCooldownMs;
            }
        }
        else if (kind == StructureKind::Inferno) {
            const double sx = towerX + kTowerCenter;
            const double sy = towerY + kTowerCenter;

            // 이미 붙잡은 병력이 사거리 안에 있으면 유지, 아니면 새로 찾음
            BattleUnit* target = findEntry(tower.targetUnitId);

            if (target && !target->unit.IsDead() &&
                std::hypot(unitCenterX(*target) - sx, unitCenterY(*target) - sy) < kInfernoRange) {
                // 유지
            }
            else {
                target = nullptr;
                tower.targetUnitId = -1;
                double bestDist = kInfernoRange;

                for (BattleUnit& e : units) {
                    if (e.unit.IsDead()) continue;

                    // 다른 인페르노가 이미 붙잡은 병력은 건너뜀
                    bool taken = false;
                    for (const Tower& other : towers_) {
                        if (&other != &tower && !other.destroyed &&
                            other.type == tower.type && other.targetUnitId == e.unit.GetId()) {
                            taken = true;
                            break;
                        }
                    }
                    if (taken) continue;

                    const double dist = std::hypot(unitCenterX(e) - sx, unitCenterY(e) - sy);
                    if (dist < bestDist) {
                        bestDist = dist;
                        target = &e;
                    }
                }

                if (target) tower.targetUnitId = target->unit.GetId();
            }

            if (target && tower.cooldownMs == 0) {
                int damage = static_cast<int>(target->unit.GetMaxHp() * kInfernoDamageRatio);
                if (damage < 1) damage = 1;
                damage = ScaledDamage(damage, tower.atkPercent);
                target->unit.TakeDamage(damage);
                tower.cooldownMs = kInfernoIntervalMs;
            }
        }
    }

    // 죽은 병력 정리
    RemoveDeadEntities();
}

// 중단 투표 ==============================================================================

namespace {
    constexpr uint32_t kAbortVoteMs = 20000;   // 투표 제한 시간 20초
}

bool BattleInstance::StartAbortVote(PlayerId leaverId, const std::vector<PlayerId>& voters)
{
    // 투표할 사람이 없거나 이미 끝난 전투면 시작하지 않음.
    if (voters.empty() || result_.finished) return false;

    // 이미 진행 중이던 투표가 있으면 새 명단과 새 20초로 다시 시작
    vote_ = AbortVote{};
    vote_.active = true;
    vote_.leaverId = leaverId;
    vote_.remainingMs = kAbortVoteMs;
    vote_.voters = voters;
    return true;
}

void BattleInstance::UpdateVote(uint32_t dtMs)
{
    if (!vote_.active) return;
    vote_.remainingMs = dtMs >= vote_.remainingMs ? 0 : vote_.remainingMs - dtMs;
}

bool BattleInstance::IsVoteExpired() const
{
    return vote_.active && vote_.remainingMs == 0;
}

void BattleInstance::CancelVote()
{
    vote_ = AbortVote{};
}

AbortVoteStart BattleInstance::BuildAbortVoteStart() const
{
    AbortVoteStart message{};
    message.partyId = partyId_;
    message.leaverId = vote_.leaverId;
    message.voteSeconds = static_cast<uint16_t>((vote_.remainingMs + 999) / 1000);
    message.totalVoters = static_cast<uint8_t>(vote_.voters.size());
    message.requestedVotes = static_cast<uint8_t>(vote_.voters.size() / 2 + 1);   // 과반
    return message;
}

bool BattleInstance::CastVote(PlayerId pid, bool stop)
{
    if (!vote_.active) return false;

    // 투표 대상은 투표 시작 시점의 남은 파티원
    if (std::find(vote_.voters.begin(), vote_.voters.end(), pid) == vote_.voters.end()) return false;

    // 한 사람이 한 번만 투표할 수 있고, 먼저 낸 표를 유지
    if (std::find(vote_.stopVotes.begin(), vote_.stopVotes.end(), pid) != vote_.stopVotes.end()) return false;
    if (std::find(vote_.continueVotes.begin(), vote_.continueVotes.end(), pid) != vote_.continueVotes.end()) return false;

    (stop ? vote_.stopVotes : vote_.continueVotes).push_back(pid);
    return true;
}

VoteOutcome BattleInstance::TallyVote() const
{
    if (!vote_.active) return VoteOutcome::Pending;

    const size_t voterCount = vote_.voters.size();
    const size_t responded = vote_.stopVotes.size() + vote_.continueVotes.size();

    // 전원이 응답했거나 제한 시간이 지났을 때만 확정
    if (responded < voterCount && vote_.remainingMs > 0) return VoteOutcome::Pending;

    // 과반 중단에 찬성하면 중단, 아니면 재개. 응답하지 않은 사람은 재개로 본다. 남은 사람이 한 명이면 그 한 명의 선택대로
    const size_t required = voterCount / 2 + 1;
    return vote_.stopVotes.size() >= required ? VoteOutcome::Abort : VoteOutcome::Continue;
}

AbortVoteResult BattleInstance::BuildAbortVoteResult(VoteOutcome outcome) const
{
    AbortVoteResult message{};
    message.partyId = partyId_;
    message.aborted = outcome == VoteOutcome::Abort ? 1 : 0;
    message.stopVotes = static_cast<uint8_t>(vote_.stopVotes.size());
    message.totalVoters = static_cast<uint8_t>(vote_.voters.size());
    return message;
}

bool BattleInstance::OnVoterLeft(PlayerId leaverId)
{
    if (!vote_.active) return false;

    // 나간 사람은 투표 명단과 이미 낸 표에서 모두 뺌. 남은 시간은 그대로 둠
    auto eraseFrom = [leaverId](std::vector<PlayerId>& ids) {
        ids.erase(std::remove(ids.begin(), ids.end(), leaverId), ids.end());
        };
    eraseFrom(vote_.voters);
    eraseFrom(vote_.stopVotes);
    eraseFrom(vote_.continueVotes);
    vote_.leaverId = leaverId;

    // 투표할 사람이 남지 않았으면 투표를 끝냄
    if (vote_.voters.empty()) {
        CancelVote();
        return false;
    }
    return true;
}