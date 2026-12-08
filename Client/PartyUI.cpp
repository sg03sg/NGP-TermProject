#include "PartyUI.h"
#include "LobbyUiCommon.h"
#include "Resources/resource.h"
#include <cstdio>

namespace {
    // 파티 창 이미지 크기와 화면 중앙 배치
    constexpr int kPanelWidth = 480;
    constexpr int kPanelHeight = 480;
    constexpr int kPanelLeft = (kScreenWidth - kPanelWidth) / 2;
    constexpr int kPanelTop = (kScreenHeight - kPanelHeight) / 2;

    // 이미지 안쪽 좌표
    constexpr int kStageTop = 77;      // 제목 글씨 아래와 첫 슬롯 위 사이의 좁은 틈
    constexpr int kStageHeight = 16;
    constexpr int kSlotNameLeft = 88;  // 슬롯 왼쪽의 번호 칸을 뺀 이름 표시 영역
    constexpr int kSlotNameWidth = 352;
    constexpr int kSlotTextHeight = 44;
    constexpr int kSlotCenterY[kMaxPartyMembers] = { 125, 195, 266, 338 };   // 슬롯마다 세로 중심이 조금씩 다름
    constexpr int kMessageTop = 372;
    constexpr int kMessageHeight = 24;
    constexpr int kButtonTop = 396;
    constexpr int kButtonHeight = 63;
    constexpr int kStartLeft = 58;
    constexpr int kStartWidth = 152;
    constexpr int kLeaveLeft = 276;
    constexpr int kLeaveWidth = 146;
    constexpr int kStartOffMargin = 4;   // 회색 버튼 이미지가 시작 버튼보다 사방으로 더 크게 덮는 폭

    // 중단 투표창은 전장을 덜 가리도록 전투 화면의 오른쪽 가운데에 배치
    constexpr int kVoteWidth = 267;
    constexpr int kVoteLeft = 985;       // 창 테두리를 뺀 표시 영역의 오른쪽 끝에 여백을 둔 위치
    constexpr int kVoteTop = 344;
    constexpr int kVoteHeight = 213;

    // 투표창 이미지 안쪽 좌표
    constexpr int kVoteTextLeft = 28;
    constexpr int kVoteTextWidth = 211;
    constexpr int kVoteTextHeight = 17;
    constexpr int kVoteLineCenterY[3] = { 69, 86, 101 };
    constexpr int kVoteBarLeft = 34;     // 남은 시간 막대
    constexpr int kVoteBarTop = 112;
    constexpr int kVoteBarWidth = 170;
    constexpr int kVoteBarHeight = 10;
    constexpr int kVoteSecondsLeft = 207;   // 막대 오른쪽의 남은 초
    constexpr int kVoteSecondsWidth = 32;
    constexpr int kVoteButtonTop = 148;
    constexpr int kVoteButtonHeight = 43;
    constexpr int kVoteResumeLeft = 24;
    constexpr int kVoteResumeWidth = 101;
    constexpr int kVoteStopLeft = 144;
    constexpr int kVoteStopWidth = 99;
    constexpr int kVoteHideLeft = 21;
    constexpr int kVoteHideTop = 145;

    RECT ScreenRect(int left, int top, int width, int height)
    {
        return RECT{ kPanelLeft + left, kPanelTop + top, kPanelLeft + left + width, kPanelTop + top + height };
    }

    RECT VoteRect(int left, int top, int width, int height)
    {
        return RECT{ kVoteLeft + left, kVoteTop + top, kVoteLeft + left + width, kVoteTop + top + height };
    }

    // 남은 시간만큼 채워진 막대와 남은 초 표시, 시간이 줄수록 초록에서 노랑과 빨강으로 변경
    void DrawVoteTimeBar(HDC hdc, const VoteState& vote)
    {
        // 서버는 시작할 때만 제한 시간을 보내므로 남은 시간은 마감 시각으로 계산
        const long long totalMs = vote.voteSeconds * 1000LL;
        long long leftMs = std::chrono::duration_cast<std::chrono::milliseconds>(vote.deadline - std::chrono::steady_clock::now()).count();
        if (leftMs < 0) leftMs = 0;
        if (leftMs > totalMs) leftMs = totalMs;

        const RECT track = VoteRect(kVoteBarLeft, kVoteBarTop, kVoteBarWidth, kVoteBarHeight);
        DrawBox(hdc, track, RGB(12, 16, 26), RGB(160, 136, 88));

        const int fillWidth = totalMs > 0 ? static_cast<int>((kVoteBarWidth - 4) * leftMs / totalMs) : 0;
        if (fillWidth > 0) {
            const COLORREF color = leftMs * 2 > totalMs ? RGB(106, 190, 56) : leftMs * 4 > totalMs ? RGB(235, 180, 45) : RGB(210, 56, 45);
            const RECT fill = { track.left + 2, track.top + 2, track.left + 2 + fillWidth, track.bottom - 2 };
            DrawBox(hdc, fill, color, color);
        }

        const RECT seconds = VoteRect(kVoteSecondsLeft, kVoteBarTop + kVoteBarHeight / 2 - kVoteTextHeight / 2, kVoteSecondsWidth, kVoteTextHeight);
        DrawLabel(hdc, seconds, std::to_wstring((leftMs + 999) / 1000) + L"초", RGB(255, 255, 255), 13, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

PartyUI::PartyUI(const ClientState& state, SendFn send, RequestIdFn nextRequestId) : state_(state), send_(std::move(send)), nextRequestId_(std::move(nextRequestId))
{

}

PartyUI::~PartyUI()
{
    if (panelBitmap_) DeleteObject(panelBitmap_);
    if (startOffBitmap_) DeleteObject(startOffBitmap_);
    if (voteBitmap_) DeleteObject(voteBitmap_);
    if (voteHideBitmap_) DeleteObject(voteHideBitmap_);
}

void PartyUI::LoadBitmaps()
{
    if (panelBitmap_ == nullptr)    panelBitmap_ = LoadResourceBitmap(IDB_PARTY_WINDOW);
    if (startOffBitmap_ == nullptr) startOffBitmap_ = LoadResourceBitmap(IDB_PARTY_START_OFF);
    if (voteBitmap_ == nullptr)     voteBitmap_ = LoadResourceBitmap(IDB_VOTE_WINDOW);
    if (voteHideBitmap_ == nullptr) voteHideBitmap_ = LoadResourceBitmap(IDB_VOTE_HIDE);
}

RECT PartyUI::PanelRect() { return RECT{ kPanelLeft, kPanelTop, kPanelLeft + kPanelWidth, kPanelTop + kPanelHeight }; }
RECT PartyUI::StartButtonRect() { return ScreenRect(kStartLeft, kButtonTop, kStartWidth, kButtonHeight); }
RECT PartyUI::LeaveButtonRect() { return ScreenRect(kLeaveLeft, kButtonTop, kLeaveWidth, kButtonHeight); }
RECT PartyUI::VotePanelRect() { return VoteRect(0, 0, kVoteWidth, kVoteHeight); }
RECT PartyUI::VoteResumeRect() { return VoteRect(kVoteResumeLeft, kVoteButtonTop, kVoteResumeWidth, kVoteButtonHeight); }
RECT PartyUI::VoteStopRect() { return VoteRect(kVoteStopLeft, kVoteButtonTop, kVoteStopWidth, kVoteButtonHeight); }

void PartyUI::DrawVote(HDC hdc, const VoteState& vote)
{
    LoadBitmaps();
    DrawTransparentBitmap(hdc, voteBitmap_, kVoteLeft, kVoteTop);

    const std::wstring leaver = Utf8ToWide(vote.leaverName) + (vote.requested ? L" 님이 중단을 요청했습니다" : L" 님이 전투에서 나갔습니다");
    const std::wstring question = !vote.voted ? L"전투를 중단할까요?" : vote.choseStop ? L"중단에 투표했습니다" : L"재개에 투표했습니다";
    const std::wstring rule = std::to_wstring(vote.totalVoters) + L"명 중 " + std::to_wstring(vote.requestedVotes) + L"명 이상 찬성하면 중단";

    const std::wstring lines[3] = { leaver, question, rule };
    const COLORREF colors[3] = { RGB(255, 255, 255), vote.voted ? RGB(255, 220, 120) : RGB(255, 255, 255), RGB(169, 187, 223) };
    const int sizes[3] = { 14, 13, 12 };
    for (int i = 0; i < 3; ++i) {
        const RECT line = VoteRect(kVoteTextLeft, kVoteLineCenterY[i] - kVoteTextHeight / 2, kVoteTextWidth, kVoteTextHeight);
        DrawLabel(hdc, line, lines[i], colors[i], sizes[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    DrawVoteTimeBar(hdc, vote);

    // 응답을 보낸 뒤에는 배경 이미지를 덮어 두 버튼을 없앰
    if (vote.voted) DrawTransparentBitmap(hdc, voteHideBitmap_, kVoteLeft + kVoteHideLeft, kVoteTop + kVoteHideTop);
}

bool PartyUI::OnVoteClicked(bool stop)
{
    const VoteState& vote = state_.Vote();
    if (state_.Screen() != ScreenState::Battle || !vote.active || vote.voted) return false;

    AbortVoteCast request;
    request.partyId = vote.partyId;
    request.stop = stop ? 1 : 0;

    const PacketCodec::Packet packet = PacketCodec::Encode(request, nextRequestId_());
    if (packet.empty() || !send_(packet)) return false;

    printf("[송신] ABORT_VOTE_CAST 선택=%s\n", stop ? "중단" : "재개");
    return true;
}

void PartyUI::Draw(HDC hdc, const PartyState& partyState)
{
    LoadBitmaps();
    DrawTransparentBitmap(hdc, panelBitmap_, kPanelLeft, kPanelTop);

    // 스테이지 정보는 제목 아래에 표시
    const RECT stageArea = ScreenRect(0, kStageTop, kPanelWidth, kStageHeight);
    DrawLabel(hdc, stageArea, L"스테이지 " + std::to_wstring(partyState.mapId), RGB(169, 187, 223), 15, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 정원만큼 슬롯을 순서대로 채우고 남는 슬롯은 빈자리로 표시
    for (int i = 0; i < kMaxPartyMembers; ++i) {
        const RECT slot = ScreenRect(kSlotNameLeft, kSlotCenterY[i] - kSlotTextHeight / 2, kSlotNameWidth, kSlotTextHeight);

        if (i >= (int)partyState.members.size()) {
            DrawLabel(hdc, slot, L"빈자리", RGB(150, 145, 135), 22, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            continue;
        }

        const PartyMemberInfo& member = partyState.members[i];
        std::wstring text = Utf8ToWide(member.name);
        if (member.playerId == partyState.leaderId) text += L"  [방장]";
        if (member.playerId == state_.MyPlayerId())  text += L"  (나)";

        DrawLabel(hdc, slot, text, RGB(255, 255, 255), 22, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    if (!message_.empty()) {
        const RECT messageArea = ScreenRect(0, kMessageTop, kPanelWidth, kMessageHeight);
        DrawLabel(hdc, messageArea, message_, RGB(255, 220, 120), 18, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // 시작 버튼은 방장만 쓸 수 있으므로 방장이 아니면 회색 버튼으로 덮음
    if (!state_.IsPartyLeader()) {
        const RECT start = StartButtonRect();
        DrawTransparentBitmap(hdc, startOffBitmap_, start.left - kStartOffMargin, start.top - kStartOffMargin);
    }
}

bool PartyUI::OnStartClicked()
{
    if (state_.Screen() != ScreenState::PartyWaiting || !state_.InParty()) return false;
    if (!state_.IsPartyLeader()) {
        message_ = PartyErrorText(6);   // 방장만 시작 가능
        return false;
    }

    StartGame request;
    request.partyId = state_.Party().partyId;

    const PacketCodec::Packet packet = PacketCodec::Encode(request, nextRequestId_());
    if (packet.empty() || !send_(packet)) {
        message_ = L"서버로 요청을 보내지 못했습니다.";
        return false;
    }

    message_ = L"시작을 요청했습니다.";
    return true;
}

bool PartyUI::OnLeaveClicked()
{
    const ScreenState screen = state_.Screen();
    if ((screen != ScreenState::PartyWaiting && screen != ScreenState::Result) ||
        !state_.InParty()) {
        return false;
    }
    if (pendingLeaveId_ != 0) return false;   // 이전 퇴장 요청의 응답을 기다리는 중

    LeaveParty request;
    request.partyId = state_.Party().partyId;

    const uint32_t requestId = nextRequestId_();
    const PacketCodec::Packet packet = PacketCodec::Encode(request, requestId);
    if (packet.empty() || !send_(packet)) {
        message_ = L"서버로 요청을 보내지 못했습니다.";
        return false;
    }

    pendingLeaveId_ = requestId;
    message_ = L"퇴장 요청 중...";
    return true;
}

void PartyUI::OnLeaveApproved()
{
    pendingLeaveId_ = 0;
    message_.clear();
}

void PartyUI::OnRejected(uint32_t requestId, uint16_t errorCode)
{
    if (requestId == pendingLeaveId_) pendingLeaveId_ = 0;
    message_ = PartyErrorText(errorCode);
}

void PartyUI::Reset()
{
    pendingLeaveId_ = 0;
    message_.clear();
}