#include "ClientState.h"
#include <algorithm>
#include <climits>

void ClientState::SetMyPlayerId(PlayerId id)
{
    myPlayerId_ = id;
    // 로딩 중이면 로딩이 끝날 때 로비로 전환
    if (screen_ == ScreenState::Connecting) screen_ = ScreenState::Lobby;
}

bool ClientState::AdvanceLoading()
{
    if (screen_ != ScreenState::Loading) return true;

    loadingProgress_ += 5;
    if (loadingProgress_ < 100) return false;

    if (InParty()) screen_ = ScreenState::PartyWaiting;
    else screen_ = myPlayerId_ != 0 ? ScreenState::Lobby : ScreenState::Connecting;
    return true;
}

void ClientState::OpenShop()
{
    if (screen_ == ScreenState::Lobby) screen_ = ScreenState::Shop;
}

void ClientState::CloseShop()
{
    if (screen_ == ScreenState::Shop) screen_ = ScreenState::Lobby;
}

void ClientState::ApplyPartyState(const PartySnapshot& snap)
{
    // 내가 없는 명단은 이미 나간 파티의 늦게 도착한 상태이므로 무시
    if (myPlayerId_ != 0 && !snap.members.empty()) {
        const bool hasMe = std::any_of(snap.members.begin(), snap.members.end(), [this](const PartyMemberInfo& m) { return m.playerId == myPlayerId_; });
        if (!hasMe) return;
    }

    party_ = snap;

    // 투표창은 이미 명단에서 빠진 사람의 이름을 보여줘야 하므로 명단의 이름을 기억
    for (const PartyMemberInfo& member : snap.members) knownNames_[member.playerId] = member.name;

    // 로비/대기창 단계에서만 화면을 바꾼다.
    if (screen_ == ScreenState::Lobby || screen_ == ScreenState::PartyWaiting)
        screen_ = snap.members.empty() ? ScreenState::Lobby : ScreenState::PartyWaiting;
    // 참가 응답이 오기 전에 상점을 열었으면 닫고 대기창 표시
    else if (screen_ == ScreenState::Shop && !snap.members.empty())
        screen_ = ScreenState::PartyWaiting;
}

void ClientState::ApplyLobbyState(const std::vector<LobbyMapInfo>& maps)
{
    lobbyMaps_ = maps;   // 주기 방송이므로 항상 통째로 교체
}

void ClientState::Clear()
{
    // 로비 복귀: myPlayerId_, lobbyMaps_, shop_은 유지
    party_ = PartySnapshot{};
    battleInit_ = BattleInit{};
    ClearBattleSnapshot();
    chatLog_.clear();   // 파티를 떠나면 채팅 내역도 비움
    vote_ = VoteState{};
    knownNames_.clear();
    screen_ = ScreenState::Lobby;
}

void ClientState::ReturnToParty()
{
    // 파티와 채팅 내역은 유지하고 전투 정보만 비움
    battleInit_ = BattleInit{};
    ClearBattleSnapshot();
    vote_ = VoteState{};
    screen_ = ScreenState::PartyWaiting;
}

std::string ClientState::KnownName(PlayerId id) const
{
    const auto found = knownNames_.find(id);
    return found != knownNames_.end() ? found->second : std::string();
}

void ClientState::ApplyBattleInit(const BattleInit& message)
{
    battleInit_ = message;

    // 이전 전투의 병력과 효과를 비우고 서버가 보낸 구조물로 채움
    ClearBattleSnapshot();
    battle_.mapId = message.mapId;
    for (const StructureInitInfo& structure : message.structures)
        if (structure.type <= kInfernoType) battle_.structures.push_back(structure);

    for (const PlayerInitInfo& player : message.players)
        if (player.playerId == myPlayerId_) { mana_.mana = player.mana; mana_.maxMana = player.maxMana; }

    // 결과 화면이 파티를 나간 뒤에도 남을 수 있어 진행 상황과 결과는 새 전투에서 교체
    progress_ = BattleProgress{};
    progress_.partyId = message.partyId;
    progress_.remainingSeconds = message.remainingSeconds;
    result_ = BattleResult{};
    vote_ = VoteState{};
    screen_ = ScreenState::Battle;
}

bool ClientState::ApplyUnitCreated(const UnitCreated& message)
{
    // 패킷의 ID, 좌표, HP는 uint32_t이고 화면 병력은 int로 저장
    if (message.unitId == 0 || message.unitId > INT_MAX ||
        message.ownerId == 0 ||
        message.unitType > static_cast<uint8_t>(UnitType::Giant) ||
        message.x > INT_MAX || message.y > INT_MAX ||
        message.maxHp == 0 || message.maxHp > INT_MAX ||
        message.hp > message.maxHp) {
        return false;
    }

    std::vector<UnitView>& units = battle_.units;
    const bool exists = std::any_of(units.begin(), units.end(), [&message](const UnitView& unit) { return unit.id == message.unitId; });
    if (exists) return false;

    UnitView unit;
    unit.id = message.unitId;
    unit.ownerId = message.ownerId;
    unit.type = static_cast<UnitType>(message.unitType);
    unit.x = static_cast<int>(message.x);
    unit.y = static_cast<int>(message.y);
    unit.hp = static_cast<int>(message.hp);
    unit.maxHp = static_cast<int>(message.maxHp);

    // 병종별 순서와 같은 병종 내 소환 순서 유지
    const auto position = std::find_if(units.begin(), units.end(), [&unit](const UnitView& other) { return other.type > unit.type; });
    units.insert(position, unit);
    return true;
}

void ClientState::ApplyBattleState(const BattleState& message)
{
    std::vector<UnitView>& units = battle_.units;

    for (const UnitStateInfo& state : message.units) {
        if (state.unitId == 0 || state.unitId > INT_MAX ||
            state.x > INT_MAX || state.y > INT_MAX) {
            continue;
        }

        const auto found = std::find_if(units.begin(), units.end(), [&state](const UnitView& unit) { return unit.id == state.unitId; });
        if (found == units.end()) continue;

        const int newX = static_cast<int>(state.x);
        const int newY = static_cast<int>(state.y);
        const bool moved = (found->x != newX || found->y != newY);

        if (newX != found->x) found->facingRight = (newX > found->x);

        if (moved) {
            // 바바리안·아처는 20틱, 자이언트는 40틱마다 다음 걷기 그림 표시
            const uint32_t ticksPerFrame = (found->type == UnitType::Giant) ? 40u : 20u;
            found->frame = static_cast<int>((message.serverTick / ticksPerFrame) % 3u);
        }
        else {
            found->frame = 0;
        }

        found->x = newX;
        found->y = newY;

        // 서버가 계산한 HP 반영, 늘어나는 값은 무시
        if (state.hp <= INT_MAX && static_cast<int>(state.hp) < found->hp)
            found->hp = static_cast<int>(state.hp);
    }

    // 이번 상태에 없는 병력은 서버에서 죽어서 사라진 병력이므로 화면에서도 삭제
    units.erase(
        std::remove_if(units.begin(), units.end(), [&message](const UnitView& unit) {
            return std::none_of(message.units.begin(), message.units.end(), [&unit](const UnitStateInfo& state) { return state.unitId == unit.id; });
        }),
        units.end());

    // 방어타워가 쏜 포탄과 인페르노 빔은 서버 상태로 매번 교체
    battle_.shots.clear();
    for (const TowerShotInfo& shot : message.shots) {
        if (battle_.shots.size() >= MAX_EFFECTS || shot.x > INT_MAX || shot.y > INT_MAX) break;
        battle_.shots.push_back(shot);
    }

    battle_.beams.clear();
    for (const InfernoBeamInfo& beam : message.beams) {
        if (battle_.beams.size() >= 50) break;
        battle_.beams.push_back(beam);
    }

    for (const StructureStateInfo& state : message.structures) {
        if (state.structureId == 0 || state.maxHp == 0 ||
            state.maxHp > INT_MAX || state.hp > state.maxHp) {
            continue;
        }

        for (StructureInitInfo& structure : battle_.structures) {
            if (structure.structureId != state.structureId) continue;
            structure.hp = state.hp;
            structure.maxHp = state.maxHp;
        }
    }

    battle_.arrows = message.arrows;
}

void ClientState::AppendChat(const ChatEntry& entry)
{
    chatLog_.push_back(entry);
    if (chatLog_.size() > kMaxChatLog)
        chatLog_.erase(chatLog_.begin());
}
