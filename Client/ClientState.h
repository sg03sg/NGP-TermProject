#pragma once
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "../Unit.h"       // UnitType, using namespace std보다 먼저 windows.h 포함 필요
#include "Message.h"       // PartyState
#include "LobbyState.h"    // LobbyMapInfo (LOBBY_STATE)

using PlayerId = uint32_t;

// 화면 단계, 한 번에 한 화면만 해당
enum class ScreenState : uint8_t {
    Loading,        // 닉네임 입력과 로딩 화면
    Connecting,     // 로딩이 끝났지만 WELCOME을 받기 전
    Lobby,          // 스테이지 목록
    Shop,           // 상점, 로비에서만 열림
    PartyWaiting,   // 파티 대기창
    Battle,         // 전투 화면
    Result          // 결과 화면
};

using PartySnapshot = PartyState;   // message.h의 PartyState

// 채팅창에 보여줄 한 줄, senderId가 0이면 서버가 보낸 것이 아니라 클라이언트가 만든 알림
struct ChatEntry {
    PlayerId    senderId = 0;
    std::string name;    // 보낸 사람 이름, UTF-8
    std::string text;    // 본문, UTF-8
};

constexpr size_t kMaxChatLog = 100;   // 클라이언트가 보관하는 채팅 줄 수, 서버가 보관하는 내역 수와 같음

// 중단 투표창에 보여줄 상태
struct VoteState {
    bool        active = false;       // 투표창 표시 여부
    bool        voted = false;        // 내 응답 전송 여부
    bool        choseStop = false;    // 내가 고른 응답이 중단인지 여부
    uint32_t    partyId = 0;
    bool        requested = false;    // 이탈이 아니라 파티원의 중단 요청으로 시작된 투표 여부
    std::string leaverName;           // 나간 사람 또는 중단을 요청한 사람 이름, UTF-8
    uint8_t     requestedVotes = 0;   // 중단에 필요한 찬성 수
    uint8_t     totalVoters = 0;      // 투표 인원
    uint16_t    voteSeconds = 0;      // 투표 제한 시간, 남은 시간 막대의 기준
    std::chrono::steady_clock::time_point deadline;   // 투표 마감 시각
};

// 구조물 종류, BATTLE_INIT의 type 값
constexpr uint8_t kTownHallType = 0;
constexpr uint8_t kCannonType = 1;
constexpr uint8_t kMortarType = 2;
constexpr uint8_t kInfernoType = 3;

// 화면에 그릴 병력 하나
struct UnitView {
    uint32_t id = 0;
    PlayerId ownerId = 0;
    UnitType type = UnitType::Barbarian;
    int      x = 0;
    int      y = 0;
    int      hp = 0;
    int      maxHp = 0;
    int      frame = 0;             // 걷기 그림 번호
    bool     facingRight = false;
};

// 전투 화면에 그릴 대상 전체, 여러 패킷의 내용을 누적
struct BattleSnapshot {
    uint8_t                        mapId = 0;    // 스테이지 번호
    std::vector<UnitView>          units;        // 병종 순서, 같은 병종은 소환 순서
    std::vector<StructureInitInfo> structures;   // 파괴된 구조물은 hp 0
    std::vector<ArrowStateInfo>    arrows;
    std::vector<TowerShotInfo>     shots;        // 대포알과 박격포탄
    std::vector<InfernoBeamInfo>   beams;
};

class ClientState {
private:
    // 로비·파티 ----
    PlayerId                  myPlayerId_ = 0;                // 내 식별자
    PartySnapshot             party_;                         // 파티 명단 상태
    std::vector<LobbyMapInfo> lobbyMaps_;                     // 로비 스테이지 현황
    ScreenState               screen_ = ScreenState::Loading; // 현재 화면 단계
    int                       loadingProgress_ = 0;           // 로딩 막대 비율
    ShopState                 shop_{};                        // 보유 별, 강화 단계, 스테이지별 최고 별
    BattleInit                battleInit_;                    // 전투 시작 때 받은 파티 번호와 참가자, 구조물 정보

    // 채팅
    std::vector<ChatEntry>    chatLog_;                          // 받은 채팅 내역

    // 전투 상태·결과
    BattleSnapshot                  battle_;        // 전투 화면에 그릴 대상
    ManaState                       mana_{};        // 내 마나
    BattleProgress                  progress_{};    // 남은 시간과 별
    BattleResult                    result_{};      // 마지막 전투 결과
    VoteState                       vote_;          // 중단 투표 표시 상태
    std::map<PlayerId, std::string> knownNames_;    // 파티 명단에서 본 이름, 나간 사람의 이름 표시에 사용

    void ClearBattleSnapshot() { battle_ = BattleSnapshot{}; }

public:
    //로비·파티 ----
    void SetMyPlayerId(PlayerId id);                              // WELCOME: 내 ID 저장
    bool AdvanceLoading();                                        // 로딩 막대 진행, 로딩이 끝났으면 true
    void OpenShop();                                              // 로비에서만 상점 열기
    void CloseShop();                                             // 상점을 닫고 로비로 복귀
    void ApplyShopState(const ShopState& shop) { shop_ = shop; }
    void ApplyPartyState(const PartySnapshot& snap);              // 명단과 방장 교체
    void ApplyLobbyState(const std::vector<LobbyMapInfo>& maps);  // 로비 현황 교체

    // 전투
    void ApplyBattleInit(const BattleInit& message);
    bool ApplyUnitCreated(const UnitCreated& message);            // 병력을 추가했으면 true
    void ApplyBattleState(const BattleState& message);
    void ApplyManaState(const ManaState& mana) { mana_ = mana; }
    void ApplyBattleProgress(const BattleProgress& progress) { progress_ = progress; }
    void ApplyBattleResult(const BattleResult& result) { result_ = result; screen_ = ScreenState::Result; vote_ = VoteState{}; }

    void AppendChat(const ChatEntry& entry);                      // 채팅 한 줄 추가, 넘치면 오래된 것부터 삭제
    void ApplyVoteState(const VoteState& vote) { vote_ = vote; }  // 투표 진행 상황 반영
    void ReturnToParty();                                         // 중단 가결 후 파티 대기창으로 복귀
    std::string KnownName(PlayerId id) const;                     // 명단에서 본 이름, 없으면 빈 문자열
    const VoteState& Vote() const { return vote_; }
    const BattleInit& BattleInfo() const { return battleInit_; }
    const BattleSnapshot& Battle() const { return battle_; }
    const ManaState& Mana() const { return mana_; }
    const BattleProgress& Progress() const { return progress_; }
    const BattleResult& Result() const { return result_; }
    const std::vector<ChatEntry>& ChatLog() const { return chatLog_; }
    void Clear();                                                 // 로비 복귀 시 초기화


    PlayerId                         MyPlayerId() const { return myPlayerId_; }
    ScreenState                      Screen()     const { return screen_; }
    int                              LoadingProgress() const { return loadingProgress_; }
    const ShopState&                 Shop()       const { return shop_; }
    const PartySnapshot& Party()      const { return party_; }
    const std::vector<LobbyMapInfo>& LobbyMaps()  const { return lobbyMaps_; }
    bool InParty() const { return !party_.members.empty(); }
    bool IsPartyLeader() const { return InParty() && party_.leaderId == myPlayerId_; }
};
