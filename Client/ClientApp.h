#pragma once
#include "NetworkClient.h"      // winsock2는 windows.h보다 먼저 포함
#include "../GameFramework.h"
#include "../PacketCodec.h"
#include "ChatUI.h"
#include "ClientState.h"
#include "GameRenderer.h"
#include "InputController.h"
#include "LobbyScreen.h"
#include "LocalPlayer.h"
#include "NicknameUI.h"
#include <string>

// 클라이언트 전체 흐름 담당: 통신, 표시 상태, 그리기, 창 UI를 소유하고 게임 루프에서 호출됨
class ClientApp : public GameMode {
public:
    ClientApp(const char* serverIp, unsigned short port);

    ClientApp(const ClientApp&) = delete;
    ClientApp& operator=(const ClientApp&) = delete;

    bool Initialize();             // 창·자원·통신 준비
    bool ProcessNetworkEvents();   // 받은 패킷과 연결 종료 알림 처리, 길이가 잘못된 패킷이면 false
    void Update(double frameTime) override;   // 수신 처리, 로딩 막대 갱신, 콘솔 입력
    void Render();                 // WM_PAINT에서 현재 화면에 맞춰 렌더러 호출
    void Shutdown();               // 통신 종료 후 자원 해제

    HWND Window() const { return hWnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);   // 창 메시지 수신
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);   // 입력과 그리기를 담당 객체로 전달
    bool CreateMainWindow(HINSTANCE hInst);              // 게임 창 생성과 표시
    void Invalidate() const;                             // 창을 다시 그리도록 요청
    bool Send(const PacketCodec::Packet& packet);
    bool SubmitNickname(const std::wstring& nickname);   // HELLO 전송 후 로딩 시작
    void HandlePacket(const PacketCodec::Packet& packet);
    void HandleInputLine(const char* line);              // 콘솔 명령 처리
    void ReadConsoleKeys();
    void UpdateLoading(double frameTime);                // 로딩 막대 진행
    void UpdateSound();                                  // 화면 단계에 맞는 소리로 전환

    std::string    serverIp_;
    unsigned short port_;

    NetworkClient net_;                                // 통신 담당
    ClientState   state_;                              // 표시용 상태 보관
    GameRenderer  renderer_;                           // 그리기 담당
    ScreenState   screen_ = ScreenState::Loading;      // 현재 화면 단계

    LocalPlayer  player_;
    bool         connectionClosed_ = false;            // 연결 종료 알림을 받았는지

    static constexpr double kLoadingStepSeconds = 0.1;   // 로딩 막대가 한 칸 진행하는 간격
    bool   loadingActive_ = false;                       // 로딩 막대가 진행 중인지
    double loadingElapsed_ = 0.0;                        // 마지막 진행 뒤 지난 시간

    LobbyScreen     lobby_;
    ChatUI          chat_;
    InputController input_;
    NicknameUI      nickname_;

    HWND hWnd_ = nullptr;
    char line_[64] = { 0 };   // 콘솔에서 입력 중인 한 줄
    int  lineLen_ = 0;
};
