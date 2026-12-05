#pragma once
#include <windows.h>
#include <functional>
#include <string>

// 로딩 화면에서 닉네임을 입력받는 UI
// Enter를 누르면 닉네임을 넘겨주고 사라지며, 그 뒤부터 로딩이 진행
class NicknameUI {
public:
    using SubmitFn = std::function<bool(const std::wstring& nickname)>;   // 닉네임을 서버로 보내고 로딩 시작, 실패하면 false 반환

    explicit NicknameUI(SubmitFn submit);

    NicknameUI(const NicknameUI&) = delete;
    NicknameUI& operator=(const NicknameUI&) = delete;

    void SetWindow(HWND hWnd) { hWnd_ = hWnd; }                                      // 입력 내용이 바뀌면 이 창을 다시 그리게 함
    void OnChar(wchar_t ch);                                                        // 확정된 글자 추가, 백스페이스는 마지막 글자 삭제, Enter는 제출
    void OnComposition(const std::wstring& result, const std::wstring& composing);   // 한글 IME 입력, 확정된 글자는 추가하고 조합 중인 글자는 따로 보관
    void Draw(HDC hdc);                                                              // 로딩 화면 아래쪽에 입력창 표시

    bool IsActive() const { return active_; }   // 제출 전까지 true

private:
    void Append(wchar_t ch);   // 글자 수 제한을 넘지 않을 때만 추가
    void Submit();             // 빈 닉네임을 걸러내고 제출 함수 호출
    void Invalidate() const { if (hWnd_) InvalidateRect(hWnd_, NULL, FALSE); }   // 창을 다시 그리도록 요청

    HWND         hWnd_ = nullptr;
    SubmitFn     submit_;
    bool         active_ = true;   // 입력창 표시 여부
    std::wstring name_;            // 입력한 닉네임
    std::wstring composing_;       // 한글 조합 중이라 아직 확정되지 않은 글자
    std::wstring message_;         // 입력창 아래에 보여줄 안내와 오류 문구
};
