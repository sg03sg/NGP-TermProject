#include "InputController.h"
#include "GameWindow.h"
#include "LobbyUiCommon.h"
#include "../resource.h"
#include "../RendererGlobals.h"
#include "../GameTypes.h"

namespace {
    // 전투 화면 하단 병종 UI의 슬롯, Renderer가 uis[1]을 기준으로 60픽셀 간격으로 그리는 위치와 같음
    constexpr int kUnitSlotCount = 3;
    constexpr int kUnitSlotStep = 60;
    constexpr int kUnitSlotWidth[kUnitSlotCount] = { 55, 55, 70 };

    // 구조물 한 칸의 화면상 크기
    constexpr int kStructureSize = 64;

    // 스테이지별로 잠긴 병종
    constexpr bool kUnitLocked[3][kUnitSlotCount] = {
        { false, true,  true  },   // 1스테이지: 바바리안만
        { false, false, true  },   // 2스테이지: 바바리안, 아처
        { false, false, false },   // 3스테이지: 전부
    };

    RECT UnitSlotRect(int index)
    {
        const int left = uis[1].x + kUnitSlotStep * index;
        return RECT{ left, uis[1].y, left + kUnitSlotWidth[index], uis[1].y + uis[1].height };
    }

    RECT UnitPanelRect()
    {
        return RECT{ uis[0].x, uis[0].y, uis[0].x + uis[0].length, uis[0].y + uis[0].height };
    }

    bool IsOnTower(const tower& target, const POINT& point)
    {
        if (!target.active) return false;
        const RECT area = { target.x, target.y, target.x + kStructureSize, target.y + kStructureSize };
        return PtInRect(&area, point) != FALSE;
    }

    // 마을회관이나 방어 타워 위의 클릭인지
    bool IsOnStructure(const POINT& point)
    {
        if (IsOnTower(villageking, point)) return true;

        const int stageIdx = gameState - STATE_STAGE1;
        if (stageIdx < 0 || stageIdx >= 3) return false;

        for (int i = 0; i < cannonCount[stageIdx]; ++i)
            if (IsOnTower(cannons[stageIdx][i], point)) return true;
        for (int i = 0; i < mortarCount[stageIdx]; ++i)
            if (IsOnTower(mortars[stageIdx][i], point)) return true;
        for (int i = 0; i < infernoCount[stageIdx]; ++i) {
            const InfernoTower& inferno = infernos[stageIdx][i];
            if (!inferno.active) continue;
            const RECT area = { inferno.x, inferno.y, inferno.x + kStructureSize, inferno.y + kStructureSize };
            if (PtInRect(&area, point)) return true;
        }
        return false;
    }
}

InputController::InputController(LobbyScreen& lobby, ChatUI& chat, SendFn send, RequestIdFn nextRequestId) : lobby_(lobby), chat_(chat), send_(std::move(send)), nextRequestId_(std::move(nextRequestId))
{

}

InputController::~InputController()
{
    if (lockBitmap_ != nullptr) DeleteObject(lockBitmap_);
}

void InputController::OnLButtonDown(int x, int y)
{
    // 로딩 중에는 모든 클릭 무시
    if (isLoading) return;

    const POINT point = { x, y };

    if (gameState == STATE_SHOP) {
        OnShopClick(point);
        return;
    }

    switch (lobby_.State().Screen()) {
    case ScreenState::Lobby:
        OnLobbyClick(point);
        break;
    case ScreenState::PartyWaiting:
        OnPartyClick(point);
        break;
    case ScreenState::Battle:
        OnBattleClick(point);
        break;
    case ScreenState::Result:
        lobby_.OnLeaveClicked();
        break;
    default:
        break;
    }
}

bool InputController::IsChatInputActive() const
{
    const ScreenState screen = lobby_.State().Screen();
    return !isLoading && (screen == ScreenState::PartyWaiting || screen == ScreenState::Battle) && chat_.IsOpen();
}

void InputController::OnChar(wchar_t ch)
{
    // 파티 대기창이나 전투 화면에서 채팅창이 열려 있을 때만 키 입력을 채팅으로 전달
    if (!IsChatInputActive()) return;

    if (ch == L'\r') chat_.OnEnterKey();
    else chat_.OnChar(ch);
}

void InputController::OnKeyDown(WPARAM key)
{
    if (!IsChatInputActive()) return;
    chat_.OnKeyDown(key);
}

void InputController::OnImeComposition(const std::wstring& result, const std::wstring& composing)
{
    if (!IsChatInputActive()) return;
    chat_.OnComposition(result, composing);
}

bool InputController::IsUnitLocked(UnitType type) const
{
    const int stageIdx = gameState - STATE_STAGE1;
    const int unitIdx = static_cast<int>(type);
    if (stageIdx < 0 || stageIdx >= 3) return false;
    if (unitIdx < 0 || unitIdx >= kUnitSlotCount) return false;
    return kUnitLocked[stageIdx][unitIdx];
}

void InputController::NormalizeSelection()
{
    if (IsUnitLocked(selectedType_)) selectedType_ = UnitType::Barbarian;
}

void InputController::SelectUnit(UnitType type)
{
    selectedType_ = type;
    GameWindow_Invalidate();
}

void InputController::PaintOverlay(HDC hdc)
{
    if (lobby_.State().Screen() != ScreenState::Battle) return;

    NormalizeSelection();

    // 잠긴 병종 슬롯은 아이콘 위에 사슬과 자물쇠 이미지를 얹어 선택할 수 없음을 나타냄
#ifdef IDB_UNIT_LOCK
    if (lockBitmap_ == nullptr) lockBitmap_ = LoadResourceBitmap(IDB_UNIT_LOCK);
#endif

    for (int i = 0; i < kUnitSlotCount; ++i) {
        if (!IsUnitLocked(static_cast<UnitType>(i))) continue;

        const RECT slot = UnitSlotRect(i);

        if (lockBitmap_ != nullptr) {
            // 이미지가 슬롯보다 좁으면 가운데에 맞춰 그림
            BITMAP info;
            GetObject(lockBitmap_, sizeof(info), &info);
            const int x = slot.left + ((slot.right - slot.left) - info.bmWidth) / 2;
            DrawTransparentBitmap(hdc, lockBitmap_, x, slot.top);
        }
    }

    // 선택된 병종 슬롯에 노란 테두리 표시
    const RECT slot = UnitSlotRect(static_cast<int>(selectedType_));
    HBRUSH brush = CreateSolidBrush(RGB(255, 220, 0));
    for (int i = 0; i < 3; ++i) {
        const RECT frame = { slot.left - i, slot.top - i, slot.right + i, slot.bottom + i };
        FrameRect(hdc, &frame, brush);
    }
    DeleteObject(brush);
}

void InputController::OnLobbyClick(const POINT& point)
{

    // 문이 그려지는 메뉴 화면에서만 맵 선택
    if (gameState != STATE_MENU) return;

    if (PtInRect(&shopButton, point)) {
        gameState = STATE_SHOP;
        GameWindow_Invalidate();
        return;
    }

    for (int i = 0; i < DOOR_COUNT; ++i) {
        if (PtInRect(&doorRects[i], point)) {
            lobby_.OnMapClicked(static_cast<uint8_t>(i + 1));   // 문 번호가 곧 스테이지 번호
            return;
        }
    }

}

void InputController::OnPartyClick(const POINT& point)
{
    if (PtInRect(&shopButton, point)) {
        gameState = STATE_SHOP;
        GameWindow_Invalidate();
        return;
    }
    // 채팅 아이콘은 채팅창을 열고 닫음
    const RECT chatIcon = chat_.ToggleButtonRect();
    if (PtInRect(&chatIcon, point)) {
        chat_.Toggle();
        return;
    }

    // 파티 대기창이 떠 있는 동안 창 밖 클릭은 뒤의 화면으로 전달하지 않고 무시
    const RECT start = PartyUI::StartButtonRect();
    const RECT leave = PartyUI::LeaveButtonRect();

    if (PtInRect(&start, point)) lobby_.OnStartClicked();
    else if (PtInRect(&leave, point)) lobby_.OnLeaveClicked();
}

void InputController::OnBattleClick(const POINT& point)
{
    if (gameState < STATE_STAGE1 || gameState > STATE_STAGE3) return;

    // 중단 투표창 위의 클릭은 투표 버튼만 처리하고 전장 클릭으로 보지 않음
    if (lobby_.State().Vote().active) {
        const RECT votePanel = PartyUI::VotePanelRect();
        if (PtInRect(&votePanel, point)) {
            const RECT resume = PartyUI::VoteResumeRect();
            const RECT stop = PartyUI::VoteStopRect();
            if (PtInRect(&resume, point)) lobby_.OnVoteClicked(false);
            else if (PtInRect(&stop, point)) lobby_.OnVoteClicked(true);
            return;
        }
    }

    // 채팅 아이콘은 채팅창을 열고 닫으며, 열린 채팅창 안의 클릭은 전장 클릭으로 보지 않고 무시
    const RECT chatIcon = chat_.ToggleButtonRect();
    if (PtInRect(&chatIcon, point)) {
        chat_.Toggle();
        return;
    }
    if (chat_.IsOpen()) {
        const RECT chatWindow = chat_.WindowRect();
        if (PtInRect(&chatWindow, point)) return;
    }

    // 하단 병종 UI 위 클릭은 병종 선택이며 UI의 나머지 부분은 전장으로 보지 않고 무시
    const RECT panel = UnitPanelRect();
    if (PtInRect(&panel, point)) {
        for (int i = 0; i < kUnitSlotCount; ++i) {
            const RECT slot = UnitSlotRect(i);
            if (PtInRect(&slot, point)) {
                // 잠긴 병종은 선택되지 않고 기존 선택을 유지
                if (!IsUnitLocked(static_cast<UnitType>(i))) SelectUnit(static_cast<UnitType>(i));
                return;
            }
        }
        return;
    }

    // 구조물 위에는 소환하지 않음
    if (!IsInsideSpawnArea(point.x, point.y)) return;
    if (IsOnStructure(point)) return;

    // 이전 스테이지에서 고른 병종이 이번 스테이지에서 잠겨 있으면 바바리안으로 되돌리고, 잠긴 병종은 소환하지 않음
    NormalizeSelection();
    if (IsUnitLocked(selectedType_)) return;

    // 전장 클릭은 선택된 병종의 소환 요청으로 서버에 전송, 소환 성공 여부는 서버의 응답으로 반영
    PacketCodec::Packet packet;
    if (BuildSpawnRequest(selectedType_, point, packet) && send_(packet))
        printf("[송신] SPAWN_REQUEST type=%d position=(%ld, %ld)\n", static_cast<int>(selectedType_), point.x, point.y);
}

void InputController::OnShopClick(const POINT& point)
{
    if (PtInRect(&shopExitButton, point)) {
        gameState = STATE_MENU;
        GameWindow_Invalidate();
        return;
    }

    ShopAction action;
    const RECT resetButton = ShopResetButtonRect();
    if (PtInRect(&resetButton, point)) {
        action = ShopAction::Reset;
    }
    else if (PtInRect(&btnAtk, point)) {
        action = ShopAction::UpgradeAttack;
    }
    else if (PtInRect(&btnSpeed, point)) {
        action = ShopAction::UpgradeMoveSpeed;
    }
    else if (PtInRect(&btnRate, point)) {
        action = ShopAction::UpgradeAttackSpeed;
    }
    else {
        return;
    }

    ShopRequest request{};
    request.action = static_cast<uint8_t>(action);
    if (!send_(PacketCodec::Encode(request, nextRequestId_()))) {
        printf("[오류] SHOP_REQUEST 전송 실패\n");
    }
}

bool InputController::BuildSpawnRequest(UnitType type, const POINT& pos, PacketCodec::Packet& packet)
{
    // 화면 좌표가 곧 전장 좌표
    if (pos.x < 0 || pos.y < 0) return false;

    SpawnRequest request;
    request.unitType = static_cast<uint8_t>(type);
    request.x = static_cast<uint32_t>(pos.x);
    request.y = static_cast<uint32_t>(pos.y);

    packet = PacketCodec::Encode(request, nextRequestId_());
    return !packet.empty();
}