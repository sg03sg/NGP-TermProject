#pragma once
#include <windows.h>
#include "ClientState.h"

class PartyUI;

// 비트맵 하나와 크기 정보
struct Image {
    HBITMAP handle = nullptr;
    BITMAP  info{};
};

// 실행 파일에 포함된 소리 자원의 종류
enum class Sound {
    None,      // 재생 안 함
    Loading,   // 로딩 소리, 한 번 재생
    Menu,      // 로비와 파티 대기창의 배경음, 반복 재생
    Battle     // 전투 배경음, 반복 재생
};

// 게임 화면 이미지와 소리의 로드, 재생, 해제
class ResourceManager {
public:
    ResourceManager() = default;
    ~ResourceManager() { Release(); }

    ResourceManager(const ResourceManager&) = delete;
    ResourceManager& operator=(const ResourceManager&) = delete;

    bool Load(HINSTANCE hInst);
    void Release();
    void Play(Sound sound);   // 이전 소리를 멈추고 새 소리 재생, 이미 재생 중인 소리면 그대로 둠

    // 로딩·메뉴·상점·결과
    Image logo, menuBackground, door, shopBackground, shopBarbarian, shopArcher, shopGiant, victory, defeat;
    // 전투 UI
    Image unitPanel, barbarianIcon, archerIcon, giantIcon, manaBar, starEmpty, starFilled;
    // 전장
    Image stageMap, townHall, cannon, mortar, inferno, arrow, cannonBall;
    // 병력 걷기 그림, 병종과 방향별 3장
    Image barbarianLeft[3], barbarianRight[3], archerLeft[3], archerRight[3], giant[3];

private:
    template <typename Fn> void ForEach(Fn fn);   // 모든 그림에 같은 작업 적용

    bool      loaded_ = false;
    HINSTANCE hInst_ = nullptr;      // 소리 자원을 가진 모듈
    Sound     playing_ = Sound::None;   // 재생 중인 소리
};

// 클라이언트 화면 그리기 담당, 상태는 인자로 받아 읽기만 함
class GameRenderer {
public:
    bool Initialize(HINSTANCE hInst) { return resources_.Load(hInst); }
    void Shutdown() { resources_.Release(); }
    void SwitchSound(Sound sound) { resources_.Play(sound); }   // 화면 단계에 맞는 소리로 전환
    void SetVoteWindow(PartyUI* voteWindow) { voteWindow_ = voteWindow; }   // 투표창 이미지를 가진 PartyUI 등록

    void DrawLoading(HDC hdc, int progress);                               // 로딩 화면
    void DrawMenu(HDC hdc, int starCount);                                 // 스테이지 문과 상점 버튼
    void DrawShop(HDC hdc, const ShopState& shop);                         // 상점 화면
    void DrawBattle(HDC hdc, const BattleSnapshot& snapshot, const ManaState& mana,
                    const ShopState& shop, PlayerId myPlayerId, const std::vector<PlayerInitInfo>& players);
    void DrawProgress(HDC hdc, const BattleProgress& progress);            // 남은 시간과 파괴 정도를 나타내는 별
    void DrawResult(HWND hWnd, HDC hdc, const BattleResult& result);       // 승리 또는 패배 화면
    void DrawVote(HDC hdc, const VoteState& voteState);                    // 진행 중인 중단 투표창

private:
    ResourceManager resources_;
    PartyUI*        voteWindow_ = nullptr;
};
