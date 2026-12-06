#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "../PacketBuffer.h"

// 네트워크 스레드가 메인 스레드로 넘기는 사건
// 완성된 패킷 한 개, 또는 연결이 끝났다는 알림
struct NetworkEvent {
	enum class Type {
		Packet,   // 조립이 끝난 패킷 한 개
		Closed    // 연결 종료, 이 사건 뒤에는 패킷이 오지 않음
	};

	enum class CloseReason {
		Peer,            // 서버가 연결을 닫음
		SocketError,     // 송수신 오류, error에 오류 코드
		InvalidLength    // 패킷 길이가 잘못되어 클라이언트가 연결을 끊음
	};

	Type                 type = Type::Packet;
	std::vector<uint8_t> packet;                            // Packet일 때만 사용
	CloseReason          reason = CloseReason::Peer;        // Closed일 때만 사용
	int                  error = 0;                         // reason이 SocketError일 때의 오류 코드
};

class NetworkClient {
public:
	NetworkClient() = default;
	~NetworkClient();

	NetworkClient(const NetworkClient&) = delete;
	NetworkClient& operator=(const NetworkClient&) = delete;

	static bool Startup();
	static void Cleanup();

	// 서버에 연결하고 네트워크 스레드를 시작
	bool Connect(const char* ip, unsigned short port);

	// 송신 큐에 남은 패킷을 모두 보내고 연결을 닫은 뒤, 네트워크 스레드가 끝날 때까지 기다린다.
	void Disconnect();

	// 패킷을 복사해 송신 큐에 넣는다. 빈 패킷이거나 큐가 가득 차면 false
	bool QueuePacket(const PacketBuffer::Packet& packet);

	// 이벤트 큐에서 사건 하나를 꺼낸다. 없으면 빈 값. 안 기다림
	std::optional<NetworkEvent> PollEvent();

	bool IsConnected() const { return connected_ && !closing_; }

	// 마지막 오류 코드
	int LastError() const { return lastError_; }

private:
	void NetworkThread();
	bool HasPendingSend();
	bool FlushSend();
	bool ReceiveOnce(NetworkEvent::CloseReason& reason);
	void PushEvent(NetworkEvent&& event);
	size_t ReceivedBytes();

	static const size_t MAX_SEND_QUEUED_BYTES = 8 * 1024 * 1024;
	static const size_t MAX_RECV_QUEUED_BYTES = 8 * 1024 * 1024;

	SOCKET              socket_ = INVALID_SOCKET;
	std::thread         netThread_;

	std::atomic<bool>   connected_{ false };
	std::atomic<bool>   closing_{ false };
	std::atomic<int>    lastError_{ 0 };

	std::mutex                      sendMutex_;
	std::deque<std::vector<char>>   sendQueue_;
	size_t                          sendQueuedBytes_ = 0;

	// 보내는 중인 패킷과 이미 보낸 바이트 수
	std::vector<char>               sending_;
	size_t                          sendOffset_ = 0;

	// 받은 바이트를 패킷으로 조립하는 버퍼, 네트워크 스레드만 사용하므로 락이 필요 없다.
	PacketBuffer                    recvBuffer_;

	std::mutex                      eventMutex_;
	std::deque<NetworkEvent>        eventQueue_;
	size_t                          eventQueuedBytes_ = 0;   // 큐에 쌓인 패킷의 바이트 합
};