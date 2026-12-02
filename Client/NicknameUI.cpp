#include "NicknameUI.h"
#include "GameWindow.h"
#include "LobbyUiCommon.h"

namespace {
    constexpr size_t kMaxNicknameChars = 10;   // 파티 창의 이름 칸에 방장과 나 표시까지 들어가는 길이

    // 입력창은 로딩 막대 위쪽 가운데에 배치
    constexpr int kPanelWidth = 440;
    constexpr int kPanelHeight = 128;
    constexpr int kPanelLeft = (kScreenWidth - kPanelWidth) / 2;
    constexpr int kPanelTop = 640;
    constexpr int kFieldLeft = 50;
    constexpr int kFieldTop = 48;
    constexpr int kFieldWidth = 340;
    constexpr int kFieldHeight = 40;

    // 앞뒤의 공백 제거
    std::wstring Trim(const std::wstring& text)
    {
        const size_t first = text.find_first_not_of(L' ');
        if (first == std::wstring::npos) return std::wstring();
        const size_t last = text.find_last_not_of(L' ');
        return text.substr(first, last - first + 1);
    }

    // 입력한 글자 뒤에 조합 중인 글자와 세로선 커서를 이어서 표시, 조합 중인 글자에는 밑줄
    void DrawInput(HDC hdc, const RECT& field, const std::wstring& name, const std::wstring& composing)
    {
        HFONT font = CreateFontW(22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"맑은 고딕");
        HFONT oldFont = (HFONT)SelectObject(hdc, font);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 255));

        TEXTMETRICW metric;
        GetTextMetricsW(hdc, &metric);

        auto widthOf = [hdc](const std::wstring& text) {
            SIZE size = { 0, 0 };
            if (!text.empty()) GetTextExtentPoint32W(hdc, text.c_str(), (int)text.size(), &size);
            return (int)size.cx;
        };

        const int nameWidth = widthOf(name);
        const int composingWidth = widthOf(composing);
        const int left = field.left + 12;
        const int top = field.top + ((field.bottom - field.top) - metric.tmHeight) / 2;

        TextOutW(hdc, left, top, name.c_str(), (int)name.size());
        TextOutW(hdc, left + nameWidth, top, composing.c_str(), (int)composing.size());

        HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        HPEN oldPen = (HPEN)SelectObject(hdc, pen);

        if (!composing.empty()) {
            const int underline = top + metric.tmHeight - 1;
            MoveToEx(hdc, left + nameWidth, underline, nullptr);
            LineTo(hdc, left + nameWidth + composingWidth, underline);
        }

        const int caret = left + nameWidth + composingWidth + 1;
        MoveToEx(hdc, caret, top, nullptr);
        LineTo(hdc, caret, top + metric.tmHeight);

        SelectObject(hdc, oldPen);
        DeleteObject(pen);
        SelectObject(hdc, oldFont);
        DeleteObject(font);
    }
}

NicknameUI::NicknameUI(SubmitFn submit) : submit_(std::move(submit))
{

}

void NicknameUI::OnChar(wchar_t ch)
{
    if (!active_) return;

    if (ch == L'\r') {
        Submit();
        return;
    }

    if (ch == L'\b') {
        if (!name_.empty()) name_.pop_back();
        message_.clear();
        GameWindow_Invalidate();
        return;
    }

    // 제어 문자와 이모지처럼 두 글자로 오는 문자는 닉네임에 쓰지 않음
    if (ch < 0x20 || (ch >= 0xD800 && ch <= 0xDFFF)) return;

    Append(ch);
}

void NicknameUI::OnComposition(const std::wstring& result, const std::wstring& composing)
{
    if (!active_) return;

    for (wchar_t ch : result) Append(ch);

    // 조합 중인 글자가 확정되어도 글자 수 제한을 넘는다면 보여주지 않음
    composing_ = name_.size() + composing.size() <= kMaxNicknameChars ? composing : std::wstring();
    GameWindow_Invalidate();
}

void NicknameUI::Append(wchar_t ch)
{
    if (ch == L' ' && name_.empty()) return;   // 닉네임은 공백으로 시작할 수 없음
    if (name_.size() >= kMaxNicknameChars) return;

    name_ += ch;
    message_.clear();
    GameWindow_Invalidate();
}

void NicknameUI::Submit()
{
    const std::wstring nickname = Trim(name_);
    if (nickname.empty()) {
        message_ = L"닉네임을 입력하세요.";
        GameWindow_Invalidate();
        return;
    }

    if (!submit_(nickname)) {
        message_ = L"서버로 닉네임을 보내지 못했습니다.";
        GameWindow_Invalidate();
        return;
    }

    active_ = false;
    GameWindow_Invalidate();
}

void NicknameUI::Draw(HDC hdc)
{
    if (!active_) return;

    const RECT panel = { kPanelLeft, kPanelTop, kPanelLeft + kPanelWidth, kPanelTop + kPanelHeight };
    DrawBox(hdc, panel, RGB(18, 24, 42), RGB(200, 165, 80));

    const RECT inner = { panel.left + 3, panel.top + 3, panel.right - 3, panel.bottom - 3 };
    HBRUSH innerBrush = CreateSolidBrush(RGB(96, 78, 44));
    FrameRect(hdc, &inner, innerBrush);
    DeleteObject(innerBrush);

    const RECT title = { panel.left, panel.top + 8, panel.right, panel.top + 42 };
    DrawLabel(hdc, title, L"닉네임을 입력하세요", RGB(255, 220, 120), 22, DT_CENTER | DT_VCENTER | DT_SINGLELINE, true);

    const RECT field = { panel.left + kFieldLeft, panel.top + kFieldTop, panel.left + kFieldLeft + kFieldWidth, panel.top + kFieldTop + kFieldHeight };
    DrawBox(hdc, field, RGB(10, 14, 26), RGB(130, 140, 170));
    DrawInput(hdc, field, name_, composing_);

    const RECT note = { panel.left, panel.top + 96, panel.right, panel.top + 120 };
    if (message_.empty())
        DrawLabel(hdc, note, L"Enter 키를 누르면 게임을 시작합니다", RGB(169, 187, 223), 15, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    else
        DrawLabel(hdc, note, message_, RGB(255, 130, 120), 15, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
