#include "GameServer.h"
#include "ClientSession.h"
#include <mstcpip.h>
#include <iostream>

#pragma comment(lib, "ws2_32.lib")

namespace {
    // 워커 스레드가 한 틱에 처리하는 최대 요청 수
    constexpr int kMaxCommandsPerTick = 256;

    // 클라이언트가 LOBBY_STATE(24)를 처리하게 되면 true로 전환.
    constexpr bool kEnableLobbyBroadcast = false;
}

GameServer::GameServer() : listenSocket_(INVALID_SOCKET), running_(false), dispatcher_(*this) {

}

GameServer::~GameServer() {
    Stop();
}

bool GameServer::Start(int port) {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "[GameServer] WSAStartup 실패" << std::endl;
        return false;
    }

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        std::cerr << "[GameServer] 소켓 생성 실패: " << WSAGetLastError() << std::endl;
        WSACleanup();
        return false;
    }

    BOOL reuse = TRUE;   // 재시작 시 bind 실패 방지
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse));

    SOCKADDR_IN serverAddr;
    ZeroMemory(&serverAddr, sizeof(serverAddr));
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddr.sin_port = htons(port);

    if (::bind(sock, (SOCKADDR*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
        std::cerr << "[GameServer] bind 실패: " << WSAGetLastError() << std::endl;
        closesocket(sock);
        WSACleanup();
        return false;
    }

    if (listen(sock, SOMAXCONN) == SOCKET_ERROR) {
        std::cerr << "[GameServer] listen 실패: " << WSAGetLastError() << std::endl;
        closesocket(sock);
        WSACleanup();
        return false;
    }

    listenSocket_ = sock;
    running_ = true;
    std::cout << "[GameServer] 로비 방송: " << (kEnableLobbyBroadcast ? "켜짐" : "꺼짐") << std::endl;
    acceptThread_ = std::thread(&GameServer::AcceptLoop, this);
    workerThread_ = std::thread(&GameServer::WorkerLoop, this);

    std::cout << "[GameServer] 소켓 초기화 및 스레드 기동 완료 (Port: " << port << ")" << std::endl;
    return true;
}

void GameServer::AcceptLoop() {
    int consecutiveErrors = 0;
    while (running_) {
        SOCKADDR_IN clientAddr;
        int addrLen = sizeof(clientAddr);

        SOCKET clientSock = accept(listenSocket_, (SOCKADDR*)&clientAddr, &addrLen);
        if (clientSock == INVALID_SOCKET) {
            if (!running_) break;
            std::cerr << "[GameServer] accept 에러: " << WSAGetLastError() << std::endl;
            // 에러가 반복돼도 CPU를 태우지 않도록 대기
            if (++consecutiveErrors >= 5) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            continue;
        }
        consecutiveErrors = 0;

        BOOL noDelay = TRUE;   // 작은 패킷 지연 방지 (Nagle off)
        setsockopt(clientSock, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelay, sizeof(noDelay));

        // 전원 차단이나 랜선 단절은 연결 종료 신호가 오지 않음. 기본 설정은 2시간 뒤에야 감지하므로,
        // 유휴 10초 뒤부터 1초 간격으로 확인해 끊긴 접속자가 파티 명단에 오래 남지 않게 함.
        tcp_keepalive keepAlive{};
        keepAlive.onoff = 1;
        keepAlive.keepalivetime = 10000;       // 밀리초
        keepAlive.keepaliveinterval = 1000;    // 밀리초
        DWORD returnedBytes = 0;
        if (WSAIoctl(clientSock, SIO_KEEPALIVE_VALS, &keepAlive, sizeof(keepAlive), nullptr, 0, &returnedBytes, nullptr, nullptr) == SOCKET_ERROR) {
            std::cerr << "[GameServer] keepalive 설정 실패: " << WSAGetLastError() << std::endl;   // 치명적이지 않으므로 계속 진행
        }

        std::cout << "[GameServer] 새 클라이언트 접속 수락. Socket: " << clientSock << std::endl;
        session_manager_.AddSession(clientSock, this);
    }
}

void GameServer::RemoveSession(int sessionId) {
    session_manager_.RemoveSession(sessionId);
}

void GameServer::BroadcastPacket(const char* data, int length) {
    session_manager_.Broadcast(data, length);
}

bool GameServer::PushRequest(Command command) {
    return requestQueue_.Push(std::move(command));
}

void GameServer::WorkerLoop()
{
    using Clock = std::chrono::steady_clock;

    constexpr auto stateSendInterval = std::chrono::milliseconds(100);

    auto previous = Clock::now();
    auto nextStateSend = previous + stateSendInterval;

    while (running_) {
        // 1. 클라이언트 요청 처리
        Command cmd;

        for (int i = 0;
            i < kMaxCommandsPerTick && requestQueue_.TryPop(cmd);
            ++i) {
            dispatcher_.Dispatch(cmd);
        }

        // 2. 실제 경과 시간 계산
        const auto now = Clock::now();

        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - previous);

        const uint32_t dtMs =
            static_cast<uint32_t>(elapsed.count());

        previous += elapsed;

        // 3. 전투별 이동 계산
        for (auto& entry : battleManager_.Battles()) {
            entry.second->Update(dtMs);
        }

        // 4. 약 100ms마다 최신 전투 상태 전송
        const auto sendNow = Clock::now();

        if (sendNow >= nextStateSend) {
            for (const auto& entry : battleManager_.Battles())
            {
                const Party* party = partyManager_.GetParty(entry.first); // 진행중인 파티의 전투만 전송 대상
                if (!party || party->Status() != PartyStatus::Running)
                {
                    continue;
                }

                const BattleState state = entry.second->BuildBattleState();
                const BattleProgress progress = entry.second->BuildBattleProgress();

                dispatcher_.SendBattleState(state);
                dispatcher_.SendBattleProgress(progress);
                if (entry.second->IsFinished())
                {
                    const BattleResult result = entry.second->BuildBattleResult();
                    dispatcher_.SendBattleResult(result);
                }
            }

            // 밀린 횟수만큼 과거 상태를 연속 전송하지 않고,
            // 최신 상태 한 번을 보낸 뒤 다음 전송을 예약한다.
            nextStateSend = sendNow + stateSendInterval;
        }

        // 파티가 사라진 전투 정리
        battleManager_.RemoveBattlesWithoutParty(
            [this](PartyId id) { return partyManager_.GetParty(id) != nullptr; });

        // 중단 투표 남은 시간 갱신
        dispatcher_.UpdateAbortVotes(dtMs);

        // 5. 끊긴 세션 정리
        session_manager_.ReapClosed();

        // 6. 기존 로비 방송
        const uint64_t nowMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());

        if (kEnableLobbyBroadcast &&
            lobbyBroadcaster_.ShouldSend(nowMs)) {
            lobbyBroadcaster_.Tick(
                nowMs,
                partyManager_.BuildLobbyMaps(),
                session_manager_.GetSessionIds(),
                session_manager_);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void GameServer::Stop() {
    // exchange로 중복 호출을 확실히 방지
    if (!running_.exchange(false)) return;

    // 리슨 소켓을 닫아 accept를 깨움
    SOCKET s = listenSocket_.exchange(INVALID_SOCKET);
    if (s != INVALID_SOCKET) closesocket(s);

    // accept 스레드를 먼저 join -> 이후 새 세션이 등록될 수 없음
    if (acceptThread_.joinable()) acceptThread_.join();
    if (workerThread_.joinable()) workerThread_.join();

    battleManager_.Clear();

    // 안전하게 모든 세션 정리
    session_manager_.Clear();
    requestQueue_.Close();   // 세션이 모두 끝난 뒤 큐 닫기

    WSACleanup();
    std::cout << "[GameServer] 서버가 성공적으로 종료되었습니다." << std::endl;
}

BattleInstance* GameServer::FindBattle(PartyId partyId)
{
    return battleManager_.FindBattle(partyId);
}