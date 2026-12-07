#pragma once
#include <vector>
#include <cstdint>
#include "Unit.h"
#include "Message.h"

class ClientSession;


using PartyId = uint32_t;
using PlayerId = uint32_t;
using MapDataId = uint8_t;

// ---- 전투 상수 ----
constexpr uint32_t kBattleTimeLimitMs = 3 * 60 * 1000; // 제한 시간 3분
constexpr uint16_t kMaxMana = 100;
constexpr uint16_t kInitialMana = 100;

// ---- 열거형 ----
enum class UnitAction : uint8_t { Move = 0, Attack = 1 };

// 구조물 종류, BATTLE_INIT의 type과 같은 값
enum class StructureKind : uint8_t { TownHall = 0, Cannon = 1, Mortar = 2, Inferno = 3 };

// 소환 거부 사유 (REQUEST_REJECTED의 errorCode로 매핑)
enum class ErrorCode : uint16_t {
    None = 0,
    NotInBattle,
    InvalidUnit,
    InvalidPosition,
    NotEnoughMana,
    UnitLimit
};

// 중단 투표 집계 결과
enum class VoteOutcome : uint8_t { Pending = 0, Abort, Continue };

// ---- 데이터 구조체 ----
struct Position {
    int32_t x = 0;
    int32_t y = 0;
};

struct PlayerState {            // 개인 마나 등 상태
    PlayerId id = 0;
    uint16_t mana = 0;
    uint16_t maxMana = kMaxMana;
};

struct BattleUnit {
    PlayerId ownerId;
    Unit unit;
    double preciseX = static_cast<double>(unit.x);
    double preciseY = static_cast<double>(unit.y);
    int attackIntervalMs = 2200;
};

struct Tower {                  // towers_ : 적 방어타워 사본
    uint32_t id = 0;
    Position pos;
    uint32_t hp = 0;
    uint32_t maxHp = 0;
    bool     destroyed = false;
    uint8_t  type = static_cast<uint8_t>(StructureKind::Cannon);   // StructureKind 값
    uint32_t cooldownMs = 0;    // 다음 공격까지 남은 시간
    int      targetUnitId = -1; // 인페르노가 붙잡고 있는 병력 ID
    uint32_t atkPercent = 100;  // 공격력 배율(%). 인원별 맵 데이터가 정함
};

struct Structure {              // townHall_ : 핵심 구조물
    uint32_t id = 0;
    Position pos;
    uint32_t hp = 0;
    uint32_t maxHp = 0;
    bool     destroyed = false;
};

struct AbortVote {              // vote_ : 중단 투표 진행 상태
    bool                  active = false;
    PlayerId              leaverId = 0;
    AbortVoteReason       reason = AbortVoteReason::Leave;
    uint32_t              remainingMs = 0;
    std::vector<PlayerId> voters;
    std::vector<PlayerId> stopVotes;
    std::vector<PlayerId> continueVotes;
};

struct BattleResultState {
    bool finished = false;
    uint8_t reason = 0;
    uint8_t destructionPct = 0;
    uint8_t stars = 0;
};

struct Result {                 // TrySpawnUnit : 검사·생성·마나 차감 결과
    bool      success = false;
    ErrorCode error = ErrorCode::None;
    uint32_t  unitId = 0;      // 성공 시 생성된 유닛 ID
};

struct Snapshot {               // BuildBattleState / BuildBattleProgress 반환

};

// 인원 수에 맞춰 고른 맵 데이터
struct MapData {
    MapDataId          id = 0;
    std::vector<Tower> towers;
    Structure          townHall;
};

struct BattleArrow {
    double x;
    double y;
    double targetX;
    double targetY;
    int targetIndex;     
    uint32_t damage;
};

// 방어타워가 쏜 포탄 (서버 내부 계산용)
struct TowerShot {
    bool     mortar = false;
    double   x = 0.0;
    double   y = 0.0;
    double   targetX = 0.0;     // 박격포: 착탄 지점
    double   targetY = 0.0;
    int      targetUnitId = -1; // 대포: 따라가는 병력
    uint32_t remainingMs = 0;   // 남은 비행 시간
    int      damage = 0;        // 발사한 타워의 공격력이 반영된 피해
};


class BattleInstance {
private:
    PartyId                  partyId_ = 0;      // 이 전투를 가진 파티
    MapDataId                mapDataId_ = 0;    // 인원에 맞춰 고른 맵
    std::vector<PlayerState> players_;          // 개인 마나 등 상태
    std::vector<BattleUnit> units_;
    uint32_t nextUnitId = 1;
    std::vector<Tower>       towers_;           // 적 방어타워 사본
    Structure                townHall_;         // 핵심 구조물
    AbortVote                vote_;             // 중단 투표 진행 상태
    uint32_t                 tick_ = 0;         // 경과 틱 수
    uint32_t                 remainingMs_ = 0;  // 남은 제한 시간
    BattleResultState result_;
    std::vector<BattleArrow> arrows_;
    std::vector<TowerShot>   towerShots_;       // 날아가는 중인 대포알과 박격포탄

public:
    explicit BattleInstance(PartyId partyId);
    ~BattleInstance() = default;

    bool Initialize(const MapData& mapData, const std::vector<PlayerId>& members); // 사본 복사와 초기화
    // 검사·생성·마나 차감
    Result TrySpawnUnit(PlayerId pid, UnitType t, Position pos,
                        const UnitUpgrades& upgrades = {});
    void Update(uint32_t dtMs);                                                    // 이동·공격·피해 계산
    void RemoveDeadEntities();                                                     // 순서를 지키며 제거
    void CheckResult();                                                            // 종료 조건 판정
    bool StartAbortVote(PlayerId leaverId, const std::vector<PlayerId>& voters,
                        AbortVoteReason reason = AbortVoteReason::Leave);          // 20초 투표 시작 (voters: 남은 파티원)
    void UpdateVote(uint32_t dtMs);                                                // 투표 남은 시간 감소
    bool IsVoteActive() const { return vote_.active; }
    bool IsVoteExpired() const;                                                    // 진행 중이고 시간이 다 됨
    void CancelVote();                                                             // 투표 상태 초기화
    AbortVoteStart BuildAbortVoteStart() const;                                    // ABORT_VOTE_START 내용
    bool CastVote(PlayerId pid, bool stop);                                        // 한 표 기록 (기록하면 true, 투표 대상이 아니거나 이미 투표했으면 false)
    VoteOutcome TallyVote() const;                                                 // 전원 응답 또는 시간 만료 시 과반 집계, 그 전에는 Pending
    AbortVoteResult BuildAbortVoteResult(VoteOutcome outcome) const;               // ABORT_VOTE_RESULT 내용
    BattleState BuildBattleState() const;
    BattleProgress BuildBattleProgress() const;
    bool IsFinished() const { return result_.finished; }
    BattleResult BuildBattleResult() const;
    Unit* FindUnit(int id);
    int CountUnits(UnitType type) const;
    void ClearUnits();
    void ClearUnits(UnitType type);
    std::vector<BattleUnit>& GetUnits();
    const std::vector<BattleUnit>& GetUnits() const;
    BattleInit BuildBattleInit() const;
    const PlayerState* FindPlayer(PlayerId pid) const;
    void UpdateArrows(double dtSeconds);
    void DamageStructure(int targetIndex, uint32_t damage);
    void UpdateTowerAttacks(uint32_t dtMs);                                        // 방어타워 -> 병력 공격 (대포, 박격포, 인페르노)
};
