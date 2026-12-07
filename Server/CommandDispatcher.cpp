#include "CommandDispatcher.h"
#include "GameServer.h"
#include "Protocol.h"
#include "MapCatalog.h"
#include <iostream>

namespace {
    // 패킷 헤더의 messageType
    uint16_t MessageTypeOf(const std::vector<uint8_t>& packet)
    {
        if (packet.size() < PACKET_HEADER_SIZE) return 0;
        return static_cast<uint16_t>((packet[4] << 8) | packet[5]);
    }

    // 처리 함수를 구현하기 전까지 수신 사실만 로그로 남김
    void LogReceived(const Command& cmd, const char* name)
    {
        std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": " << name
            << " 수신 " << cmd.packet.size() << "바이트, 처리 함수 미구현" << std::endl;
    }

    // 전투 중단 투표를 시작하는 채팅 명령 "/항복", 정확히 일치할 때만 인정
    // 클라이언트가 UTF-8로 보내므로 u8 리터럴로 비교, C++20 이상에서는 char8_t라서 변환 필요
    bool IsSurrenderCommand(const std::string& text)
    {
        return text == u8"/항복";
    }

    // 채팅 본문 내용 검사: 비어 있지 않고, 올바른 UTF-8이고, 제어 문자가 없어야 함
    // 길이 한도와 도배 검사는 Party::AppendChat이 한다.
    bool IsValidChatText(const std::string& text)
    {
        if (text.empty()) return false;

        size_t i = 0;
        while (i < text.size()) {
            const uint8_t lead = static_cast<uint8_t>(text[i]);

            size_t length = 0;
            uint32_t minCodePoint = 0;
            uint32_t codePoint = 0;
            if (lead < 0x80)                length = 1;
            else if ((lead & 0xE0) == 0xC0) { length = 2; minCodePoint = 0x80;    codePoint = lead & 0x1F; }
            else if ((lead & 0xF0) == 0xE0) { length = 3; minCodePoint = 0x800;   codePoint = lead & 0x0F; }
            else if ((lead & 0xF8) == 0xF0) { length = 4; minCodePoint = 0x10000; codePoint = lead & 0x07; }
            else return false;

            if (i + length > text.size()) return false;

            if (length == 1) {
                if (lead < 0x20 || lead == 0x7F) return false;   // 줄바꿈 같은 제어 문자 거부
            }
            else {
                for (size_t k = 1; k < length; ++k) {
                    const uint8_t next = static_cast<uint8_t>(text[i + k]);
                    if ((next & 0xC0) != 0x80) return false;
                    codePoint = (codePoint << 6) | (next & 0x3F);
                }
                // 너무 길게 인코딩한 값, 범위를 넘은 값, 서로게이트 영역은 잘못된 UTF-8
                if (codePoint < minCodePoint || codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF)) return false;
            }

            i += length;
        }
        return true;
    }
}

CommandDispatcher::CommandDispatcher(GameServer& server)
    : server_(server),
    partyHandler_(PartyCommandHandler::Context{
        server.GetPartyManager(),
        [this](PlayerId pid, const PacketCodec::Packet& p) { SendToPlayer(pid, p); },
        [this](const std::vector<PlayerId>& pids, const PacketCodec::Packet& p) { SendToPlayers(pids, p); },
        [this](PlayerId pid) { auto it = players_.find(pid); return it != players_.end() ? it->second : std::string(); },
        [&server]() { server.GetLobbyBroadcaster().Invalidate(); } })
{
}

void CommandDispatcher::SendToSession(int sessionId, const PacketCodec::Packet& packet)
{
    SendToSessions({ sessionId }, packet);
}

void CommandDispatcher::SendToSessions(const std::vector<int>& sessionIds, const PacketCodec::Packet& packet)
{
    if (packet.empty() || sessionIds.empty()) return;
    server_.GetSessionManager().SendToSessions(sessionIds, reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()));
}

void CommandDispatcher::SendToPlayer(PlayerId pid, const PacketCodec::Packet& packet)
{
    auto it = playerToSession_.find(pid);
    if (it != playerToSession_.end()) SendToSession(it->second, packet);
}

void CommandDispatcher::SendToPlayers(const std::vector<PlayerId>& pids, const PacketCodec::Packet& packet)
{
    std::vector<int> ids;
    for (PlayerId pid : pids) {
        auto it = playerToSession_.find(pid);
        if (it != playerToSession_.end()) ids.push_back(it->second);
    }
    SendToSessions(ids, packet);
}

void CommandDispatcher::SendBattleState(const BattleState& message)
{
    const Party* party = server_.GetPartyManager().GetParty(message.partyId);

    if (!party || party->Status() != PartyStatus::Running)
    {
        return;
    }

    const PacketCodec::Packet packet = PacketCodec::Encode(message, 0);

    if (packet.empty())
    {
        std::cout << "[BATTLE_STATE] Encode failed\n";
        return;
    }

    // 전체 접속자가 아니라 해당 파티원에게만 전송
    SendToPlayers(party->Members(), packet);
}

void CommandDispatcher::SendBattleProgress(const BattleProgress& message)
{
    const Party* party = server_.GetPartyManager().GetParty(message.partyId);
    if (!party || party->Status() != PartyStatus::Running) {
        return;
    }

    const PacketCodec::Packet packet = PacketCodec::Encode(message, 0);
    if (packet.empty()) {
        std::cout << "[BATTLE_PROGRESS] Encode failed\n";
        return;
    }

    SendToPlayers(party->Members(), packet);
}

void CommandDispatcher::SendBattleResult(const BattleResult& message)
{
    Party* party = server_.GetPartyManager().GetParty(message.partyId);
    if (!party || party->Status() != PartyStatus::Running) {
        return;
    }

    const PacketCodec::Packet packet = PacketCodec::Encode(message, 0);
    if (packet.empty()) {
        std::cout << "[BATTLE_RESULT] Encode failed\n";
        return;
    }

    SendToPlayers(party->Members(), packet);
    party->SetStatus(PartyStatus::Finished);

    const MapId mapId = party->GetMapId();
    if (mapId == 0 || message.stars > 3) {
        return;
    }

    const auto stageIndex = static_cast<std::size_t>(mapId - 1);
    for (PlayerId pid : party->Members()) {
        const auto it = shopByPlayer_.find(pid);
        if (it == shopByPlayer_.end()) {
            continue;
        }

        ShopState& shop = it->second;
        if (stageIndex >= shop.bestStars.size()) {
            continue;
        }

        uint8_t& best = shop.bestStars[stageIndex];
        if (message.stars > best) {
            shop.stars = static_cast<uint16_t>(shop.stars + message.stars - best);
            best = message.stars;
            SendToPlayer(pid, PacketCodec::Encode(shop));
        }
    }
}

PlayerId CommandDispatcher::PlayerOf(int sessionId) const
{
    auto it = sessionToPlayer_.find(sessionId);
    return it == sessionToPlayer_.end() ? kInvalidPlayerId : it->second;
}

void CommandDispatcher::Dispatch(const Command& cmd)
{
    switch (cmd.type) {
    case Command::Type::Packet:
        DispatchPacket(cmd);
        break;
    case Command::Type::Disconnected:
        HandleDisconnect(cmd.sessionId);
        break;
    }
}

void CommandDispatcher::DispatchPacket(const Command& cmd)
{
    const uint16_t type = MessageTypeOf(cmd.packet);

    switch (static_cast<MessageType>(type)) {
    case MessageType::HELLO:            HandleHello(cmd);           break;
    case MessageType::JOIN_MAP:         HandleJoinMap(cmd);         break;
    case MessageType::START_GAME:       HandleStartGame(cmd);       break;
    case MessageType::LEAVE_PARTY:      HandleLeaveParty(cmd);      break;
    case MessageType::CHAT_SEND:        HandleChatSend(cmd);        break;
    case MessageType::SHOP_REQUEST:     HandleShopRequest(cmd);     break;
    case MessageType::SPAWN_REQUEST:    HandleSpawn(cmd);           break;
    case MessageType::ABORT_VOTE_CAST:  HandleVoteCast(cmd);   break;

    default:
        // 서버가 보내는 종류이거나 정의되지 않은 종류
        std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": 처리하지 않는 메시지 종류 "
            << type << " " << cmd.packet.size() << "바이트" << std::endl;
        break;
    }
}

void CommandDispatcher::HandleHello(const Command& cmd)
{
    Hello hello;
    PacketHeader header;
    if (!PacketCodec::Decode(cmd.packet, hello, &header)) {
        std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": HELLO 디코딩 실패" << std::endl;
        return;
    }
    if (PlayerOf(cmd.sessionId) != kInvalidPlayerId) return;   // 중복 HELLO 무시

    const PlayerId pid = nextPlayerId_++;
    sessionToPlayer_[cmd.sessionId] = pid;
    playerToSession_[pid] = cmd.sessionId;
    players_[pid] = hello.name;
    const ShopState& shop = shopByPlayer_.try_emplace(pid).first->second;
    std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": HELLO \"" << hello.name << "\" -> 플레이어 " << pid << std::endl;

    Welcome welcome;
    welcome.playerId = pid;
    SendToSession(cmd.sessionId, PacketCodec::Encode(welcome, header.requestId));
    SendToSession(cmd.sessionId, PacketCodec::Encode(shop));
    server_.GetLobbyBroadcaster().Invalidate();
}

void CommandDispatcher::HandleJoinMap(const Command& cmd)
{
    const PlayerId pid = PlayerOf(cmd.sessionId);
    if (pid == kInvalidPlayerId) { std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": HELLO 전 JOIN_MAP 무시" << std::endl; return; }
    partyHandler_.HandleJoinMap(cmd, pid);
}

void CommandDispatcher::HandleLeaveParty(const Command& cmd)
{
    const PlayerId pid = PlayerOf(cmd.sessionId);
    if (pid == kInvalidPlayerId) { std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": HELLO 전 LEAVE_PARTY 무시" << std::endl; return; }
    partyHandler_.HandleLeaveParty(cmd, pid);
}
void CommandDispatcher::HandleChatSend(const Command& cmd)
{
    ChatSend request;
    PacketHeader header;

    if (!PacketCodec::Decode(cmd.packet, request, &header)) {
        std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": CHAT_SEND 디코딩 실패" << std::endl;
        return;
    }

    // 보낸 사람은 요청 본문이 아니라 접속 세션으로 확인
    const PlayerId pid = PlayerOf(cmd.sessionId);
    if (pid == kInvalidPlayerId) {
        std::cout << "[CommandDispatcher] 세션 " << cmd.sessionId << ": HELLO 전 CHAT_SEND 무시" << std::endl;
        return;
    }

    // 채팅은 같은 파티 안에서만 주고받음, 파티가 없으면 거절 사유를 알림
    PartyManager& parties = server_.GetPartyManager();
    if (!parties.IsInParty(pid)) {
        RequestRejected rejected;
        rejected.rejectedType = static_cast<uint16_t>(MessageType::CHAT_SEND);
        rejected.errorCode = static_cast<uint16_t>(PartyError::NotInParty);
        SendToSession(cmd.sessionId, PacketCodec::Encode(rejected, header.requestId));
        return;
    }

    // 정상 클라이언트는 보내지 않는 본문이므로 알리지 않고 버림
    if (!IsValidChatText(request.text)) {
        std::cout << "[CommandDispatcher] 플레이어 " << pid << ": 잘못된 CHAT_SEND 본문 무시 ("
            << request.text.size() << "바이트)" << std::endl;
        return;
    }

    const PartyId partyId = parties.PartyOf(pid);
    Party* party = parties.GetParty(partyId);
    if (!party) return;

    // "/항복"은 채팅 내역에 저장하거나 방송하지 않고 중단 투표 요청으로 처리, 전투 중이 아니면 일반 채팅
    if (IsSurrenderCommand(request.text) && HandleSurrenderRequest(partyId, pid)) return;

    // 길이와 도배를 검사하고 파티의 채팅 내역에 저장
    const ChatResult result = party->AppendChat(pid, request.text);
    if (result == ChatResult::Blocked) {
        // 도배로 막힌 사람에게는 사유를 알림
        RequestRejected rejected;
        rejected.rejectedType = static_cast<uint16_t>(MessageType::CHAT_SEND);
        rejected.errorCode = static_cast<uint16_t>(PartyError::ChatBlocked);
        SendToSession(cmd.sessionId, PacketCodec::Encode(rejected, header.requestId));
        std::cout << "[CommandDispatcher] 플레이어 " << pid << ": 도배 제한으로 CHAT_SEND 거절" << std::endl;
        return;
    }
    if (result != ChatResult::Ok) {
        std::cout << "[CommandDispatcher] 플레이어 " << pid << ": 길이 초과 CHAT_SEND 무시 ("
            << request.text.size() << "바이트)" << std::endl;
        return;
    }

    ChatMessage chat;
    chat.senderId = pid;
    chat.text = request.text;
    chat.textLength = static_cast<uint16_t>(chat.text.size());

    // 보낸 사람을 포함한 같은 파티 전체에 방송, 공통 이벤트이므로 requestId는 0을 사용한다.
    SendToPlayers(parties.MembersOf(partyId), PacketCodec::Encode(chat, 0));

    std::cout << "[CHAT_MESSAGE] partyId=" << partyId << " senderId=" << pid
        << " 본문 " << chat.text.size() << "바이트" << std::endl;
}

void CommandDispatcher::HandleShopRequest(const Command& cmd)
{
    ShopRequest request{};
    PacketHeader header{};
    if (!PacketCodec::Decode(cmd.packet, request, &header)) {
        return;
    }

    const PlayerId pid = PlayerOf(cmd.sessionId);
    const auto it = shopByPlayer_.find(pid);
    if (it == shopByPlayer_.end()) {
        return;
    }

    auto reject = [&](ShopError error) {
        RequestRejected reply{};
        reply.rejectedType = static_cast<uint16_t>(MessageType::SHOP_REQUEST);
        reply.errorCode = static_cast<uint16_t>(error);
        SendToSession(cmd.sessionId, PacketCodec::Encode(reply, header.requestId));
    };

    const PartyManager& parties = server_.GetPartyManager();
    const Party* party = parties.GetParty(parties.PartyOf(pid));
    if (party && party->Status() != PartyStatus::Waiting) {
        reject(ShopError::NotAvailable);
        return;
    }

    ShopState& shop = it->second;
    const ShopAction action = static_cast<ShopAction>(request.action);
    if (action == ShopAction::Reset) {
        shop.upgrades = UnitUpgrades{};
        shop.stars = static_cast<uint16_t>(
            shop.bestStars[0] + shop.bestStars[1] + shop.bestStars[2]);
    }
    else {
        uint8_t* level = nullptr;
        switch (action) {
        case ShopAction::UpgradeAttack:
            level = &shop.upgrades.attackLevel;
            break;
        case ShopAction::UpgradeMoveSpeed:
            level = &shop.upgrades.moveSpeedLevel;
            break;
        case ShopAction::UpgradeAttackSpeed:
            level = &shop.upgrades.attackSpeedLevel;
            break;
        default:
            reject(ShopError::InvalidAction);
            return;
        }

        constexpr uint8_t maxUpgradeLevel = 3;
        if (*level >= maxUpgradeLevel) {
            reject(ShopError::MaxLevel);
            return;
        }

        const uint16_t cost = *level + 1;
        if (shop.stars < cost) {
            reject(ShopError::NotEnoughStars);
            return;
        }

        shop.stars -= cost;
        ++(*level);
    }

    SendToSession(cmd.sessionId, PacketCodec::Encode(shop, header.requestId));
}

void CommandDispatcher::HandleSpawn(const Command& cmd) {
    SpawnRequest request;
    PacketHeader header;

    if (!PacketCodec::Decode(cmd.packet, request, &header))
    {
        std::cout << "[SPAWN_REQUEST] Decode failed\n";
        return;
    }

    auto reject = [&](ErrorCode error) {
        RequestRejected message;

        message.rejectedType =
            static_cast<uint16_t>(MessageType::SPAWN_REQUEST);
        message.errorCode = static_cast<uint16_t>(error);

        SendToSession(cmd.sessionId, PacketCodec::Encode(message, header.requestId));
        };

    // 소유자는 요청 본문이 아니라 접속 세션으로 확인한다.
    const PlayerId pid = PlayerOf(cmd.sessionId);
    PartyManager& parties = server_.GetPartyManager();

    if (pid == kInvalidPlayerId || !parties.IsInParty(pid))
    {
        reject(ErrorCode::NotInBattle);
        return;
    }

    const PartyId partyId = parties.PartyOf(pid);
    const Party* party = parties.GetParty(partyId);
    BattleInstance* battle = server_.FindBattle(partyId);

    if (!party || party->Status() != PartyStatus::Running || !battle)
    {
        reject(ErrorCode::NotInBattle);
        return;
    }

    // 패킷 좌표는 uint32_t이고 Unit 좌표는 int이므로 가능한 범위 검사 
    if (request.x > static_cast<uint32_t>(INT_MAX) || request.y > static_cast<uint32_t>(INT_MAX))
    {
        reject(ErrorCode::InvalidPosition);
        return;
    }

    Position position{
        static_cast<int32_t>(request.x),
        static_cast<int32_t>(request.y)
    };

    const auto shop = shopByPlayer_.find(pid);
    if (shop == shopByPlayer_.end()) {
        reject(ErrorCode::NotInBattle);
        return;
    }

    const Result result = battle->TrySpawnUnit(
        pid,
        static_cast<UnitType>(request.unitType),
        position,
        shop->second.upgrades);

    if (!result.success) {
        reject(result.error);
        return;
    }

    // 병종별 정렬 삽입이므로 반환된 ID로 조회한다.
    Unit* unit = battle->FindUnit(static_cast<int>(result.unitId));

    if (!unit)
    {
        std::cout << "[SPAWN_REQUEST] Created unit not found\n";
        return;
    }

    UnitCreated created;
    created.unitId = static_cast<uint32_t>(unit->GetId());
    created.ownerId = pid;
    created.unitType = static_cast<uint8_t>(unit->GetType());
    created.x = static_cast<uint32_t>(unit->x);
    created.y = static_cast<uint32_t>(unit->y);
    created.hp = static_cast<uint32_t>(unit->GetHp());
    created.maxHp = static_cast<uint32_t>(unit->GetMaxHp());

    // 생성 이벤트는 요청자를 포함한 같은 파티 전체에 전송
    // 공통 이벤트이므로 requestId는 0을 사용한다.
    SendToPlayers(party->Members(), PacketCodec::Encode(created, 0));

    // 차감된 마나는 요청한 사람에게만 전송
    const PlayerState* player = battle->FindPlayer(pid);
    if (player != nullptr) {
        ManaState mana;
        mana.mana = player->mana;
        mana.maxMana = player->maxMana;
        SendToSession(cmd.sessionId, PacketCodec::Encode(mana, header.requestId));
    }

    std::cout
        << "[UNIT_CREATED] partyId=" << partyId
        << " unitId=" << created.unitId
        << " ownerId=" << created.ownerId
        << " type=" << static_cast<unsigned>(created.unitType)
        << " position=(" << created.x << ", " << created.y << ")"
        << '\n';
}

void CommandDispatcher::HandleVoteCast(const Command& cmd)
{
    AbortVoteCast request;
    PacketHeader header;

    if (!PacketCodec::Decode(cmd.packet, request, &header)) {
        std::cout << "[ABORT_VOTE_CAST] Decode failed\n";
        return;
    }

    auto reject = [&](ErrorCode error) {
        RequestRejected message;
        message.rejectedType = static_cast<uint16_t>(MessageType::ABORT_VOTE_CAST);
        message.errorCode = static_cast<uint16_t>(error);
        SendToSession(cmd.sessionId, PacketCodec::Encode(message, header.requestId));
        };

    // 투표자는 요청 본문이 아니라 접속 세션과 서버의 파티 소속 기록으로 확인
    const PlayerId pid = PlayerOf(cmd.sessionId);
    PartyManager& parties = server_.GetPartyManager();

    if (pid == kInvalidPlayerId || !parties.IsInParty(pid) || parties.PartyOf(pid) != request.partyId) {
        reject(ErrorCode::NotInBattle);
        return;
    }

    const PartyId partyId = request.partyId;
    const Party* party = parties.GetParty(partyId);
    BattleInstance* battle = server_.FindBattle(partyId);

    if (!party || party->Status() != PartyStatus::Running || !battle) {
        reject(ErrorCode::NotInBattle);
        return;
    }

    // 제한 시간이 지났거나 이미 확정된 투표에 늦게 도착한 응답은 오류가 아니므로 무시
    if (!battle->IsVoteActive()) {
        std::cout << "[ABORT_VOTE_CAST] partyId=" << partyId << " playerId=" << pid
            << " 진행 중인 투표가 없어 무시" << std::endl;
        return;
    }

    if (!battle->CastVote(pid, request.stop != 0)) {
        std::cout << "[ABORT_VOTE_CAST] partyId=" << partyId << " playerId=" << pid
            << " 이미 투표했거나 투표 대상이 아니어서 무시" << std::endl;
        return;
    }

    std::cout << "[ABORT_VOTE_CAST] partyId=" << partyId << " playerId=" << pid
        << " 선택=" << (request.stop != 0 ? "중단" : "재개") << std::endl;

    ResolveAbortVote(partyId);   // 마지막 응답이면 바로 확정
}

bool CommandDispatcher::StartAbortVote(PartyId partyId, PlayerId leaverId, AbortVoteReason reason)
{
    const Party* party = server_.GetPartyManager().GetParty(partyId);
    BattleInstance* battle = server_.FindBattle(partyId);

    // 마지막 사람이 나가 파티가 사라졌다면 투표할 사람이 없음. 남은 전투는 BattleManager가 정리
    if (!party || party->IsEmpty() || !battle) return false;

    if (!battle->StartAbortVote(leaverId, party->Members(), reason)) return false;

    SendAbortVoteStart(partyId);
    return true;
}

bool CommandDispatcher::HandleSurrenderRequest(PartyId partyId, PlayerId requesterId)
{
    const Party* party = server_.GetPartyManager().GetParty(partyId);
    BattleInstance* battle = server_.FindBattle(partyId);
    if (!party || party->Status() != PartyStatus::Running || !battle) return false;

    // 이미 진행 중인 투표를 새로 시작하면 시간과 표가 초기화되므로 요청만 무시
    if (battle->IsVoteActive()) {
        std::cout << "[ABORT_VOTE] partyId=" << partyId << " playerId=" << requesterId
            << " 이미 투표가 진행 중이어서 /항복 무시" << std::endl;
        return true;
    }

    if (!StartAbortVote(partyId, requesterId, AbortVoteReason::Request)) return true;

    std::cout << "[ABORT_VOTE] partyId=" << partyId << " playerId=" << requesterId
        << " /항복으로 중단 투표 시작" << std::endl;

    // 요청한 사람은 중단에 찬성한 것으로 보고 한 표를 넣음, 혼자라면 바로 확정
    battle->CastVote(requesterId, true);
    ResolveAbortVote(partyId);
    return true;
}

void CommandDispatcher::SendAbortVoteStart(PartyId partyId)
{
    const Party* party = server_.GetPartyManager().GetParty(partyId);
    BattleInstance* battle = server_.FindBattle(partyId);
    if (!party || party->IsEmpty() || !battle || !battle->IsVoteActive()) return;

    const AbortVoteStart message = battle->BuildAbortVoteStart();
    const PacketCodec::Packet packet = PacketCodec::Encode(message, 0);   // 공통 이벤트이므로 requestId는 0
    if (packet.empty()) {
        std::cout << "[ABORT_VOTE_START] Encode failed\n";
        battle->CancelVote();
        return;
    }

    SendToPlayers(party->Members(), packet);

    std::cout << "[ABORT_VOTE_START] partyId=" << partyId
        << " leaverId=" << message.leaverId
        << " voters=" << static_cast<unsigned>(message.totalVoters)
        << " requested=" << static_cast<unsigned>(message.requestedVotes)
        << " seconds=" << message.voteSeconds << std::endl;
}

void CommandDispatcher::HandleLeaveDuringBattle(PartyId partyId, PlayerId leaverId)
{
    Party* party = server_.GetPartyManager().GetParty(partyId);

    // 마지막 사람이 나가 파티가 사라졌다면 남은 전투는 BattleManager가 정리
    if (!party || party->IsEmpty()) return;

    BattleInstance* battle = server_.FindBattle(partyId);
    if (!battle) {
        // 파티는 진행 중인데 전투가 없는 불일치 상태. 스테이지가 잠긴 채 멈추지 않도록 대기 상태로 되돌림.
        std::cout << "[ABORT_VOTE] partyId=" << partyId << " 진행 중인데 전투가 없어 대기 상태로 복귀" << std::endl;
        party->SetStatus(PartyStatus::Waiting);
        partyHandler_.BroadcastPartyState(partyId);
        server_.GetLobbyBroadcaster().Invalidate();
        return;
    }

    // 투표 도중 추가 이탈 시에도 기존 표를 버리고 남은 파티원으로 새 투표 시작
    StartAbortVote(partyId, leaverId);
}

void CommandDispatcher::ResolveAbortVote(PartyId partyId)
{
    BattleInstance* battle = server_.FindBattle(partyId);
    if (!battle || !battle->IsVoteActive()) return;

    const VoteOutcome outcome = battle->TallyVote();
    if (outcome == VoteOutcome::Pending) return;   // 아직 응답을 기다리는 중

    // 투표 상태를 지우기 전에 결과 내용을 만든다.
    const AbortVoteResult result = battle->BuildAbortVoteResult(outcome);
    battle->CancelVote();

    Party* party = server_.GetPartyManager().GetParty(partyId);
    if (party && !party->IsEmpty()) {
        const PacketCodec::Packet packet = PacketCodec::Encode(result, 0);   // 공통 이벤트이므로 requestId는 0
        if (packet.empty()) std::cout << "[ABORT_VOTE_RESULT] Encode failed\n";
        else SendToPlayers(party->Members(), packet);
    }

    std::cout << "[ABORT_VOTE_RESULT] partyId=" << partyId
        << " aborted=" << static_cast<unsigned>(result.aborted)
        << " stopVotes=" << static_cast<unsigned>(result.stopVotes)
        << " totalVoters=" << static_cast<unsigned>(result.totalVoters) << std::endl;

    if (outcome != VoteOutcome::Abort) return;   // 부결이면 전투는 그대로 계속

    // 가결: 전투를 정리하고 파티를 대기 상태로 되돌린다. 파티 명단은 그대로 유지
    server_.GetBattleManager().RemoveBattle(partyId);
    if (party) {
        party->SetStatus(PartyStatus::Waiting);
        partyHandler_.BroadcastPartyState(partyId);   // 남은 파티원이 대기실 명단을 다시 받음
    }
    server_.GetLobbyBroadcaster().Invalidate();

    std::cout << "[ABORT_VOTE] partyId=" << partyId << " 전투 정리 후 대기 상태로 복귀" << std::endl;
}

void CommandDispatcher::UpdateAbortVotes(uint32_t dtMs)
{
    // 집계하면 전투를 지울 수 있으므로, 만료된 파티는 순회가 끝난 뒤에 처리
    std::vector<PartyId> expired;

    for (auto& entry : server_.GetBattleManager().Battles()) {
        BattleInstance& battle = *entry.second;
        if (!battle.IsVoteActive()) continue;

        // 전투가 이미 끝났다면
        if (battle.IsFinished()) {
            battle.CancelVote();
            continue;
        }

        battle.UpdateVote(dtMs);
        if (battle.IsVoteExpired()) expired.push_back(entry.first);
    }

    // 시간이 만료되면 응답하지 않은 사람은 재개로 보고 집계
    for (PartyId partyId : expired) ResolveAbortVote(partyId);
}

void CommandDispatcher::HandleStartGame(const Command& cmd)
{
    StartGame request;
    PacketHeader header;

    if (!PacketCodec::Decode(cmd.packet, request, &header)) {
        std::cout << "[START_GAME] Decode failed\n";
        return;
    }

    auto reject = [&](PartyError error) {
        RequestRejected message;
        message.rejectedType =
            static_cast<uint16_t>(MessageType::START_GAME);
        message.errorCode = static_cast<uint16_t>(error);

        SendToSession(
            cmd.sessionId,
            PacketCodec::Encode(message, header.requestId));
        };

    const PlayerId pid = PlayerOf(cmd.sessionId);
    PartyManager& parties = server_.GetPartyManager();

    // 클라이언트가 보낸 partyId를 서버 소속 정보와 비교한다.
    if (pid == kInvalidPlayerId || !parties.IsInParty(pid) || parties.PartyOf(pid) != request.partyId) {
        reject(PartyError::NotInParty);
        return;
    }

    Party* party = parties.GetParty(request.partyId);
    if (!party) {
        reject(PartyError::NotInParty);
        return;
    }

    if (party->Leader() != pid) {
        reject(PartyError::NotLeader);
        return;
    }

    if (!party->CanStart(pid) ||
        server_.FindBattle(request.partyId) != nullptr) {
        reject(PartyError::StageLocked);
        return;
    }

    // 확정된 인원에 맞는 스테이지 맵 데이터 생성
    MapData map;
    if (!server_.GetBattleManager().ResolveMapData(static_cast<MapDataId>(party->GetMapId()), party->Size(), map)) {
        reject(PartyError::InvalidStage);
        return;
    }

    // 전투 생성과 보관은 BattleManager가 한다.
    BattleInstance* battle = nullptr;
    const BattleCreateResult created = server_.GetBattleManager().CreateBattle(party->Id(), map, party->Members(), battle);

    if (created == BattleCreateResult::AlreadyExists) {
        reject(PartyError::StageLocked);
        return;
    }

    if (created != BattleCreateResult::Created) {
        std::cout << "[START_GAME] Battle initialization failed\n";
        reject(PartyError::InvalidStage);
        return;
    }

    const BattleInit init = battle->BuildBattleInit();
    const PacketCodec::Packet packet =
        PacketCodec::Encode(init, header.requestId);

    if (packet.empty()) {
        std::cout << "[START_GAME] BATTLE_INIT encoding failed\n";
        server_.GetBattleManager().RemoveBattle(party->Id());   // 시작하지 못했으니 보관하지 않는다.
        return;
    }

    // 초기화와 보관이 끝난 뒤 시작 상태로 변경한다.
    party->SetStatus(PartyStatus::Running);
    server_.GetLobbyBroadcaster().Invalidate();

    SendToPlayers(party->Members(), packet);

    std::cout << "[START_GAME] partyId=" << party->Id()
        << " members=" << party->Size()
        << " battle initialized\n";
}

void CommandDispatcher::HandleDisconnect(int sessionId)
{
    std::cout << "[CommandDispatcher] 세션 " << sessionId << ": 연결 종료 이벤트 수신" << std::endl;

    auto it = sessionToPlayer_.find(sessionId);
    if (it == sessionToPlayer_.end()) return;   // HELLO 전에 끊김
    const PlayerId pid = it->second;

    // 전투 중(Running)에 끊긴 것인지 제거하기 전에 기록한다.
    const PartyId partyId = server_.GetPartyManager().PartyOf(pid);
    const Party* partyBefore = server_.GetPartyManager().GetParty(partyId);
    const bool wasRunning = partyBefore && partyBefore->Status() == PartyStatus::Running;

    partyHandler_.HandlePlayerLeft(pid);        // 파티에서 제거, 남은 파티원에게 PARTY_STATE
    if (wasRunning) HandleLeaveDuringBattle(partyId, pid);   // 이탈자의 유닛은 맵에 남고, 남은 파티원이 중단 여부를 투표
    sessionToPlayer_.erase(it);
    playerToSession_.erase(pid);
    players_.erase(pid);
    shopByPlayer_.erase(pid);
    server_.GetLobbyBroadcaster().Invalidate();
}