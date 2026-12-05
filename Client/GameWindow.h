#pragma once

#include <windows.h>
#include <functional>

class InputController;
class NicknameUI;

// 게임 창 생성, 로딩은 닉네임을 입력한 뒤 GameWindow_StartLoading으로 시작
// 화면은 등록한 그리기 함수가 그리고, 창은 메시지 루프를 가진 GameFramework::Run에서 갱신
HWND GameWindow_Create(HINSTANCE hInst);

// 로딩 타이머 시작, 닉네임을 서버로 보낸 뒤 호출
void GameWindow_StartLoading();

// WM_PAINT에서 호출할 그리기 함수 등록
void GameWindow_SetPaint(std::function<void()> paint);

// 창의 마우스 클릭과 키 입력을 넘겨줄 대상 등록
void GameWindow_SetInput(InputController* input);

// 로딩 화면에 얹어 그릴 닉네임 입력 UI 등록, 입력하는 동안 키 입력은 이 UI가 먼저 받음
void GameWindow_SetNickname(NicknameUI* nickname);

// 창을 다시 그리도록 요청
void GameWindow_Invalidate();
