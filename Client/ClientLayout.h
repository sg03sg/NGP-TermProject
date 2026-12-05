#pragma once
#include <windows.h>
#include "../GameTypes.h"

// 클라이언트 화면의 고정 배치 좌표, 그리기와 클릭 판별이 함께 사용

struct UI {
    int x, y;
    int length, height;
};

// 병종 UI 배경, 병종 아이콘, 마나 막대, 첫 번째 별
inline constexpr UI uis[4] = {
    { 320, 730, 700, 150 },
    { 390, 750, 70, 100 },
    { 50, 50, 110, 30 },
    { 1060, 50, 50, 50 }
};

// 전장 한 칸의 크기, 병력 그림 크기의 기준
inline constexpr int tileWidth = 31;
inline constexpr int tileHeight = 22;

// 메뉴와 상점 화면
inline constexpr RECT doorRects[DOOR_COUNT] = {
    { 400, 350, 500, 450 },
    { 600, 350, 700, 450 },
    { 800, 350, 900, 450 }
};
inline constexpr RECT shopButton = { 50, 800, 200, 860 };
inline constexpr RECT shopExitButton = { 1160, 210, 1210, 260 };
inline constexpr RECT shopunit = { 0, 270, 300, 400 };
inline constexpr RECT btnAtk = { 540, 700, 740, 740 };
inline constexpr RECT btnSpeed = { 540, 760, 740, 800 };
inline constexpr RECT btnRate = { 540, 820, 740, 860 };

inline RECT ShopResetButtonRect()
{
    const int x = uis[3].x;
    const int top = 960 - uis[3].y - 150;
    return RECT{ x, top, x + 150, top + 50 };
}
