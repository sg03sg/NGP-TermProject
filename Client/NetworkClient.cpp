#include "NetworkClient.h"

#include <chrono>
#include <cstring>

#pragma comment(lib, "ws2_32")

namespace {
	// select 한 번의 대기 시간.
	const int SELECT_TICK_MS = 10;

	// Disconnect() 후 남은 패킷을 보내는 데 쓰는 최대 시간
	const int CLOSE_WAIT_MS = 3000;

	const int RECV_CHUNK = 8192;

	using Clock = std::chrono::steady_clock;
}

NetworkClient::~NetworkClient() {
	Disconnect();
}

bool NetworkClient::Startup() {
	WSADATA wsa;
	return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}

void NetworkClient::Cleanup() {
	WSACleanup();
}

bool NetworkClient::Connect(const char* ip, unsigned short port) {
	lastError_ = 0;

	if (connected_ && !closing_) {
		lastError_ = WSAEISCONN;
		return false;
	}
	Disconnect();   // 이전 연결이 끊긴 채 남아 있으면 스레드와 소켓을 정리한다

	sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	if (ip == nullptr || inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
		lastError_ = WSAEINVAL;
		return false;
	}

	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET) {
		lastError_ = WSAGetLastError();
		return false;
	}

	BOOL noDelay = TRUE;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelay, sizeof(noDelay));

	if (connect(s, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
		lastError_ = WSAGetLastError();
		closesocket(s);
		return false;
	}

	// 연결된 뒤에는 논블로킹으로 바꾼다.
	u_long nonBlocking = 1;
	if (ioctlsocket(s, FIONBIO, &nonBlocking) == SOCKET_ERROR) {
		lastError_ = WSAGetLastError();
		closesocket(s);
		return false;
	}

	{
		std::lock_guard<std::mutex> lock(eventMutex_);
		eventQueue_.clear();
		eventQueuedBytes_ = 0;
	}
	recvBuffer_.Clear();
	sending_.clear();
	sendOffset_ = 0;

	socket_ = s;
	closing_ = false;
	connected_ = true;
	netThread_ = std::thread(&NetworkClient::NetworkThread, this);
	return true;
}

void NetworkClient::Disconnect() {
	closing_ = true;

	if (netThread_.joinable())
		netThread_.join();

	if (socket_ != INVALID_SOCKET) {
		closesocket(socket_);
		socket_ = INVALID_SOCKET;
	}

	{
		std::lock_guard<std::mutex> lock(sendMutex_);
		sendQueue_.clear();
		sendQueuedBytes_ = 0;
	}
	sending_.clear();
	sendOffset_ = 0;
	connected_ = false;
}

bool NetworkClient::QueuePacket(const PacketBuffer::Packet& packet) {
	if (packet.empty()) return false;

	std::lock_guard<std::mutex> lock(sendMutex_);
	if (!connected_ || closing_) return false;
	if (sendQueuedBytes_ + packet.size() > MAX_SEND_QUEUED_BYTES) return false;

	sendQueue_.emplace_back(packet.begin(), packet.end());
	sendQueuedBytes_ += packet.size();
	return true;
}

std::optional<NetworkEvent> NetworkClient::PollEvent() {
	std::lock_guard<std::mutex> lock(eventMutex_);
	if (eventQueue_.empty()) return std::nullopt;

	NetworkEvent event = std::move(eventQueue_.front());
	eventQueue_.pop_front();
	eventQueuedBytes_ -= event.packet.size();
	return event;
}

bool NetworkClient::HasPendingSend() {
	if (sendOffset_ < sending_.size()) return true;
	std::lock_guard<std::mutex> lock(sendMutex_);
	return !sendQueue_.empty();
}

size_t NetworkClient::ReceivedBytes() {
	std::lock_guard<std::mutex> lock(eventMutex_);
	return eventQueuedBytes_;
}

// 쓰기 가능할 때 호출된다. 보낼 수 있는 만큼 보내고 다음 차례에 이어서 보낸다.
bool NetworkClient::FlushSend() {
	for (;;) {
		if (sendOffset_ >= sending_.size()) {
			std::lock_guard<std::mutex> lock(sendMutex_);
			if (sendQueue_.empty()) {
				sending_.clear();
				sendOffset_ = 0;
				return true;
			}
			sending_ = std::move(sendQueue_.front());
			sendQueue_.pop_front();
			sendQueuedBytes_ -= sending_.size();
			sendOffset_ = 0;
		}

		int sent = send(socket_, sending_.data() + sendOffset_, (int)(sending_.size() - sendOffset_), 0);
		if (sent == SOCKET_ERROR) {
			int e = WSAGetLastError();
			if (e == WSAEWOULDBLOCK) return true;     // 송신 버퍼가 찼다.
			lastError_ = e;
			return false;
		}
		sendOffset_ += (size_t)sent;
	}
}

// 완성된 패킷이나 연결 종료 알림을 이벤트 큐에 넣는다.
void NetworkClient::PushEvent(NetworkEvent&& event) {
	std::lock_guard<std::mutex> lock(eventMutex_);
	eventQueuedBytes_ += event.packet.size();
	eventQueue_.push_back(std::move(event));
}

// 읽기 가능할 때 호출된다. 한 번 recv해서 받은 바이트를 조립하고 완성된 패킷을 이벤트 큐에 넣는다.
// 연결을 끝내야 하면 false를 돌려주고 이유를 reason에 담는다.
bool NetworkClient::ReceiveOnce(NetworkEvent::CloseReason& reason) {
	char buf[RECV_CHUNK];
	int received = recv(socket_, buf, RECV_CHUNK, 0);

	if (received > 0) {
		recvBuffer_.Append(reinterpret_cast<const uint8_t*>(buf), (size_t)received);

		for (;;) {
			NetworkEvent event;
			ExtractResult result = recvBuffer_.TryExtractPacket(event.packet);
			if (result == ExtractResult::Ready) {
				event.type = NetworkEvent::Type::Packet;
				PushEvent(std::move(event));
				continue;
			}
			if (result == ExtractResult::InvalidLength) {
				reason = NetworkEvent::CloseReason::InvalidLength;
				return false;
			}
			return true;
		}
	}
	if (received == 0) {            // 서버가 FIN을 보냈다 = 정상 종료
		reason = NetworkEvent::CloseReason::Peer;
		return false;
	}

	int e = WSAGetLastError();
	if (e == WSAEWOULDBLOCK) return true;
	lastError_ = e;
	reason = NetworkEvent::CloseReason::SocketError;
	return false;
}

void NetworkClient::NetworkThread() {
	bool closeDeadlineSet = false;
	Clock::time_point closeDeadline;
	NetworkEvent::CloseReason closeReason = NetworkEvent::CloseReason::SocketError;   // 루프를 빠져나온 이유

	for (;;) {
		bool pendingSend = HasPendingSend();

		// 종료 요청: 남은 패킷을 다 보냈으면 FIN을 보내고 끝낸다. 제한 시간이 지나도 끝낸다.
		if (closing_) {
			if (!closeDeadlineSet) {
				closeDeadline = Clock::now() + std::chrono::milliseconds(CLOSE_WAIT_MS);
				closeDeadlineSet = true;
			}
			if (!pendingSend) {
				shutdown(socket_, SD_SEND);
				break;
			}
			if (Clock::now() >= closeDeadline) break;
		}

		// 수신 큐가 가득 차 있으면 읽지 않는다. 메인 스레드가 꺼내 가면 다시 읽는다.
		bool watchRead = ReceivedBytes() < MAX_RECV_QUEUED_BYTES;
		bool watchWrite = pendingSend;

		if (!watchRead && !watchWrite) {
			Sleep(SELECT_TICK_MS);
			continue;
		}

		fd_set readSet, writeSet;
		FD_ZERO(&readSet);
		FD_ZERO(&writeSet);
		if (watchRead)  FD_SET(socket_, &readSet);
		if (watchWrite) FD_SET(socket_, &writeSet);

		timeval tv;
		tv.tv_sec = 0;
		tv.tv_usec = SELECT_TICK_MS * 1000;

		int n = select(0, watchRead ? &readSet : nullptr, watchWrite ? &writeSet : nullptr, nullptr, &tv);
		if (n == SOCKET_ERROR) {
			lastError_ = WSAGetLastError();
			break;
		}
		if (n == 0) continue;

		if (watchWrite && FD_ISSET(socket_, &writeSet)) {
			if (!FlushSend()) break;
		}

		if (watchRead && FD_ISSET(socket_, &readSet)) {
			if (!ReceiveOnce(closeReason)) break;
		}
	}

	// 직접 끊은 경우가 아니면 메인 스레드에 종료를 알린다. 앞서 받은 패킷은 큐 순서대로 먼저 전달된다.
	if (!closing_) {
		NetworkEvent event;
		event.type = NetworkEvent::Type::Closed;
		event.reason = closeReason;
		event.error = lastError_;
		PushEvent(std::move(event));
	}

	{
		std::lock_guard<std::mutex> lock(sendMutex_);
		connected_ = false;
		sendQueue_.clear();
		sendQueuedBytes_ = 0;
	}
}