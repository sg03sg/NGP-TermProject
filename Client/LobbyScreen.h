#pragma once
#include <windows.h>
#include <cstdint>
#include "../PacketCodec.h"
#include "ClientState.h"
#include "MapUI.h"
#include "PartyUI.h"

class LobbyScreen {
public:
    LobbyScreen(ClientState& state, MapUI::SendFn send, MapUI::RequestIdFn nextRequestId);

    LobbyScreen(const LobbyScreen&) = delete;
    LobbyScreen& operator=(const LobbyScreen&) = delete;

    void SetWindow(HWND hWnd) { hWnd_ = hWnd; }           // 상태가 바뀌면 이 창을 다시 그리게 함
    void OnWelcome(uint32_t playerId);                    // WELCOME 수신: 내 ID 저장, 로비 화면으로
    bool HandlePacket(const PacketCodec::Packet& packet); // PARTY_STATE, LEAVE_APPROVED, REQUEST_REJECT 처리. 처리했으면 true
    void OpenShop();                                      // 로비에서 상점 열기
    void CloseShop();                                     // 상점 닫기
    bool OnMapClicked(uint8_t mapId);                     // 고른 맵의 참가 요청 전송
    bool OnStartClicked();                                // 시작 요청 전송
    bool OnLeaveClicked();                                // 퇴장 요청 전송
    void OnBattleInit(const BattleInit& message);         // BATTLE_INIT 수신: 전투 상태로 전환
    void OnAbortVoteStart(const AbortVoteStart& message);     // ABORT_VOTE_START 수신: 투표창 열기
    void OnAbortVoteResult(const AbortVoteResult& message);   // ABORT_VOTE_RESULT 수신: 투표창을 닫고 가결이면 파티 대기창으로 복귀
    bool OnVoteClicked(bool stop);                        // 중단 또는 재개 선택 전송
    PartyUI& VoteWindow() { return partyUI_; }            // 투표창을 그리는 GameRenderer에 전달
    void Paint(HWND hWnd, HDC hdc);                       // 현재 화면을 백버퍼에 그려 hdc로 복사
    void PaintOverlay(HDC hdc);                           // 기존 게임 화면 위에 파티 대기창과 안내 문구만 얹어 그림
    bool IsPartyVisible() const;                          // 파티 대기창이 떠 있는지

    bool IsActive() const;                                // 로비·파티 대기창을 보여줄 단계인지
    const ClientState& State() const { return state_; }
    void OnReturnLobby();
private:
    std::vector<LobbyMapInfo> MapList() const;
    void Invalidate() const;
    bool HandlePacketImpl(const PacketCodec::Packet& packet);

    HWND        hWnd_ = nullptr;

    ClientState& state_;   // ClientApp이 소유한 상태
    MapUI       mapUI_;
    PartyUI     partyUI_;
};