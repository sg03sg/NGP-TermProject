#include "GameRenderer.h"
#include "ClientMapPos.h"
#include "LobbyUiCommon.h"
#include "PartyUI.h"
#include "../resource.h"
#include <array>
#include <tchar.h>
#include <mmsystem.h>

#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "winmm.lib")

namespace {
    constexpr int kStructureDrawSize = 64;
    constexpr int kTownHallDrawSize = 58;
    constexpr COLORREF kHealthBarColor = RGB(0, 255, 0);
    constexpr std::array<COLORREF, 3> kPartyUnitHealthBarColors = {
        RGB(65, 160, 255), RGB(255, 153, 25), RGB(225, 110, 255)
    };

    COLORREF UnitHealthBarColor(PlayerId ownerId, PlayerId myPlayerId,
                                const std::vector<PlayerInitInfo>& players)
    {
        if (ownerId == myPlayerId) return kHealthBarColor;

        std::size_t colorIndex = 0;
        for (const PlayerInitInfo& player : players) {
            if (player.playerId == myPlayerId) continue;
            if (colorIndex == kPartyUnitHealthBarColors.size()) break;
            if (player.playerId == ownerId) return kPartyUnitHealthBarColors[colorIndex];
            ++colorIndex;
        }

        return RGB(200, 200, 200);
    }

    const TCHAR* const kTips[] = {
        _T("Tip: 전략을 잘 세워 스테이지를 클리어해 보세요."),
        _T("Tip: 클리어가 힘들다면 업그레이드를 활용해 보세요."),
        _T("Tip: 별 3개 도달 시 2스테이지 진입 및 아처 해금입니다."),
        _T("Tip: 별 6개 도달 시 3스테이지 진입 및 자이언트 해금입니다.")
    };

    // 지정한 색을 투명색으로 하여 원하는 크기로 그림
    void DrawKeyed(HDC target, HDC source, const Image& image, int x, int y, int width, int height, COLORREF key)
    {
        SelectObject(source, image.handle);
        TransparentBlt(target, x, y, width, height, source, 0, 0, image.info.bmWidth, image.info.bmHeight, key);
    }

    // 그림의 (0, 1) 픽셀 색을 투명색으로 사용
    void DrawSprite(HDC target, HDC source, const Image& image, int x, int y, int width, int height)
    {
        SelectObject(source, image.handle);
        DrawKeyed(target, source, image, x, y, width, height, GetPixel(source, 0, 1));
    }

    void DrawStretched(HDC target, HDC source, const Image& image, int width, int height)
    {
        SelectObject(source, image.handle);
        StretchBlt(target, 0, 0, width, height, source, 0, 0, image.info.bmWidth, image.info.bmHeight, SRCCOPY);
    }

    void FillColor(HDC hdc, const RECT& area, COLORREF color)
    {
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(hdc, &area, brush);
        DeleteObject(brush);
    }

    void DrawHealthBar(HDC hdc, int x, int y, int width, int height, int hp, int maxHp,
                       COLORREF fillColor = kHealthBarColor)
    {
        const int filled = (hp * width) / maxHp;
        const RECT background = { x, y - height - 2, x + width, y - 2 };
        const RECT foreground = { x, y - height - 2, x + filled, y - 2 };

        FillColor(hdc, background, RGB(60, 60, 60));
        FillColor(hdc, foreground, fillColor);
        FrameRect(hdc, &background, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }

    // 오른쪽 위의 보유 별 개수, 글자 설정은 이후 그리기에도 유지
    void DrawStarCount(HDC hdc, int starCount)
    {
        HFONT font = CreateFont(
            36, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, _T("맑은 고딕"));
        HFONT oldFont = (HFONT)SelectObject(hdc, font);

        TCHAR text[30];
        wsprintf(text, _T("★ 별 : %d"), starCount);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 0));
        TextOut(hdc, uis[3].x + 40, uis[3].y, text, lstrlen(text));

        SelectObject(hdc, oldFont);
        DeleteObject(font);
    }

    // 배경 위에 상자를 그리고 가운데에 글자 표시
    void DrawBoxText(HDC hdc, const RECT& area, const TCHAR* text)
    {
        RECT textArea = area;
        Rectangle(hdc, area.left, area.top, area.right, area.bottom);
        DrawText(hdc, text, -1, &textArea, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void DrawUpgradeLevel(HDC hdc, const RECT& button, int level)
    {
        TCHAR text[20];
        wsprintf(text, _T("레벨 : %d"), level);
        TextOut(hdc, button.right + 50, (button.bottom + button.top) / 2, text, lstrlen(text));
    }

    const StructureInitInfo* FindStructure(const BattleSnapshot& snapshot, uint32_t structureId)
    {
        for (const StructureInitInfo& structure : snapshot.structures)
            if (structure.structureId == structureId) return &structure;
        return nullptr;
    }

    const UnitView* FindUnit(const BattleSnapshot& snapshot, uint32_t unitId)
    {
        for (const UnitView& unit : snapshot.units)
            if (unit.id == unitId) return &unit;
        return nullptr;
    }
}

// ResourceManager ----------------------------------------------------------------------------------------

template <typename Fn>
void ResourceManager::ForEach(Fn fn)
{
    Image* const singles[] = {
        &logo, &menuBackground, &door, &shopBackground, &shopBarbarian, &shopArcher, &shopGiant, &victory, &defeat,
        &unitPanel, &barbarianIcon, &archerIcon, &giantIcon, &manaBar, &starEmpty, &starFilled,
        &stageMap, &townHall, &cannon, &mortar, &inferno, &arrow, &cannonBall
    };
    for (Image* image : singles) fn(*image);

    for (int i = 0; i < 3; ++i) {
        fn(barbarianLeft[i]);
        fn(barbarianRight[i]);
        fn(archerLeft[i]);
        fn(archerRight[i]);
        fn(giant[i]);
    }
}

bool ResourceManager::Load(HINSTANCE hInst)
{
    if (loaded_) return true;

    hInst_ = hInst;

    const auto load = [hInst](Image& image, int resourceId) {
        image.handle = static_cast<HBITMAP>(LoadImage(hInst, MAKEINTRESOURCE(resourceId), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
        if (image.handle) GetObject(image.handle, sizeof(BITMAP), &image.info);
    };

    load(logo, IDB_BITMAP41);
    load(menuBackground, IDB_BITMAP24);
    load(door, IDB_BITMAP25);
    load(shopBackground, IDB_BITMAP26);
    load(shopBarbarian, IDB_BITMAP33);
    load(shopArcher, IDB_BITMAP32);
    load(shopGiant, IDB_BITMAP34);
    load(victory, IDB_BITMAP22);
    load(defeat, IDB_BITMAP21);

    load(unitPanel, IDB_BITMAP17);
    load(barbarianIcon, IDB_BITMAP2);
    load(archerIcon, IDB_BITMAP7);
    load(giantIcon, IDB_BITMAP16);
    load(manaBar, IDB_BITMAP18);
    load(starEmpty, IDB_BITMAP19);
    load(starFilled, IDB_BITMAP20);

    load(stageMap, IDB_BITMAP1);
    load(townHall, IDB_BITMAP13);
    load(cannon, IDB_BITMAP5);
    load(mortar, IDB_BITMAP23);
    load(inferno, IDB_BITMAP31);
    load(arrow, IDB_BITMAP8);
    load(cannonBall, IDB_BITMAP9);

    for (int i = 0; i < 3; ++i) {
        load(barbarianLeft[i], IDB_BITMAP2 + i);
        load(barbarianRight[i], IDB_BITMAP10 + i);
        load(archerLeft[i], IDB_BITMAP35 + i);
        load(archerRight[i], IDB_BITMAP38 + i);
        load(giant[i], IDB_BITMAP14 + i);
    }

    loaded_ = true;
    return true;
}

void ResourceManager::Play(Sound sound)
{
    if (sound == playing_) return;
    playing_ = sound;

    PlaySound(NULL, NULL, 0);   // 이전 소리 정지

    switch (sound) {
    case Sound::Loading:
        PlaySound(MAKEINTRESOURCE(IDR_WAVE1), hInst_, SND_RESOURCE | SND_ASYNC);
        break;
    case Sound::Menu:
        PlaySound(MAKEINTRESOURCE(IDR_WAVE2), hInst_, SND_RESOURCE | SND_ASYNC | SND_LOOP);
        break;
    case Sound::Battle:
        PlaySound(MAKEINTRESOURCE(IDR_WAVE3), hInst_, SND_RESOURCE | SND_ASYNC | SND_LOOP);
        break;
    case Sound::None:
        break;
    }
}

void ResourceManager::Release()
{
    if (!loaded_) return;

    Play(Sound::None);

    ForEach([](Image& image) {
        if (image.handle) DeleteObject(image.handle);
        image = Image{};
    });
    loaded_ = false;
}

// GameRenderer -------------------------------------------------------------------------------------------
// 각 함수는 바꾼 펜·브러시·글자 설정을 되돌려 위에 얹는 UI에 영향을 주지 않음

void GameRenderer::DrawLoading(HDC hdc, int progress)
{
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);

    const RECT screen = { 0, 0, kScreenWidth, kScreenHeight };
    FillColor(hdc, screen, RGB(20, 20, 20));
    if (resources_.logo.handle) DrawStretched(hdc, source, resources_.logo, kScreenWidth, kScreenHeight);

    const int left = (kScreenWidth - 400) / 2;
    const int top = kScreenHeight - 145;
    const RECT bar = { left, top, left + 400, top + 30 };
    const RECT fill = { left + 2, top + 2, left + 2 + (396 * progress / 100), top + 28 };
    FillColor(hdc, bar, RGB(60, 60, 60));
    FillColor(hdc, fill, RGB(180, 0, 255));

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    RECT textArea = { 0, top + 40, kScreenWidth, top + 80 };
    DrawText(hdc, kTips[progress % 4], -1, &textArea, DT_CENTER);

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawMenu(HDC hdc, int starCount)
{
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);

    if (resources_.menuBackground.handle) DrawStretched(hdc, source, resources_.menuBackground, kScreenWidth, kScreenHeight);

    for (const RECT& door : doorRects)
        DrawKeyed(hdc, source, resources_.door, door.left, door.top, 100, 100, RGB(255, 255, 255));

    RECT shop = shopButton;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    FillColor(hdc, shop, RGB(100, 60, 150));
    FrameRect(hdc, &shop, (HBRUSH)GetStockObject(WHITE_BRUSH));
    DrawText(hdc, _T("상점"), -1, &shop, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    DrawStarCount(hdc, starCount);

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawShop(HDC hdc, const ShopState& shop)
{
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);

    if (resources_.shopBackground.handle) {
        SelectObject(source, resources_.shopBackground.handle);
        BitBlt(hdc, 0, 0, resources_.shopBackground.info.bmWidth, resources_.shopBackground.info.bmHeight, source, 0, -200, SRCCOPY);
    }

    DrawSprite(hdc, source, resources_.shopBarbarian, shopunit.left + 50, shopunit.top, shopunit.right, shopunit.bottom);
    DrawSprite(hdc, source, resources_.shopArcher, shopunit.left + shopunit.right + 170, shopunit.top, shopunit.right, shopunit.bottom);
    DrawSprite(hdc, source, resources_.shopGiant, shopunit.left + 2 * shopunit.right + 320, shopunit.top + 30, shopunit.right - 20, shopunit.bottom - 50);

    DrawStarCount(hdc, shop.stars);

    SetTextColor(hdc, RGB(255, 0, 0));
    DrawBoxText(hdc, btnAtk, _T("공격력 +"));
    DrawBoxText(hdc, btnSpeed, _T("이동속도 +"));
    DrawBoxText(hdc, btnRate, _T("공격속도 +"));

    SetTextColor(hdc, RGB(255, 0, 255));
    DrawUpgradeLevel(hdc, btnAtk, shop.upgrades.attackLevel);
    DrawUpgradeLevel(hdc, btnSpeed, shop.upgrades.moveSpeedLevel);
    DrawUpgradeLevel(hdc, btnRate, shop.upgrades.attackSpeedLevel);

    const RECT reset = ShopResetButtonRect();
    Rectangle(hdc, reset.left, reset.top, reset.right, reset.bottom);
    SetTextColor(hdc, RGB(0, 0, 0));
    RECT resetText = reset;
    DrawText(hdc, _T("업그레이드 초기화"), -1, &resetText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT exitButton = shopExitButton;
    FillRect(hdc, &exitButton, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawText(hdc, _T("뒤로"), -1, &exitButton, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawBattle(HDC hdc, const BattleSnapshot& snapshot, const ManaState& manaState,
                              const ShopState& shop, PlayerId myPlayerId,
                              const std::vector<PlayerInitInfo>& players)
{
    const int mana = manaState.mana;
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);
    const ResourceManager& images = resources_;

    if (images.stageMap.handle) {
        SelectObject(source, images.stageMap.handle);
        BitBlt(hdc, 0, 0, images.stageMap.info.bmWidth, images.stageMap.info.bmHeight, source, 0, 0, SRCCOPY);
    }

    // 병력 그림과 체력 막대
    const auto drawUnits = [&](UnitType type) {
        for (const UnitView& unit : snapshot.units) {
            if (unit.type != type) continue;

            if (type == UnitType::Giant) {
                DrawSprite(hdc, source, images.giant[unit.frame], unit.x, unit.y, static_cast<int>(tileHeight * 1.3), static_cast<int>(tileHeight * 1.3));
            }
            else {
                const Image* walk = (type == UnitType::Barbarian)
                    ? (unit.facingRight ? images.barbarianRight : images.barbarianLeft)
                    : (unit.facingRight ? images.archerRight : images.archerLeft);
                DrawSprite(hdc, source, walk[unit.frame], unit.x, unit.y, tileHeight, tileHeight);
            }
            const COLORREF healthColor = UnitHealthBarColor(unit.ownerId, myPlayerId, players);
            DrawHealthBar(hdc, unit.x, unit.y, tileHeight, 6, unit.hp, unit.maxHp, healthColor);
        }
    };

    drawUnits(UnitType::Barbarian);
    drawUnits(UnitType::Archer);

    // 서버의 화살 좌표는 중심, 그리는 좌표는 그림의 왼쪽 위
    for (const ArrowStateInfo& arrow : snapshot.arrows) {
        const int x = static_cast<int>(static_cast<float>(arrow.x) - tileHeight / 2.0f);
        const int y = static_cast<int>(static_cast<float>(arrow.y) - tileHeight / 2.0f);
        DrawSprite(hdc, source, images.arrow, x, y, tileHeight, tileHeight);
    }

    drawUnits(UnitType::Giant);

    // 남아 있는 방어 타워, 대포·박격포·인페르노 순서
    for (const uint8_t type : { kCannonType, kMortarType, kInfernoType }) {
        for (const StructureInitInfo& tower : snapshot.structures) {
            if (tower.type != type || tower.hp == 0) continue;

            const int x = static_cast<int>(tower.x);
            const int y = static_cast<int>(tower.y);
            if (type == kCannonType)
                DrawKeyed(hdc, source, images.cannon, x, y, kStructureDrawSize, kStructureDrawSize, RGB(0, 0, 0));
            else
                DrawSprite(hdc, source, type == kMortarType ? images.mortar : images.inferno, x, y, kStructureDrawSize, kStructureDrawSize);
            DrawHealthBar(hdc, x, y, kStructureDrawSize, 6, static_cast<int>(tower.hp), static_cast<int>(tower.maxHp));
        }
    }

    // 대포알과 박격포탄, 박격포탄은 포물선 보정
    for (const TowerShotInfo& shot : snapshot.shots) {
        const bool isMortar = (shot.kind == 1);
        const int size = isMortar ? 24 : 10;
        const float drawX = static_cast<float>(shot.x) - size / 2.0f;
        float drawY = static_cast<float>(shot.y) - size / 2.0f;

        if (isMortar) {
            constexpr int kTotalLife = 10;   // 박격포 비행 시간, 200ms 단위
            const int life = shot.remainingMs / 200;
            const float t = static_cast<float>(kTotalLife - life) / static_cast<float>(kTotalLife);
            drawY += -50.0f * t * (1.0f - t);
        }

        DrawSprite(hdc, source, images.cannonBall, static_cast<int>(drawX), static_cast<int>(drawY), size, size);
    }

    for (const StructureInitInfo& hall : snapshot.structures) {
        if (hall.type != kTownHallType || hall.hp == 0) continue;

        const int x = static_cast<int>(hall.x);
        const int y = static_cast<int>(hall.y);
        DrawSprite(hdc, source, images.townHall, x, y, kTownHallDrawSize, kTownHallDrawSize);
        DrawHealthBar(hdc, x, y, kStructureDrawSize, 6, static_cast<int>(hall.hp), static_cast<int>(hall.maxHp));
    }

    // 병종 UI와 소환 비용
    DrawSprite(hdc, source, images.unitPanel, uis[0].x, uis[0].y, uis[0].length, uis[0].height);

    const Image* const icons[] = { &images.barbarianIcon, &images.archerIcon, &images.giantIcon };
    const TCHAR* const costs[] = { _T("5"), _T("5"), _T("10") };
    for (int i = 0; i < 3; ++i) {
        DrawSprite(hdc, source, *icons[i], uis[1].x + 60 * i, uis[1].y, uis[1].length, uis[1].height);
        TextOut(hdc, uis[1].x + 25 + 60 * i, uis[1].y + uis[1].height - 5, costs[i], lstrlen(costs[i]));
        if (i < 2) {
            MoveToEx(hdc, uis[1].x + 55 + 60 * i, uis[1].y, NULL);
            LineTo(hdc, uis[1].x + 55 + 60 * i, uis[1].y + uis[1].height);
        }
    }

    // 마나 막대, 길이는 지금까지 얻은 별에 따라 증가
    const int earned = shop.bestStars[0] + shop.bestStars[1] + shop.bestStars[2];
    const int manaLength = uis[2].length + (earned >= 6 ? 20 : earned >= 3 ? 10 : 0);
    DrawSprite(hdc, source, images.manaBar, uis[2].x, uis[2].y, manaLength, uis[2].height);

    HBRUSH blue = CreateSolidBrush(RGB(0, 0, 255));
    HGDIOBJ oldBrush = SelectObject(hdc, blue);
    HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
    Rectangle(hdc, uis[2].x + 17, uis[2].y + 12, uis[2].x + 12 + mana, uis[2].y + 23);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeleteObject(blue);

    TCHAR manaText[30];
    wsprintf(manaText, _T("%d / %d"), mana, manaLength - 10);
    TextOut(hdc, uis[2].x + 20, uis[2].y + 40, manaText, lstrlen(manaText));

    // 인페르노 빔
    HPEN beamPen = CreatePen(PS_SOLID, 4, RGB(255, 253, 126));
    HGDIOBJ previousPen = SelectObject(hdc, beamPen);
    for (const InfernoBeamInfo& beam : snapshot.beams) {
        const StructureInitInfo* tower = FindStructure(snapshot, beam.towerId);
        const UnitView* target = FindUnit(snapshot, beam.targetUnitId);
        if (tower == nullptr || tower->type != kInfernoType || target == nullptr) continue;

        MoveToEx(hdc, static_cast<int>(tower->x) + 32, static_cast<int>(tower->y) + 32, NULL);
        LineTo(hdc, target->x + tileWidth / 2, target->y + tileHeight / 2);
    }
    SelectObject(hdc, previousPen);
    DeleteObject(beamPen);

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawProgress(HDC hdc, const BattleProgress& progress)
{
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);

    TCHAR time[16];
    wsprintf(time, _T("%02d:%02d"), progress.remainingSeconds / 60, progress.remainingSeconds % 60);
    TextOut(hdc, uis[3].x + 70, uis[3].y + 60, time, lstrlen(time));

    // 왼쪽부터 획득한 별 수만큼 채운 별, 나머지는 빈 별
    for (int i = 0; i < 3; ++i) {
        const Image& star = i < progress.stars ? resources_.starFilled : resources_.starEmpty;
        DrawSprite(hdc, source, star, uis[3].x + 60 * i, uis[3].y, uis[3].length, uis[3].height);
    }

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawResult(HWND hWnd, HDC hdc, const BattleResult& result)
{
    const int saved = SaveDC(hdc);
    HDC source = CreateCompatibleDC(hdc);
    const bool isVictory = (result.reason == 1);

    RECT client;
    GetClientRect(hWnd, &client);
    DrawStretched(hdc, source, isVictory ? resources_.victory : resources_.defeat, client.right, client.bottom);

    HFONT font = CreateFont(60, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, _T("맑은 고딕"));
    HFONT oldFont = (HFONT)SelectObject(hdc, font);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    RECT textArea = { 300, 650, 800, 780 };
    DrawText(hdc, isVictory ? _T("게임승리!\n아무 곳이나 클릭하세요") : _T("게임패배..\n아무 곳이나 클릭하세요"), -1, &textArea, DT_LEFT | DT_TOP | DT_WORDBREAK);

    SelectObject(hdc, oldFont);
    DeleteObject(font);

    DeleteDC(source);
    RestoreDC(hdc, saved);
}

void GameRenderer::DrawVote(HDC hdc, const VoteState& voteState)
{
    if (voteState.active && voteWindow_ != nullptr)
        voteWindow_->DrawVote(hdc, voteState);
}
