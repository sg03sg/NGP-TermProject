#pragma once
#include <map>
#include <string>
#include <vector>
#include "Command.h"
#include "PacketCodec.h"
#include "PartyCommandHandler.h"

class GameServer;

// 요청 큐에서 꺼낸 요청을 messageType별 처리 함수로 분배
// 워커 스레드에서만 호출
class CommandDispatcher {
private:
    GameServer& server_;

    // 접속 상태: sessionId <-> playerId. 워커 스레드만 접근하므로 락이 없다.
    std::map<int, PlayerId>         sessionToPlayer_;
    std::map<PlayerId, int>         playerToSession_;
    std::map<PlayerId, std::string> players_;   // playerId -> 닉네임
    PlayerId                        nextPlayerId_ = 1;
    std::map<PlayerId, ShopState>   shopByPlayer_;

    PartyCommandHandler             partyHandler_;   // 장현우: 로비·파티

    // 전송 보조 (인코딩 실패로 빈 패킷이면 보내지 않는다)
    void SendToSession(int sessionId, const PacketCodec::Packet& packet);
    void SendToSessions(const std::vector<int>& sessionIds, const PacketCodec::Packet& packet);
    void SendToPlayer(PlayerId pid, const PacketCodec::Packet& packet);
    void SendToPlayers(const std::vector<PlayerId>& pids, const PacketCodec::Packet& packet);
    PlayerId PlayerOf(int sessionId) const;   // HELLO 전이면 kInvalidPlayerId

    void DispatchPacket(const Command& cmd);

    // 접속
    void HandleHello(const Command& cmd);
    void HandleDisconnect(int sessionId);

    // 로비와 파티
    void HandleJoinMap(const Command& cmd);
    void HandleStartGame(const Command& cmd);
    void HandleLeaveParty(const Command& cmd);

    // 채팅
    void HandleChatSend(const Command& cmd);

    // 상점
    void HandleShopRequest(const Command& cmd);

    // 전투
    void HandleSpawn(const Command& cmd);
    void HandleVoteCast(const Command& cmd);
    bool StartAbortVote(PartyId partyId, PlayerId leaverId, AbortVoteReason reason = AbortVoteReason::Leave);   // 남은 파티원에게 ABORT_VOTE_START 전송, 20초 타이머 시작, 시작하지 못하면 false
    bool HandleSurrenderRequest(PartyId partyId, PlayerId requesterId);   // 채팅 "/항복": 전투 중이면 투표를 시작하고 요청자의 중단 1표를 넣음, 전투 중이 아니면 false
    void SendAbortVoteStart(PartyId partyId);                  // 진행 중인 투표의 현재 내용(남은 시간·필요 찬성 수·인원)을 파티원에게 전송
    void HandleLeaveDuringBattle(PartyId partyId, PlayerId leaverId);   // 전투 중 이탈: 남은 파티원으로 새 투표 시작
    void ResolveAbortVote(PartyId partyId);                    // 집계가 확정되면 ABORT_VOTE_RESULT 전송, 가결이면 전투 정리와 대기실 복귀

public:
    explicit CommandDispatcher(GameServer& server);

    void Dispatch(const Command& cmd);

    void SendBattleState(const BattleState& message);

    void SendBattleProgress(const BattleProgress& message);

    void SendBattleResult(const BattleResult& message);

    // 워커 루프에서 매 틱 호출: 진행 중인 중단 투표의 남은 시간을 줄이고 만료를 확인
    void UpdateAbortVotes(uint32_t dtMs);
};