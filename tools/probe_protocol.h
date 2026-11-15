#pragma once
#include <windows.h>

// 합성 Fixture의 명시적 --probe 실행에서만 수신하는 시험 명령
constexpr UINT FixtureProbeMessage = WM_APP + 42;
constexpr UINT EngineProbeMessage = WM_APP + 43;
enum class FixtureProbe : WPARAM {
    Focus = 1, Clear, PrepareKorean, SetComposition, CompleteComposition,
    ImeStarts, ImeUpdates, ImeResults, ImeEnds, TextMatches, Editor,
    OpenPopup, ClosePopup, OpenMenu, CloseMenu, RestoreInput, CandidateShown, FocusMatches, CompositionLength,
    OpenCandidates, CloseCandidates,
    MoveStart, MoveEnd,
    OpenScrollDate, CloseScrollDate,
    OpenAttachmentViewer, RenameAttachmentViewer, CloseAttachmentViewer,
};
constexpr wchar_t ProbeText[] = L"한글 입력 테스트";
constexpr LRESULT EngineHasFrame = 1, EngineOverlayVisible = 2, EngineIsSuspended = 4;
