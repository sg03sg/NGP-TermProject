#include "GameWindow.h"
#include "../GameFramework.h"
#include "../GameTypes.h"
#include "InputController.h"
#include "NicknameUI.h"
#include <imm.h>

#pragma comment(lib, "imm32.lib")

namespace {
	const TCHAR* WINDOW_CLASS = TEXT("ClientGameWindow");
	const TCHAR* WINDOW_TITLE = TEXT("Clash Of Clans");

	const int WINDOW_WIDTH = 1280;
	const int WINDOW_HEIGHT = 940;

	HWND mainWindow = NULL;
	std::function<void()> paint;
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

		case WM_PAINT:
			// 그리기는 등록한 대상이 담당, 등록 전에는 기본 처리로 검은 배경만 표시
			if (!paint) return DefWindowProc(hWnd, message, wParam, lParam);
			paint();
			break;

		case WM_DESTROY:
			GameFramework::KillTimer(IDT_LOADING_TIMER);
			PostQuitMessage(0);
			break;

		default:
			return DefWindowProc(hWnd, message, wParam, lParam);
		}
		return 0;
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

void GameWindow_SetPaint(std::function<void()> paintFn)
{
	paint = std::move(paintFn);
	GameWindow_Invalidate();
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

void GameWindow_Invalidate()
{
	if (mainWindow) InvalidateRect(mainWindow, NULL, FALSE);
}
