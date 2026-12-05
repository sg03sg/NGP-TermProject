#define _CRT_SECURE_NO_WARNINGS
#include "common.h"
#include "ClientApp.h"
#include "EncodingUtil.h"
#include "LobbyUiCommon.h"
#include "../GameTypes.h"

#include <sstream>
#include <conio.h>
#include <imm.h>

#pragma comment(lib, "imm32.lib")

namespace {
	const TCHAR* WINDOW_CLASS = TEXT("ClientGameWindow");
	const TCHAR* WINDOW_TITLE = TEXT("Clash Of Clans");

	const int WINDOW_WIDTH = 1280;
	const int WINDOW_HEIGHT = 940;

	// IME가 만든 문자열 중 flag에 해당하는 부분을 읽음, lParam에 해당 flag가 없으면 빈 문자열
	std::wstring ReadImeString(HIMC context, DWORD flag, LPARAM lParam)
	{
		if (!(lParam & flag)) return std::wstring();

		const LONG bytes = ImmGetCompositionStringW(context, flag, NULL, 0);
		if (bytes <= 0) return std::wstring();

		std::wstring text(bytes / sizeof(wchar_t), L'\0');
		ImmGetCompositionStringW(context, flag, &text[0], bytes);
		return text;
	}

	bool SendPacket(NetworkClient& client, const PacketCodec::Packet& packet)
	{
		if (packet.empty()) return false;
		return client.QueuePacket(reinterpret_cast<const char*>(packet.data()), (int)packet.size());
	}

	bool SendMarker(NetworkClient& client, LocalPlayer& player, uint32_t x, uint32_t y)
	{
		MarkerRequest marker;
		marker.x = x;
		marker.y = y;

		uint32_t requestId = player.IssueRequestId();
		if (!SendPacket(client, PacketCodec::Encode(marker, requestId))) return false;

		printf("[송신] MARKER_REQUEST (%u, %u) 요청번호 %u\n", x, y, requestId);
		return true;
	}

	// 패킷 헤더의 messageType
	uint16_t MessageTypeOf(const PacketCodec::Packet& packet)
	{
		if (packet.size() < PACKET_HEADER_SIZE) return 0;
		return (uint16_t)((packet[4] << 8) | packet[5]);
	}
}

// 로비 화면과 입력 처리는 서버로 보내는 방법과 요청 번호 발급기를 받아 동작
ClientApp::ClientApp(const char* serverIp, unsigned short port)
	: serverIp_(serverIp), port_(port),
	  lobby_(state_,
		  [this](const PacketCodec::Packet& packet) { return Send(packet); },
		  [this]() { return player_.IssueRequestId(); }),
	  chat_(state_,
		  [this](const PacketCodec::Packet& packet) { return Send(packet); },
		  [this]() { return player_.IssueRequestId(); }),
	  input_(lobby_, chat_,
		  [this](const PacketCodec::Packet& packet) { return Send(packet); },
		  [this]() { return player_.IssueRequestId(); }),
	  nickname_([this](const std::wstring& nickname) { return SubmitNickname(nickname); })
{
}

bool ClientApp::Initialize()
{
	if (!NetworkClient::Startup()) return false;

	if (!net_.Connect(serverIp_.c_str(), port_)) {
		WSASetLastError(net_.LastError());
		err_quit("connect()");
	}
	printf("[TCP 클라이언트] 서버 접속: IP=%s, 포트=%d\n", serverIp_.c_str(), port_);

	// 닉네임은 로딩 화면에서 입력받은 뒤 채움
	const HINSTANCE hInst = GetModuleHandle(NULL);
	renderer_.Initialize(hInst);
	renderer_.SetVoteWindow(&lobby_.VoteWindow());

	if (!CreateMainWindow(hInst)) {
		printf("[오류] 게임 창을 만들지 못했습니다.\n");
		net_.Disconnect();
		NetworkClient::Cleanup();
		renderer_.Shutdown();
		return false;
	}

	lobby_.SetWindow(hWnd_);
	chat_.SetWindow(hWnd_);
	input_.SetWindow(hWnd_);
	nickname_.SetWindow(hWnd_);

	// 이 시점부터 WndProc이 창 메시지를 ClientApp으로 전달
	SetWindowLongPtr(hWnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
	Invalidate();
	return true;
}

bool ClientApp::CreateMainWindow(HINSTANCE hInst)
{
	WNDCLASSEX wc = { 0 };
	wc.cbSize = sizeof(WNDCLASSEX);
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInst;
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
	wc.lpszClassName = WINDOW_CLASS;

	if (!RegisterClassEx(&wc)) {
		return false;
	}

	hWnd_ = CreateWindow(
		WINDOW_CLASS,
		WINDOW_TITLE,
		WS_OVERLAPPEDWINDOW,
		0, 0,
		WINDOW_WIDTH, WINDOW_HEIGHT,
		NULL, NULL,
		hInst,
		NULL);

	if (hWnd_ == NULL) {
		return false;
	}

	ShowWindow(hWnd_, SW_SHOW);
	UpdateWindow(hWnd_);

	// 로딩은 닉네임을 입력한 뒤 SubmitNickname에서 시작
	return true;
}

LRESULT CALLBACK ClientApp::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_DESTROY) {
		GameFramework::KillTimer(IDT_LOADING_TIMER);
		PostQuitMessage(0);
		return 0;
	}

	// 대상 등록 전과 해제 뒤에는 기본 처리로 검은 배경만 표시
	ClientApp* app = reinterpret_cast<ClientApp*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
	if (app == nullptr) return DefWindowProc(hWnd, message, wParam, lParam);

	return app->HandleMessage(message, wParam, lParam);
}

LRESULT ClientApp::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message) {
	case WM_LBUTTONDOWN:
		// 클릭 위치 판별과 화면별 분배는 InputController가 담당
		input_.OnLButtonDown(LOWORD(lParam), HIWORD(lParam));
		return 0;

	case WM_KEYDOWN:
		// 방향키처럼 글자가 아닌 키는 InputController가 채팅창으로 전달
		input_.OnKeyDown(wParam);
		break;

	case WM_IME_STARTCOMPOSITION:
		// IME의 기본 조합창은 띄우지 않고 조합 중인 글자를 채팅 입력칸에 직접 표시
		return 0;

	case WM_IME_COMPOSITION: {
		// 한글은 마지막 글자가 확정되기 전까지 WM_CHAR로 오지 않으므로 확정된 글자와 조합 중인 글자를 직접 읽음
		std::wstring result;
		std::wstring composing;
		HIMC context = ImmGetContext(hWnd_);
		if (context != NULL) {
			result = ReadImeString(context, GCS_RESULTSTR, lParam);
			composing = ReadImeString(context, GCS_COMPSTR, lParam);
			ImmReleaseContext(hWnd_, context);
		}
		// 닉네임 입력 중에는 닉네임 입력창이 받고, 그 뒤에는 채팅창으로 전달
		if (nickname_.IsActive()) nickname_.OnComposition(result, composing);
		else input_.OnImeComposition(result, composing);
		return 0;
	}

	case WM_IME_ENDCOMPOSITION:
		if (nickname_.IsActive()) nickname_.OnComposition(std::wstring(), std::wstring());
		else input_.OnImeComposition(std::wstring(), std::wstring());
		return 0;

	case WM_CHAR:
		// 키보드 글자 입력은 닉네임 입력 중에는 입력창이 받고, 그 뒤에는 InputController를 거쳐 채팅창으로 전달
		if (nickname_.IsActive()) nickname_.OnChar(static_cast<wchar_t>(wParam));
		else input_.OnChar(static_cast<wchar_t>(wParam));
		return 0;

	case WM_PAINT:
		Render();
		break;

	default:
		return DefWindowProc(hWnd_, message, wParam, lParam);
	}
	return 0;
}

void ClientApp::Invalidate() const
{
	if (hWnd_) InvalidateRect(hWnd_, NULL, FALSE);
}

bool ClientApp::Send(const PacketCodec::Packet& packet)
{
	return SendPacket(net_, packet);
}

bool ClientApp::SubmitNickname(const std::wstring& nickname)
{
	Hello hello;
	hello.name = WideToUtf8(nickname);
	hello.nmaeLength = static_cast<uint16_t>(hello.name.size());

	const uint32_t helloId = player_.IssueRequestId();
	if (!Send(PacketCodec::Encode(hello, helloId))) {
		printf("[오류] HELLO 전송 실패\n");
		return false;
	}

	// 콘솔 출력용 닉네임은 시스템 코드 페이지로 변환
	char consoleName[128] = {};
	WideCharToMultiByte(CP_ACP, 0, nickname.c_str(), -1, consoleName, sizeof(consoleName), nullptr, nullptr);
	player_.nickname = consoleName;
	printf("[송신] HELLO 닉네임=%s (UTF-8 %zu바이트) 요청번호 %u\n", player_.nickname.c_str(), hello.name.size(), helloId);
	printf("WELCOME을 기다리는 중... (창을 닫거나 콘솔에서 q 입력 시 종료)\n");

	GameFramework::StartTimer(IDT_LOADING_TIMER, 100, false);
	return true;
}

// 수신 큐의 바이트를 PacketBuffer에 넣고 완성된 패킷 처리
bool ClientApp::ProcessNetworkEvents()
{
	std::vector<char> data;
	while (net_.PollReceived(data))
		packetBuffer_.Append(reinterpret_cast<const uint8_t*>(data.data()), data.size());

	PacketCodec::Packet packet;
	for (;;) {
		ExtractResult result = packetBuffer_.TryExtractPacket(packet);
		if (result == ExtractResult::Ready) {
			HandlePacket(packet);
			continue;
		}
		screen_ = state_.Screen();
		return result != ExtractResult::InvalidLength;
	}
}

// 게임 루프에서 네트워크 수신, 콘솔 좌표 입력 처리
void ClientApp::Update(double)
{
	if (!ProcessNetworkEvents()) {
		printf("[오류] 잘못된 길이의 패킷을 받아 연결을 끊습니다.\n");
		GameFramework::Quit();
		return;
	}

	if (!net_.IsConnected()) {
		GameFramework::Quit();
		return;
	}

	// 기존 콘솔 명령도 계속 사용 가능
	ReadConsoleKeys();
}

void ClientApp::OnTimer(int timerId)
{
	if (timerId == IDT_LOADING_TIMER && state_.AdvanceLoading())
		GameFramework::KillTimer(IDT_LOADING_TIMER);
}

void ClientApp::Render()
{
	// 창 입력으로도 단계가 바뀌므로 그리기 직전에 다시 맞춤
	screen_ = state_.Screen();

	PAINTSTRUCT ps;
	HDC hDC = BeginPaint(hWnd_, &ps);

	// 화면 전체를 백버퍼에 그린 뒤 한 번에 복사
	HDC memDC = CreateCompatibleDC(hDC);
	HBITMAP backBuffer = CreateCompatibleBitmap(hDC, kScreenWidth, kScreenHeight);
	HBITMAP oldBitmap = (HBITMAP)SelectObject(memDC, backBuffer);

	switch (screen_) {
	case ScreenState::Loading:
		renderer_.DrawLoading(memDC, state_.LoadingProgress());
		if (nickname_.IsActive()) nickname_.Draw(memDC);
		break;

	case ScreenState::Shop:
		renderer_.DrawShop(memDC, state_.Shop());
		break;

	case ScreenState::Battle:
		renderer_.DrawBattle(memDC, state_.Snapshot(), state_.Mana(), state_.Shop());
		renderer_.DrawProgress(memDC, state_.Progress());
		input_.PaintOverlay(memDC);                    // 병종 선택과 잠금 표시
		chat_.Draw(memDC, state_.ChatLog());           // 채팅 아이콘과 열린 채팅창
		renderer_.DrawVote(memDC, state_.Vote());
		break;

	case ScreenState::Result:
		renderer_.DrawResult(hWnd_, memDC, state_.Result());
		break;

	default:   // 접속 대기, 로비, 파티 대기창은 메뉴 화면 위에 표시
		renderer_.DrawMenu(memDC, state_.Shop().stars);
		lobby_.PaintOverlay(memDC);
		// 파티 대기창이 떠 있을 때만 채팅 아이콘과 채팅창 표시
		if (lobby_.IsPartyVisible()) chat_.Draw(memDC, state_.ChatLog());
		break;
	}

	BitBlt(hDC, 0, 0, kScreenWidth, kScreenHeight, memDC, 0, 0, SRCCOPY);

	SelectObject(memDC, oldBitmap);
	DeleteObject(backBuffer);
	DeleteDC(memDC);
	EndPaint(hWnd_, &ps);
}

void ClientApp::Shutdown()
{
	// 창을 닫는 동안의 메시지는 ClientApp으로 전달하지 않음
	if (IsWindow(hWnd_)) {
		SetWindowLongPtr(hWnd_, GWLP_USERDATA, 0);
		DestroyWindow(hWnd_);
	}

	if (!net_.IsConnected()) {
		ProcessNetworkEvents();     // 끊기기 직전에 도착한 패킷 처리

		if (net_.LastError() == 0)
			printf("서버가 연결을 종료했습니다.\n");
		else
			err_display(net_.LastError());
	}

	net_.Disconnect();
	NetworkClient::Cleanup();
	renderer_.Shutdown();
}

void ClientApp::HandlePacket(const PacketCodec::Packet& packet)
{
	// PARTY_STATE, LEAVE_APPROVED, REQUEST_REJECT는 LobbyScreen이 상태에 반영하고 화면을 갱신
	if (lobby_.HandlePacket(packet)) return;

	uint16_t type = MessageTypeOf(packet);

	switch (static_cast<MessageType>(type)) {
	case MessageType::WELCOME: {
		Welcome welcome;
		if (!PacketCodec::Decode(packet, welcome)) {
			printf("[오류] WELCOME 해석 실패\n");
			return;
		}
		if (player_.phase == LocalPlayer::Phase::Joined) {
			printf("[무시] 이미 WELCOME을 받았습니다.\n");
			return;
		}

		player_.playerId = welcome.playerId;
		player_.phase = LocalPlayer::Phase::Joined;
		lobby_.OnWelcome(welcome.playerId);
		printf("[수신] WELCOME: 내 플레이어 ID = %u\n", player_.playerId);
		printf("좌표를 \"x y\" 형식으로 입력하면 서버로 전송합니다. 예: 3 4\n");
		break;
	}

	case MessageType::MARKER_PLACED: {
		MarkerPlaced placed;
		if (!PacketCodec::Decode(packet, placed)) {
			printf("[오류] MARKER_PLACED 해석 실패\n");
			return;
		}
		printf("[수신] MARKER_PLACED: 플레이어 %u%s -> (%u, %u)\n",
			placed.senderId, player_.IsMe(placed.senderId) ? "(나)" : "", placed.x, placed.y);
		break;
	}
	case MessageType::BATTLE_INIT: {
		BattleInit message;

		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] BATTLE_INIT 해석 실패\n");
			return;
		}

		// 현재 참가한 파티의 전투인지 확인
		if (!state_.InParty() ||
			message.partyId != state_.Party().partyId) {
			printf("[오류] 현재 파티와 다른 BATTLE_INIT\n");
			return;
		}

		if (message.mapId < 1 || message.mapId > kStageCount) {
			printf("[오류] 없는 스테이지의 BATTLE_INIT mapId=%u\n", static_cast<unsigned>(message.mapId));
			return;
		}

		// 클라이언트 상태를 해당 스테이지의 전투로 전환
		lobby_.OnBattleInit(message);

		printf("[수신] BATTLE_INIT partyId=%u mapId=%u time=%u\n",
			message.partyId,
			static_cast<unsigned>(message.mapId),
			static_cast<unsigned>(message.remainingSeconds));

		for (const auto& playerInfo : message.players) {
			printf("  playerId=%u mana=%u/%u\n",
				playerInfo.playerId,
				static_cast<unsigned>(playerInfo.mana),
				static_cast<unsigned>(playerInfo.maxMana));
		}

		for (const auto& structure : message.structures) {
			printf("  structureId=%u position=(%u, %u) hp=%u/%u\n",
				structure.structureId,
				structure.x, structure.y,
				structure.hp, structure.maxHp);
		}
		break;
	}

	case MessageType::UNIT_CREATED: {
		UnitCreated message;

		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] UNIT_CREATED 해석 실패\n");
			return;
		}

		printf(
			"[수신] UNIT_CREATED unitId=%u ownerId=%u "
			"type=%u position=(%u, %u) hp=%u/%u\n",
			message.unitId,
			message.ownerId,
			static_cast<unsigned>(message.unitType),
			message.x,
			message.y,
			message.hp,
			message.maxHp);

		// 같은 파티 전체에 오는 생성 이벤트를 전투 화면의 병력으로 반영
		if (state_.ApplyUnitCreated(message)) {
			printf("[화면 병력 등록] ID=%u 좌표=(%u, %u)\n", message.unitId, message.x, message.y);
			Invalidate();
		}
		break;
	}

	case MessageType::MANA_STATE: {
		ManaState message;

		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] MANA_STATE 해석 실패\n");
			return;
		}

		printf("[수신] MANA_STATE mana=%u/%u\n",
			static_cast<unsigned>(message.mana),
			static_cast<unsigned>(message.maxMana));

		state_.ApplyManaState(message);
		Invalidate();
		break;
	}

	case MessageType::BATTLE_STATE: {
		BattleState message;

		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] BATTLE_STATE 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Battle || message.partyId != state_.Battle().partyId)
		{
			return;
		}

		printf(
			"[수신] BATTLE_STATE partyId=%u tick=%u units=%zu\n",
			message.partyId,
			message.serverTick,
			message.units.size());

		for (const UnitStateInfo& unit : message.units) {
			printf(
				"  unitId=%u position=(%u, %u) hp=%u/%u\n",
				unit.unitId,
				unit.x,
				unit.y,
				unit.hp,
				unit.maxHp);
		}
		state_.ApplyBattleState(message);
		Invalidate();
		break;
	}

	case MessageType::BATTLE_PROGRESS: {
		BattleProgress progress{};
		if (!PacketCodec::Decode(packet, progress)) {
			printf("[오류] BATTLE_PROGRESS 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Battle ||
			progress.partyId != state_.Battle().partyId) {
			return;
		}

		state_.ApplyBattleProgress(progress);
		Invalidate();
		break;
	}

	case MessageType::BATTLE_RESULT: {
		BattleResult result{};
		if (!PacketCodec::Decode(packet, result)) {
			printf("[오류] BATTLE_RESULT 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Battle ||
			result.partyId != state_.Battle().partyId) {
			return;
		}

		printf("[수신] BATTLE_RESULT partyId=%u reason=%u stars=%u\n",
			result.partyId,
			static_cast<unsigned>(result.reason),
			static_cast<unsigned>(result.stars));

		state_.ApplyBattleResult(result);
		Invalidate();
		break;
	}

	case MessageType::ABORT_VOTE_START: {
		AbortVoteStart message{};
		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] ABORT_VOTE_START 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Battle ||
			message.partyId != state_.Battle().partyId) {
			return;
		}

		printf("[수신] ABORT_VOTE_START partyId=%u leaverId=%u seconds=%u requested=%u voters=%u\n",
			message.partyId,
			message.leaverId,
			static_cast<unsigned>(message.voteSeconds),
			static_cast<unsigned>(message.requestedVotes),
			static_cast<unsigned>(message.totalVoters));

		lobby_.OnAbortVoteStart(message);
		break;
	}

	case MessageType::ABORT_VOTE_RESULT: {
		AbortVoteResult message{};
		if (!PacketCodec::Decode(packet, message)) {
			printf("[오류] ABORT_VOTE_RESULT 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Battle ||
			message.partyId != state_.Battle().partyId) {
			return;
		}

		printf("[수신] ABORT_VOTE_RESULT partyId=%u aborted=%u stopVotes=%u voters=%u\n",
			message.partyId,
			static_cast<unsigned>(message.aborted),
			static_cast<unsigned>(message.stopVotes),
			static_cast<unsigned>(message.totalVoters));

		// 가결이면 전투를 끝내고 파티 대기창으로 복귀, 부결이면 전투 계속
		lobby_.OnAbortVoteResult(message);
		break;
	}

	case MessageType::SHOP_STATE: {
		ShopState shop{};
		if (!PacketCodec::Decode(packet, shop)) {
			printf("[오류] SHOP_STATE 해석 실패\n");
			return;
		}

		state_.ApplyShopState(shop);
		Invalidate();
		break;
	}

	case MessageType::RETURN_LOBBY: {
		ReturnLobby reply{};
		if (!PacketCodec::Decode(packet, reply)) {
			printf("[오류] RETURN_LOBBY 해석 실패\n");
			return;
		}

		if (state_.Screen() != ScreenState::Result ||
			reply.partyId != state_.Battle().partyId) {
			return;
		}

		lobby_.OnReturnLobby();
		Invalidate();
		break;
	}

	default:
		printf("[수신] 처리하지 않는 메시지 종류 %u (%zu바이트)\n", type, packet.size());
		break;
	}
}

void ClientApp::HandleInputLine(const char* line)
{
	if (player_.phase != LocalPlayer::Phase::Joined) {
		printf("아직 WELCOME을 받지 못했습니다.\n");
		return;
	}

	std::istringstream input(line);
	std::string command;
	input >> command;

	if (command == "join") {
		int mapId;
		std::string extra;

		if (!(input >> mapId) || (input >> extra) ||
			mapId < 1 || mapId > kStageCount) {
			printf("사용법: join 1 ~ join %u\n",
				static_cast<unsigned>(kStageCount));
			return;
		}

		if (state_.InParty()) {
			printf("이미 파티에 참가 중입니다.\n");
			return;
		}

		JoinMap message;
		message.mapId = static_cast<uint8_t>(mapId);

		const uint32_t requestId = player_.IssueRequestId();

		if (Send(PacketCodec::Encode(message, requestId))) {
			printf("[송신] JOIN_MAP mapId=%d requestId=%u\n",
				mapId, requestId);
		}
		else {
			printf("[오류] JOIN_MAP 전송 실패\n");
		}
		return;
	}

	if (command == "start") {
		std::string extra;
		if (input >> extra) {
			printf("사용법: start\n");
			return;
		}

		if (state_.Screen() != ScreenState::PartyWaiting ||
			!state_.IsPartyLeader()) {
			printf("대기 중인 파티의 방장만 시작할 수 있습니다.\n");
			return;
		}

		StartGame message;
		message.partyId = state_.Party().partyId;

		const uint32_t requestId = player_.IssueRequestId();

		if (Send(PacketCodec::Encode(message, requestId))) {
			printf("[송신] START_GAME partyId=%u requestId=%u\n",
				message.partyId, requestId);
		}
		else {
			printf("[오류] START_GAME 전송 실패\n");
		}
		return;
	}

	if (command == "spawn") {
		if (state_.Screen() != ScreenState::Battle) {
			printf("전투를 시작한 뒤 소환할 수 있습니다.\n");
			return;
		}

		int unitType;
		long long x, y;
		std::string extra;

		if (!(input >> unitType >> x >> y) ||
			(input >> extra) ||
			unitType < 0 || unitType > 2 ||
			x < 0 || y < 0 ||
			x > INT32_MAX || y > INT32_MAX) {
			printf("사용법: spawn 병종 x y\n");
			printf("병종: 0=바바리안, 1=아처, 2=자이언트\n");
			return;
		}

		SpawnRequest message;
		message.unitType = static_cast<uint8_t>(unitType);
		message.x = static_cast<uint32_t>(x);
		message.y = static_cast<uint32_t>(y);

		const uint32_t requestId = player_.IssueRequestId();

		if (Send(PacketCodec::Encode(message, requestId))) {
			printf(
				"[송신] SPAWN_REQUEST type=%d position=(%u, %u) "
				"requestId=%u\n",
				unitType, message.x, message.y, requestId);
		}
		else {
			printf("[오류] SPAWN_REQUEST 전송 실패\n");
		}

		return;
	}

	// 기존 좌표 마커 테스트
	std::istringstream coordinates(line);
	long long x, y;
	std::string extra;

	if (!(coordinates >> x >> y) || (coordinates >> extra) ||
		x < 0 || y < 0 || x > UINT32_MAX || y > UINT32_MAX) {
		printf("명령: join 1 / start / x y / q\n");
		return;
	}

	if (!SendMarker(net_, player_,
		static_cast<uint32_t>(x), static_cast<uint32_t>(y))) {
		printf("[오류] 좌표 전송 실패\n");
	}
}

// 콘솔 창에서 한 줄씩 입력받아 "x y"는 좌표 전송, "q"는 종료
void ClientApp::ReadConsoleKeys()
{
	while (_kbhit()) {
		int c = _getch();
		if (c == 0 || c == 0xE0) {
			_getch();
			continue;
		}
		if (c == '\r') {
			printf("\n");
			line_[lineLen_] = '\0';
			if (strcmp(line_, "q") == 0) {
				GameFramework::Quit();
				return;
			}
			if (lineLen_ > 0) HandleInputLine(line_);
			lineLen_ = 0;
		}
		else if (c == '\b') {
			if (lineLen_ > 0) {
				lineLen_--;
				printf("\b \b");
			}
		}
		else if (lineLen_ < (int)sizeof(line_) - 1) {
			line_[lineLen_++] = (char)c;
			putchar(c);
		}
	}
}
