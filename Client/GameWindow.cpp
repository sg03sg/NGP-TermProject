#include "GameWindow.h"
#include "../GameFramework.h"
#include "../Renderer.h"
#include "../RendererGlobals.h"
#include "LobbyScreen.h"
#include "InputController.h"
#include "ChatUI.h"
#include "NicknameUI.h"
#include "LobbyUiCommon.h"
#include <imm.h>

#pragma comment(lib, "imm32.lib")
#include <algorithm>
#include <climits>
#include <cstdio>
#include <vector>

namespace {
	const TCHAR* WINDOW_CLASS = TEXT("ClientGameWindow");
	const TCHAR* WINDOW_TITLE = TEXT("Clash Of Clans");

	const int WINDOW_WIDTH = 1280;
	const int WINDOW_HEIGHT = 940;

	HWND mainWindow = NULL;
	LobbyScreen* lobby = nullptr;
	ChatUI* chat = nullptr;
	InputController* input = nullptr;
	NicknameUI* nickname = nullptr;

	// 로딩 화면에서 닉네임을 입력받는 중인지
	bool IsNicknameActive()
	{
		return nickname != nullptr && nickname->IsActive();
	}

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

	LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		switch (message) {
		case WM_CREATE:
			Renderer_Init(((LPCREATESTRUCT)lParam)->hInstance);
			break;

		case WM_LBUTTONDOWN:
			// 클릭 위치 판별과 화면별 분배는 InputController가 담당
			if (input != nullptr) input->OnLButtonDown(LOWORD(lParam), HIWORD(lParam));
			return 0;

		case WM_KEYDOWN:
			// 방향키처럼 글자가 아닌 키는 InputController가 채팅창으로 전달
			if (input != nullptr) input->OnKeyDown(wParam);
			break;

		case WM_IME_STARTCOMPOSITION:
			// IME의 기본 조합창은 띄우지 않고 조합 중인 글자를 채팅 입력칸에 직접 표시
			return 0;

		case WM_IME_COMPOSITION: {
			// 한글은 마지막 글자가 확정되기 전까지 WM_CHAR로 오지 않으므로 확정된 글자와 조합 중인 글자를 직접 읽음
			std::wstring result;
			std::wstring composing;
			HIMC context = ImmGetContext(hWnd);
			if (context != NULL) {
				result = ReadImeString(context, GCS_RESULTSTR, lParam);
				composing = ReadImeString(context, GCS_COMPSTR, lParam);
				ImmReleaseContext(hWnd, context);
			}
			// 닉네임 입력 중에는 닉네임 입력창이 받고, 그 뒤에는 채팅창으로 전달
			if (IsNicknameActive()) nickname->OnComposition(result, composing);
			else if (input != nullptr) input->OnImeComposition(result, composing);
			return 0;
		}

		case WM_IME_ENDCOMPOSITION:
			if (IsNicknameActive()) nickname->OnComposition(std::wstring(), std::wstring());
			else if (input != nullptr) input->OnImeComposition(std::wstring(), std::wstring());
			return 0;

		case WM_CHAR:
			// 키보드 글자 입력은 닉네임 입력 중에는 입력창이 받고, 그 뒤에는 InputController를 거쳐 채팅창으로 전달
			if (IsNicknameActive()) nickname->OnChar(static_cast<wchar_t>(wParam));
			else if (input != nullptr) input->OnChar(static_cast<wchar_t>(wParam));
			return 0;

		case WM_PAINT: {
			PAINTSTRUCT ps;
			HDC hDC = BeginPaint(hWnd, &ps);

			const bool menuOverlay = lobby != nullptr && !isLoading && gameState == STATE_MENU;
			const bool battleOverlay = input != nullptr && !isLoading && gameState >= STATE_STAGE1 && gameState <= STATE_STAGE3;
			const bool nicknameOverlay = isLoading && IsNicknameActive();

			if (menuOverlay || battleOverlay || nicknameOverlay) {
				// 기존 화면을 백버퍼에 그린 뒤 로딩 화면의 닉네임 입력창, 메뉴의 파티 대기창, 전투의 병종 선택 표시를 얹어 한 번에 복사
				HDC memDC = CreateCompatibleDC(hDC);
				HBITMAP backBuffer = CreateCompatibleBitmap(hDC, kScreenWidth, kScreenHeight);
				HBITMAP oldBitmap = (HBITMAP)SelectObject(memDC, backBuffer);

				Renderer_Paint(hWnd, memDC);
				if (nicknameOverlay) nickname->Draw(memDC);
				if (menuOverlay) {
					lobby->PaintOverlay(memDC);
					// 파티 대기창이 떠 있을 때만 채팅 아이콘과 채팅창 표시
					if (chat != nullptr && lobby->IsPartyVisible()) chat->Draw(memDC, lobby->State().ChatLog());
				}
				if (battleOverlay) {
					input->PaintOverlay(memDC);
					// 전투 화면에서는 병종 UI 오른쪽의 채팅 아이콘과 왼쪽에 열린 채팅창 표시
					if (chat != nullptr && lobby != nullptr) chat->Draw(memDC, lobby->State().ChatLog());
					// 진행 중인 중단 투표창은 전투 화면 오른쪽에 표시
					if (lobby != nullptr) lobby->PaintVote(memDC);
				}
				BitBlt(hDC, 0, 0, kScreenWidth, kScreenHeight, memDC, 0, 0, SRCCOPY);

				SelectObject(memDC, oldBitmap);
				DeleteObject(backBuffer);
				DeleteDC(memDC);
			}
			else {
				Renderer_Paint(hWnd, hDC);
			}

			EndPaint(hWnd, &ps);
			break;
		}

		case WM_DESTROY:
			Renderer_Shutdown();
			GameFramework::KillTimer(IDT_LOADING_TIMER);
			PostQuitMessage(0);
			break;

		default:
			return DefWindowProc(hWnd, message, wParam, lParam);
		}
		return 0;
	}

	std::vector<ArrowEffect> networkArrowEffects;

	void ApplyArrowPositions(const std::vector<ArrowStateInfo>& arrows)
	{
		networkArrowEffects.clear();

		for (const ArrowStateInfo& state : arrows) {
			ArrowEffect effect{};

			// 서버 좌표는 중심, TransparentBlt가 받는 좌표는 그림의 왼쪽 위다.
			effect.x = static_cast<float>(state.x) - tileHeight / 2.0f;
			effect.y = static_cast<float>(state.y) - tileHeight / 2.0f;
			effect.active = TRUE;

			networkArrowEffects.push_back(effect);
		}

		arrowEffects = networkArrowEffects.data();
		arrowEffectCount = static_cast<int>(networkArrowEffects.size());
	}
}

HWND GameWindow_Create(HINSTANCE hInst)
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
		return NULL;
	}

	HWND hWnd = CreateWindow(
		WINDOW_CLASS,
		WINDOW_TITLE,
		WS_OVERLAPPEDWINDOW,
		0, 0,
		WINDOW_WIDTH, WINDOW_HEIGHT,
		NULL, NULL,
		hInst,
		NULL);

	if (hWnd == NULL) {
		return NULL;
	}

	mainWindow = hWnd;

	ShowWindow(hWnd, SW_SHOW);
	UpdateWindow(hWnd);

	// 로딩은 닉네임을 입력한 뒤 GameWindow_StartLoading에서 시작
	return hWnd;
}

void GameWindow_StartLoading()
{
	GameFramework::StartTimer(IDT_LOADING_TIMER, 100, false);
}

void GameWindow_OnTimer(int timerId)
{
	if (timerId == IDT_LOADING_TIMER && isLoading) {
		loadingProgress += 5;

		if (loadingProgress >= 100) {
			isLoading = FALSE;
			gameState = STATE_MENU;

			GameFramework::KillTimer(IDT_LOADING_TIMER);
		}
	}
}

void GameWindow_SetLobby(LobbyScreen* lobbyScreen)
{
	lobby = lobbyScreen;
}

void GameWindow_SetChat(ChatUI* chatUI)
{
	chat = chatUI;
}

void GameWindow_SetInput(InputController* inputController)
{
	input = inputController;
}

void GameWindow_SetNickname(NicknameUI* nicknameUI)
{
	nickname = nicknameUI;
	GameWindow_Invalidate();
}

void GameWindow_EnterBattle(const BattleInit& message, uint32_t myPlayerId)
{
	const int stageIdx = static_cast<int>(message.mapId) - 1;
	if (stageIdx < 0 || stageIdx >= 3) return;
	Renderer_SetBattleStars(0);

	// 이전 전투의 구조물, 병력, 효과 비우기
	gameBattle.ClearUnits();
	cannonCount[stageIdx] = 0;
	mortarCount[stageIdx] = 0;
	infernoCount[stageIdx] = 0;
	villageking = tower{};
	cannonShotCount = 0;
	arrowEffectCount = 0;
	infernoEffectCount = 0;

	// 서버가 보낸 구조물을 종류별 배열에 채움. 종류 번호는 서버의 StructureKind와 같음
	for (const StructureInitInfo& structure : message.structures) {
		tower info = {};
		info.structureId = structure.structureId;
		info.x = static_cast<int>(structure.x);
		info.y = static_cast<int>(structure.y);
		info.active = TRUE;
		info.hp = static_cast<int>(structure.hp);
		info.maxHp = static_cast<int>(structure.maxHp);

		switch (structure.type) {
		case 0:
			villageking = info;
			break;
		case 1:
			if (cannonCount[stageIdx] < MAX_TOWER) cannons[stageIdx][cannonCount[stageIdx]++] = info;
			break;
		case 2:
			if (mortarCount[stageIdx] < MAX_TOWER) mortars[stageIdx][mortarCount[stageIdx]++] = info;
			break;
		case 3:
			if (infernoCount[stageIdx] < MAX_TOWER) {
				InfernoTower inferno = {};
				inferno.structureId = structure.structureId;
				inferno.x = info.x;
				inferno.y = info.y;
				inferno.active = TRUE;
				inferno.hp = info.hp;
				inferno.maxHp = info.maxHp;
				inferno.targetId = -1;
				infernos[stageIdx][infernoCount[stageIdx]++] = inferno;
			}
			break;
		}
	}

	// 별 표시 기준이 되는 방어 타워 수
	towercount[stageIdx] = cannonCount[stageIdx] + mortarCount[stageIdx] + infernoCount[stageIdx];
	naturaltowercount[stageIdx] = towercount[stageIdx];

	// 내 마나와 남은 시간
	for (const PlayerInitInfo& player : message.players) {
		if (player.playerId == myPlayerId) mana = player.mana;
	}
	wsprintf(timeStr, TEXT("%02d:%02d"), message.remainingSeconds / 60, message.remainingSeconds % 60);

	gameState = static_cast<GameState>(STATE_STAGE1 + stageIdx);
	if (mainWindow) InvalidateRect(mainWindow, NULL, FALSE);
}

void GameWindow_Invalidate()
{
	if (mainWindow) InvalidateRect(mainWindow, NULL, FALSE);
}

void GameWindow_LeaveBattle()
{
	// 병력과 효과를 비우고 메뉴 화면으로 복귀, 파티 대기창은 그 위에 표시
	gameBattle.ClearUnits();
	cannonShotCount = 0;
	arrowEffectCount = 0;
	infernoEffectCount = 0;
	gameState = STATE_MENU;
	GameWindow_Invalidate();
}

void GameWindow_ApplyUnitCreated(const UnitCreated& message)
{
	// 패킷의 ID, 좌표, HP는 uint32_t이고 Unit은 int로 저장한다.
	if (message.unitId == 0 || message.unitId > INT_MAX ||
		message.ownerId == 0 ||
		message.unitType > static_cast<uint8_t>(UnitType::Giant) ||
		message.x > INT_MAX || message.y > INT_MAX ||
		message.maxHp == 0 || message.maxHp > INT_MAX ||
		message.hp > message.maxHp) {
		return;
	}

	const int unitId = static_cast<int>(message.unitId);
	if (gameBattle.FindUnit(unitId) != nullptr) {
		return;
	}

	const UnitType type = static_cast<UnitType>(message.unitType);
	UnitStats stats = GetUnitStats(type);
	stats.maxHp = static_cast<int>(message.maxHp);

	BattleUnit entry{
		message.ownerId,
		Unit(unitId, type,
			 static_cast<int>(message.x),
			 static_cast<int>(message.y),
			 stats)
	};

	// Unit 생성자는 현재 HP를 최대 HP로 초기화한다.
	entry.unit.TakeDamage(static_cast<int>(message.maxHp - message.hp));

	// 기존 화면 목록의 병종별 순서와 같은 병종 내 소환 순서를 유지한다.
	auto& units = gameBattle.GetUnits();
	auto position = units.begin();
	while (position != units.end() && position->unit.GetType() <= type)
	{
		++position;
	}

	const auto inserted = units.insert(position, entry);
	std::printf("[화면 병력 등록] 서버 ID=%u 저장 ID=%d 좌표=(%d, %d)\n", message.unitId, inserted->unit.GetId(), inserted->unit.x, inserted->unit.y);
	GameWindow_Invalidate();
}

void GameWindow_ApplyBattleState(const BattleState& message)
{
	for (const UnitStateInfo& state : message.units) {
		if (state.unitId == 0 || state.unitId > INT_MAX ||
			state.x > INT_MAX || state.y > INT_MAX) {
			continue;
		}

		Unit* unit = gameBattle.FindUnit(static_cast<int>(state.unitId));
		if (unit == nullptr) {
			continue;
		}

		const int newX = static_cast<int>(state.x);
		const int newY = static_cast<int>(state.y);
		const bool moved = (unit->x != newX || unit->y != newY);

		if (newX != unit->x) {
			unit->facingRight = (newX > unit->x);
		}

		if (moved) {
			// 바바리안·아처는 20틱, 자이언트는 40틱마다 다음 걷기 그림을 표시한다.
			const uint32_t ticksPerFrame =
				(unit->GetType() == UnitType::Giant) ? 40u : 20u;

			unit->frameIndex = static_cast<int>((message.serverTick / ticksPerFrame) % 3u);
		}
		else {
			unit->frameIndex = 0;
		}

		unit->x = newX;
		unit->y = newY;

		// 서버가 계산한 HP를 반영
		const int serverHp = static_cast<int>(state.hp);
		if (state.hp <= INT_MAX && serverHp < unit->GetHp()) {
			unit->TakeDamage(unit->GetHp() - serverHp);
		}
	}

	// 이번 상태에 없는 병력은 서버에서 죽어서 사라진 병력이므로 화면에서도 지움
	{
		auto& units = gameBattle.GetUnits();
		units.erase(
			std::remove_if(units.begin(), units.end(),
				[&message](const BattleUnit& entry) {
					for (const UnitStateInfo& state : message.units) {
						if (static_cast<int>(state.unitId) == entry.unit.GetId()) {
							return false;
						}
					}
					return true;
				}),
			units.end());
	}

	const int stageIdx = static_cast<int>(gameState) - static_cast<int>(STATE_STAGE1);

	// 방어타워가 쏜 포탄과 인페르노 빔을 서버 상태로 매번 다시 채운다.
	cannonShotCount = 0;
	for (const TowerShotInfo& info : message.shots) {
		if (cannonShotCount >= MAX_EFFECTS || info.x > INT_MAX || info.y > INT_MAX) break;

		shot s = {};
		s.x = static_cast<float>(info.x);
		s.y = static_cast<float>(info.y);
		s.active = TRUE;
		s.isMortarShot = (info.kind == 1);
		s.totalLife = 10;                     // 박격포 비행 시간
		s.life = static_cast<int>(info.remainingMs / 200);
		cannonShots[cannonShotCount++] = s;
	}

	infernoEffectCount = 0;
	if (stageIdx >= 0 && stageIdx < 3) {
		for (int i = 0; i < infernoCount[stageIdx]; ++i) {
			infernos[stageIdx][i].isAttacking = FALSE;
		}

		for (const InfernoBeamInfo& beam : message.beams) {
			if (infernoEffectCount >= 50) break;

			for (int i = 0; i < infernoCount[stageIdx]; ++i) {
				if (infernos[stageIdx][i].structureId != beam.towerId) continue;

				infernos[stageIdx][i].isAttacking = TRUE;
				infernos[stageIdx][i].targetId = static_cast<int>(beam.targetUnitId);

				InfernoEffect effect = {};
				effect.x = static_cast<float>(infernos[stageIdx][i].x + 32);
				effect.y = static_cast<float>(infernos[stageIdx][i].y + 32);
				effect.life = 999;
				effect.active = TRUE;
				effect.targetId = static_cast<int>(beam.targetUnitId);
				effect.sourceTowerId = i;
				infernoEffects[infernoEffectCount++] = effect;
				break;
			}
		}
	}

	if (stageIdx >= 0 && stageIdx < 3) {
		// 1. 서버가 보낸 모든 건물의 HP와 active를 먼저 갱신한다.
		for (const StructureStateInfo& state : message.structures) {
			if (state.structureId == 0 || state.maxHp == 0 ||
				state.maxHp > INT_MAX || state.hp > state.maxHp) {
				continue;
			}

			auto applyHp = [&](auto& building) {
				if (building.structureId != state.structureId) return;

				building.hp = static_cast<int>(state.hp);
				building.maxHp = static_cast<int>(state.maxHp);
				building.active = (state.hp > 0);
				};

			applyHp(villageking);

			for (int i = 0; i < cannonCount[stageIdx]; ++i)
				applyHp(cannons[stageIdx][i]);

			for (int i = 0; i < mortarCount[stageIdx]; ++i)
				applyHp(mortars[stageIdx][i]);

			for (int i = 0; i < infernoCount[stageIdx]; ++i)
				applyHp(infernos[stageIdx][i]);
		}

		int remainingTowers = 0;

		for (int i = 0; i < cannonCount[stageIdx]; ++i) {
			if (cannons[stageIdx][i].active) ++remainingTowers;
		}

		for (int i = 0; i < mortarCount[stageIdx]; ++i) {
			if (mortars[stageIdx][i].active) ++remainingTowers;
		}

		for (int i = 0; i < infernoCount[stageIdx]; ++i) {
			if (infernos[stageIdx][i].active) ++remainingTowers;
		}

		towercount[stageIdx] = remainingTowers;
	}

	ApplyArrowPositions(message.arrows);
	GameWindow_Invalidate();
}

void GameWindow_ApplyBattleProgress(const BattleProgress& progress)
{
	const int seconds = progress.remainingSeconds;
	wsprintf(timeStr, TEXT("%02d:%02d"), seconds / 60, seconds % 60);

	Renderer_SetBattleStars(progress.stars);
	GameWindow_Invalidate();
}

void GameWindow_ApplyShopState(const ShopState& shop)
{
	starCount = shop.stars;
	unitAtk = shop.upgrades.attackLevel;
	unitSpeed = shop.upgrades.moveSpeedLevel;
	unitRate = shop.upgrades.attackSpeedLevel;

	for (std::size_t i = 0; i < shop.bestStars.size(); ++i) {
		earn_star[i] = shop.bestStars[i];
	}

	GameWindow_Invalidate();
}

void GameWindow_ApplyBattleResult(const BattleResult& result)
{
	victory = (result.reason == 1);
	gameEnd = TRUE;
	gameState = STATE_END;
	GameWindow_Invalidate();
}

void GameWindow_ReturnToLobby()
{
	gameBattle.ClearUnits();
	ApplyArrowPositions({});
	cannonShotCount = 0;
	infernoEffectCount = 0;

	victory = FALSE;
	gameEnd = FALSE;
	gameState = STATE_MENU;

	GameWindow_Invalidate();
}

void GameWindow_ApplyManaState(const ManaState& state)
{
	mana = state.mana;
	GameWindow_Invalidate();
}